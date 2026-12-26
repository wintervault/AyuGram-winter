// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/monitor/monitor.h"

#include "ayu/ayu_settings.h"
#include "ayu/data/ayu_database.h"
#include "ayu/data/entities.h"
#include "ayu/features/monitor/monitor_downloader.h"
#include "ayu/features/monitor/monitor_queue.h"
#include "ayu/features/monitor/monitor_report.h"
#include "ayu/utils/telegram_helpers.h"
#include "base/unixtime.h"
#include "core/application.h"
#include "core/mime_type.h"
#include "data/data_channel.h"
#include "data/data_document.h"
#include "data/data_forum.h"
#include "data/data_forum_topic.h"
#include "data/data_peer.h"
#include "data/data_photo.h"
#include "data/data_photo_media.h"
#include "data/data_session.h"
#include "history/history.h"
#include "history/history_item.h"
#include "history/history_item_components.h"
#include "main/main_session.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QStorageInfo>
#include <QTimer>

#include <map>
#include <tuple>

namespace AyuFeatures::Monitor {
namespace {

constexpr auto kEventLogLimit = 500;
// A failed row may be retried by an event (edit, redelivery) only this
// long after its last failure; keeps edit storms from restarting the
// retry chain endlessly.
constexpr auto kFailedRetryCooldownSec = 10 * 60;

enum class MediaType {
	photo,
	video,
	voice,
	audio,
	videoNote,
	gif,
	document,
	other,
};

} // namespace

QString ResolveSaveRoot() {
	const auto &settings = AyuSettings::getInstance();
	auto root = settings.monitorSaveRoot();
	if (root.isEmpty()) {
		root = cWorkingDir() + u"monitor_downloads"_q;
	}
	if (!root.endsWith('/')) {
		root += '/';
	}
	return root;
}

bool IsUnderSaveRoot(const QString &path) {
	const auto root = ResolveSaveRoot();
#ifdef Q_OS_WIN
	return path.startsWith(root, Qt::CaseInsensitive);
#else
	return path.startsWith(root);
#endif
}

QString DefaultNameTemplate() {
	// {topic} and {post} vanish when not applicable (empty segments are
	// dropped), so the default adapts: forums get chat/topic/date/...,
	// discussion comments get chat/post/date/..., plain chats get
	// chat/date/...
	return u"{chat_title}\\{topic}\\{post}\\{yyyy-MM-dd}\\{time}_{orig_name}"_q;
}

namespace {

struct PendingMedia {
	not_null<HistoryItem*> item;
	DocumentData *document = nullptr;
	PhotoData *photo = nullptr;
	MediaType type = MediaType::other;
	int64 mediaId = 0;
};

[[nodiscard]] QString SanitizeNamePart(QString part) {
	// Braces are stripped so that substituted values can never inject
	// template placeholders of their own.
	static const auto invalid = QRegularExpression(u"[\\\\/:*?\"<>|{}]+"_q);
	return part.replace(invalid, u"_"_q).trimmed();
}

// The discussion-group context of a comment message: walk up the
// reply chain to the auto-forwarded channel post stub and return a
// folder name like "post12345_Title excerpt". Comments in a channel
// discussion group all descend from that stub. Returns an empty
// string for anything else (plain group chatter, a chain whose parent
// has been unloaded from memory - the file still downloads, only the
// extra grouping layer is lost) and for chains rooted at a regular
// message instead of a post stub.
[[nodiscard]] QString PostFolderForItem(not_null<HistoryItem*> item) {
	const auto session = &item->history()->session();
	const auto peerId = item->history()->peer->id;
	const auto formatStub = [](not_null<HistoryItem*> stub) -> QString {
		const auto from = stub->from();
		if (!from || !from->isBroadcast()) {
			return QString();
		}
		auto title = stub->originalText().text.simplified();
		constexpr auto kTitleLimit = 64;
		if (title.size() > kTitleLimit) {
			title = title.left(kTitleLimit);
			while (!title.isEmpty()
				&& QChar::isHighSurrogate(title[title.size() - 1].unicode())) {
				title.chop(1);
			}
		}
		const auto id = stub->id.bare;
		return title.isEmpty()
			? u"post%1"_q.arg(id)
			: u"post%1_%2"_q.arg(QString::number(id), SanitizeNamePart(title));
	};

	// Comments in channel discussion threads carry reply_to_top_id pointing
	// straight to the auto-forwarded channel post stub, so deep reply chains
	// resolve in 1 hop even when intermediate comments are not in memory.
	if (const auto reply = item->Get<HistoryMessageReply>()) {
		if (!reply->topicPost() && reply->topMessageId()) {
			if (const auto top = session->data().message(
					peerId,
					reply->topMessageId())) {
				const auto folder = formatStub(top);
				if (!folder.isEmpty()) {
					return folder;
				}
			}
		}
	}

	auto current = item;
	constexpr auto kMaxWalk = 16;
	for (auto walked = 0; walked < kMaxWalk; ++walked) {
		const auto replyId = current->replyToId();
		if (!replyId) {
			break;
		}
		const auto parent = session->data().message(peerId, replyId);
		if (!parent) {
			return QString();
		}
		current = parent;
	}
	// The stub is a forward of the channel post: its sender is the
	// broadcast channel itself, while comments come from users (an
	// anonymous group admin writes with the megagroup as the sender -
	// isChannel() would match that too, isBroadcast() does not).
	return formatStub(current);
}

// Windows device names match the stem before the first dot, and the
// file system ignores trailing dots and spaces in every name part.
[[nodiscard]] QString SanitizeSegment(QString segment) {
	segment = SanitizeNamePart(segment);
	static const auto reserved = QSet<QString>{
		u"CON"_q, u"PRN"_q, u"AUX"_q, u"NUL"_q,
		u"COM1"_q, u"COM2"_q, u"COM3"_q, u"COM4"_q, u"COM5"_q,
		u"COM6"_q, u"COM7"_q, u"COM8"_q, u"COM9"_q,
		u"LPT1"_q, u"LPT2"_q, u"LPT3"_q, u"LPT4"_q, u"LPT5"_q,
		u"LPT6"_q, u"LPT7"_q, u"LPT8"_q, u"LPT9"_q,
	};
	if (reserved.contains(segment.section('.', 0, 0).toUpper())) {
		segment = '_' + segment;
	}
	while (segment.endsWith('.') || segment.endsWith(' ')) {
		segment.chop(1);
	}
	return segment;
}

// Telegram documents frequently carry no filename attribute (channel
// videos especially), and even the ones that do may lack an extension.
// Derive a reasonable extension from the mime type, mirroring the
// export module's ComputeDocumentName.
[[nodiscard]] QString DocumentExtensionFallback(
		not_null<DocumentData*> document,
		MediaType type) {
	const auto mimeString = document->mimeString();
	if (type == MediaType::voice && !mimeString.compare(
			u"audio/mp3"_q,
			Qt::CaseInsensitive)) {
		return u"mp3"_q;
	}
	const auto patterns = Core::MimeTypeForName(mimeString).globPatterns();
	if (!patterns.isEmpty()) {
		auto ext = patterns.front();
		ext.remove(u'*');
		if (ext.startsWith('.')) {
			ext.remove(0, 1);
		}
		if (!ext.isEmpty()) {
			return ext;
		}
	}
	switch (type) {
	case MediaType::voice: return u"ogg"_q;
	case MediaType::video:
	case MediaType::videoNote:
	case MediaType::gif: return u"mp4"_q;
	case MediaType::audio: return u"mp3"_q;
	default: return QString();
	}
}

// Topic dimension for the naming template: forum messages carry the
// name of their topic, anything else contributes an empty value (the
// segment gets dropped by the template splitter). This makes a
// chat-level target effectively behave as "all topics" archiving.
[[nodiscard]] QString TopicNameForItem(not_null<HistoryItem*> item) {
	const auto peer = item->history()->peer;
	if (!peer->isForum()) {
		return QString();
	}
	const auto rootId = item->topicRootId().bare;
	if (const auto channel = peer->asChannel()) {
		if (const auto forum = channel->forum()) {
			if (const auto topic = forum->topicFor(MsgId(rootId))) {
				auto title = topic->title();
				if (!title.isEmpty()) {
					return title;
				}
			}
		}
	}
	// Topic not (yet) loaded or has no title: fall back to a readable
	// name for General and the numeric id for anything else.
	return (rootId == Data::ForumTopic::kGeneralId)
		? u"General"_q
		: u"#%1"_q.arg(rootId);
}

[[nodiscard]] MediaType ClassifyDocument(not_null<DocumentData*> document) {
	if (document->sticker()) {
		return MediaType::other;
	} else if (document->isVoiceMessage()) {
		return MediaType::voice;
	} else if (document->isVideoMessage()) {
		return MediaType::videoNote;
	} else if (document->isAnimation()) {
		return MediaType::gif;
	} else if (document->isVideoFile()) {
		return MediaType::video;
	} else if (document->isAudioFile()) {
		return MediaType::audio;
	}
	return MediaType::document;
}

[[nodiscard]] bool TypeAllowed(MediaType type) {
	const auto &settings = AyuSettings::getInstance();
	switch (type) {
	case MediaType::photo: return settings.monitorDownloadPhoto();
	case MediaType::video: return settings.monitorDownloadVideo();
	case MediaType::voice: return settings.monitorDownloadVoice();
	case MediaType::audio: return settings.monitorDownloadAudio();
	case MediaType::videoNote: return settings.monitorDownloadVideoNote();
	case MediaType::gif: return settings.monitorDownloadGif();
	case MediaType::document: return settings.monitorDownloadDocument();
	case MediaType::other: return false;
	}
	return false;
}

[[nodiscard]] QString TypeName(MediaType type) {
	switch (type) {
	case MediaType::photo: return u"photo"_q;
	case MediaType::video: return u"video"_q;
	case MediaType::voice: return u"voice"_q;
	case MediaType::audio: return u"audio"_q;
	case MediaType::videoNote: return u"video_note"_q;
	case MediaType::gif: return u"gif"_q;
	case MediaType::document: return u"document"_q;
	case MediaType::other: return u"other"_q;
	}
	return u"other"_q;
}

struct TargetsCache {
	ID userId = 0;
	std::vector<MonitorTarget> targets;
	crl::time fetched = 0;
};

TargetsCache &TargetsCacheInstance() {
	static TargetsCache result;
	return result;
}

[[nodiscard]] std::vector<MonitorTarget> GetTargetsCached(ID userId) {
	constexpr auto kTtl = 5 * crl::time(1000);
	auto &cache = TargetsCacheInstance();
	const auto now = crl::now();
	if (cache.userId == userId && now - cache.fetched < kTtl) {
		return cache.targets;
	}
	cache.targets = AyuDatabase::Monitor::getAllMonitorTargets(userId);
	cache.userId = userId;
	cache.fetched = now;
	return cache.targets;
}

[[nodiscard]] bool IsMonitored(not_null<HistoryItem*> item) {
	const auto &settings = AyuSettings::getInstance();
	if (!settings.monitorEnabled() || settings.monitorPaused()) {
		return false;
	}
	if (item->isLocal() || item->isService() || item->isEmpty()) {
		return false;
	}
	const auto session = &item->history()->session();
	const auto userId = session->userId().bare & PeerId::kChatTypeMask;
	const auto peerId = item->history()->peer->id.value & PeerId::kChatTypeMask;
	const auto topicId = item->topicRootId().bare;
	const auto targets = GetTargetsCached(userId);
	for (const auto &target : targets) {
		if (!target.enabled) {
			continue;
		}
		if (target.peerId != peerId) {
			continue;
		}
		if (target.topicId != 0 && target.topicId != topicId) {
			continue;
		}
		return true;
	}
	return false;
}

// Per-target mediaTypes field: a comma-separated whitelist of type
// names. An empty value means the global type toggles apply as-is.
[[nodiscard]] bool TargetAllowsType(
		ID userId,
		ID peerId,
		ID topicId,
		MediaType type) {
	const auto targets = GetTargetsCached(userId);
	const auto name = TypeName(type);
	const auto typesAllow = [&name](const std::string &mediaTypes) {
		// "none" (or any name never matching a real type) allows nothing.
		if (mediaTypes.empty()) {
			return true;
		}
		const auto parts = QString::fromStdString(mediaTypes)
			.split(',', Qt::SkipEmptyParts);
		for (const auto &part : parts) {
			if (part.trimmed() == name) {
				return true;
			}
		}
		return false;
	};
	// Most specific wins: a topic-level target overrides the chat-level
	// one for messages of its own topic; the chat-level target covers
	// messages no topic target matches. Otherwise the earlier union
	// semantics let a chat-level "allow all" hijack topic restrictions.
	auto topicPresent = false;
	auto topicAllowed = false;
	auto chatPresent = false;
	auto chatAllowed = false;
	for (const auto &target : targets) {
		if (!target.enabled || target.peerId != peerId) {
			continue;
		}
		if (target.topicId != 0) {
			if (target.topicId != topicId) {
				continue;
			}
			topicPresent = true;
			if (typesAllow(target.mediaTypes)) {
				topicAllowed = true;
			}
		} else {
			chatPresent = true;
			if (typesAllow(target.mediaTypes)) {
				chatAllowed = true;
			}
		}
	}
	return topicPresent
		? topicAllowed
		: (chatPresent ? chatAllowed : false);
}

void AppendEvent(
		ID userId,
		int level,
		const QString &category,
		ID peerId,
		int messageId,
		const QString &text) {
	auto event = MonitorEvent();
	event.userId = userId;
	event.date = base::unixtime::now();
	event.level = level;
	event.category = category.toStdString();
	event.peerId = peerId;
	event.messageId = messageId;
	event.text = text.toStdString();
	AyuDatabase::Monitor::addMonitorEvent(event);
}

// Config-driven skips can fire for every message in a high-traffic
// channel and would flush the shared event log ring; throttle them
// per target and reason. The topic is part of the key so that a forum
// mixing per-topic policies doesn't swallow one topic's skip into
// another's.
void AppendSkipEvent(
		ID userId,
		int level,
		ID peerId,
		ID topicId,
		int messageId,
		const QString &reason,
		const QString &text) {
	constexpr auto kThrottle = 60 * crl::time(1000);
	using Key = std::tuple<ID, ID, ID, QString>;
	static std::map<Key, crl::time> last;
	const auto now = crl::now();
	const auto key = Key{ userId, peerId, topicId, reason };
	const auto it = last.find(key);
	if (it != last.end() && now - it->second < kThrottle) {
		return;
	}
	last[key] = now;
	AppendEvent(userId, level, u"skip"_q, peerId, messageId, text);
}

// Why EnsureMediaDownloaded returned without starting anything; the
// delete hook turns it into the marker row's errorInfo.
enum class EnsureResult {
	NotMonitored,
	NoMedia,
	// A row exists for this message (or a task just started for it).
	Archived,
	// The media is archived from another message of this one.
	Duplicate,
	SkippedGlobalType,
	SkippedTargetType,
	SkippedPhotoSize,
	SkippedOversize,
	SkippedLowDisk,
	InternalError,
};

// A short caption excerpt kept next to the rows as deletion context:
// enough to recognize the message, not a text archive (AyuGram's deleted
// message viewer owns the full text).
[[nodiscard]] std::string TruncateCaption(not_null<HistoryItem*> item) {
	constexpr auto kCaptionLimit = 256;
	auto text = item->originalText().text.simplified();
	if (text.size() > kCaptionLimit) {
		text = text.left(kCaptionLimit);
		// Don't leave a lone high surrogate behind (surrogate-pair
		// chopping rule from SanitizeSegment).
		while (!text.isEmpty()
			&& QChar::isHighSurrogate(text[text.size() - 1].unicode())) {
			text.chop(1);
		}
		text += u"…"_q;
	}
	return text.toStdString();
}

[[nodiscard]] QString DeleteReasonName(DeleteReason reason) {
	return (reason == DeleteReason::Ttl) ? u"ttl"_q : u"deleted"_q;
}

[[nodiscard]] std::string MarkerErrorInfo(EnsureResult result) {
	switch (result) {
	case EnsureResult::SkippedGlobalType:
		return "not archived: type disabled";
	case EnsureResult::SkippedTargetType:
		return "not archived: target type filter";
	case EnsureResult::SkippedPhotoSize:
		return "not archived: no valid photo size";
	case EnsureResult::SkippedOversize:
		return "not archived: oversize";
	case EnsureResult::SkippedLowDisk:
		return "not archived: low disk space";
	case EnsureResult::InternalError:
		return "not archived: internal error";
	default:
		return "not archived";
	}
}

// Move an archived file of a deleted/replaced message into the (DEL)
// mirror folder INSIDE its conversation folder:
//   root/chat/(DEL)/<rest of the path>.
// Browsing the save root, deletions of a chat live inside that chat.
// A template without a conversation layer keeps the root-level mirror
// (root/(DEL)/name). Works for any naming template (the position is
// derived from the actual path, not from the template). Same-volume
// rename, so it is O(1). Idempotent: any "(DEL)" segment means the
// file is already inside a mirror folder.
[[nodiscard]] bool MoveIntoDeleted(MonitorFile &row) {
	const auto root = ResolveSaveRoot();
	const auto path = QString::fromStdString(row.filePath);
	if (path.isEmpty() || !IsUnderSaveRoot(path)) {
		return false;
	}
	const auto rel = path.mid(root.size());
	const auto segments = rel.split('/');
	if (segments.isEmpty()) {
		return false;
	}
	// The mirror marker is a directory: never treat a file named
	// "(DEL)" (possible in pre-reservation records) as one.
	for (auto i = 0; i + 1 < segments.size(); ++i) {
		if (segments[i] == u"(DEL)"_q) {
			// Already inside a mirror folder (repeated delete events
			// and the pre-v1.4.2 root-level shape alike).
			return true;
		}
	}
	auto target = QString();
	if (segments.size() == 1) {
		target = root + u"(DEL)/"_q + segments.front();
	} else {
		target = root
			+ segments.front()
			+ u"/(DEL)/"_q
			+ segments.mid(1).join(QChar(u'/'));
	}
	if (target == path) {
		return true;
	}
	if (!QDir().mkpath(QFileInfo(target).absolutePath())) {
		return false;
	}
	QFile file(path);
	if (!file.rename(target)) {
		// Most likely the file is open in another program (Windows).
		return false;
	}
	// Duplicate rows point at the first-seen file path: follow the move
	// so "open the first-seen file" keeps working from inside (DEL).
	AyuDatabase::Monitor::updateMonitorDuplicatePaths(
		row.filePath,
		target.toStdString());
	row.filePath = target.toStdString();
	AyuDatabase::Monitor::updateMonitorFile(row);
	return true;
}

// A failed move (open file) gets exactly one delayed retry; anything
// still failing stays in place, keeping its live-tree record.
void MoveIntoDeletedWithRetry(MonitorFile row) {
	if (MoveIntoDeleted(row)) {
		return;
	}
	QTimer::singleShot(5000, [row]() mutable {
		Q_UNUSED(MoveIntoDeleted(row));
	});
}

// Move every archived file of a message into the (DEL) tree: rows with
// a file of their own (done status excludes duplicates and markers).
void MoveMessageFilesIntoDeleted(ID userId, ID peerId, int messageId) {
	auto files = AyuDatabase::Monitor::getMonitorVersions(userId, peerId, messageId);
	for (auto &file : files) {
		if (file.status == int(MonitorFileStatus::done)) {
			MoveIntoDeletedWithRetry(std::move(file));
		}
	}
}

[[nodiscard]] std::optional<PendingMedia> ExtractMedia(
		not_null<HistoryItem*> item) {
	const auto media = item->media();
	if (!media) {
		return std::nullopt;
	}
	if (media->webpage()) {
		// A link preview is not message media: its photo/document
		// belongs to the linked page, don't archive it.
		return std::nullopt;
	}
	auto result = PendingMedia{ .item = item };
	if (const auto photo = media->photo()) {
		result.photo = photo;
		result.type = MediaType::photo;
		result.mediaId = photo->id;
		return result;
	} else if (const auto document = media->document()) {
		if (document->sticker()) {
			return std::nullopt;
		}
		if (document->hasWebLocation()) {
			// Web-located documents load into the shared cache only:
			// the upstream loader constructors drop the target file for
			// them (data_document.cpp web branches), so the archive
			// copy never lands and every attempt would burn retries.
			// Same silent-skip pattern as stickers.
			return std::nullopt;
		}
		result.document = document;
		result.type = ClassifyDocument(document);
		result.mediaId = document->id;
		return result;
	}
	return std::nullopt;
}

struct SenderInfo {
	ID fromId = 0;
	std::string fromName;
};

// Sender snapshot taken while the message is still alive in memory:
// from() is a pure in-memory accessor (no network), and the name is
// stored so old records stay readable after the sender gets unloaded.
[[nodiscard]] SenderInfo SenderInfoForItem(
		not_null<HistoryItem*> item) {
	auto result = SenderInfo();
	const auto from = item->from();
	if (!from) {
		return result;
	}
	result.fromId = from->id.value & PeerId::kChatTypeMask;
	auto name = from->name();
	constexpr auto kNameLimit = 128;
	if (name.size() > kNameLimit) {
		name = name.left(kNameLimit);
		while (!name.isEmpty()
			&& QChar::isHighSurrogate(name[name.size() - 1].unicode())) {
			name.chop(1);
		}
	}
	result.fromName = name.toStdString();
	return result;
}

[[nodiscard]] QString BuildFilePath(not_null<HistoryItem*> item, int version) {
	const auto &settings = AyuSettings::getInstance();
	auto templ = settings.monitorNameTemplate();
	if (templ.trimmed().isEmpty()) {
		templ = DefaultNameTemplate();
	}
	templ.replace('\\', '/');

	const auto pending = ExtractMedia(item);
	if (!pending.has_value()) {
		return QString();
	}
	const auto &media = *pending;

	auto origName = QString();
	if (media.document) {
		origName = media.document->filename();
		if (origName.isEmpty()) {
			origName = u"file_%1"_q.arg(media.mediaId);
		}
		// Documents without any extension would land on disk with a
		// blank suffix, which makes them hard to open.
		if (QFileInfo(origName).suffix().isEmpty()) {
			// A trailing dot ("name.") would double up with the
			// appended one.
			while (!origName.isEmpty() && origName.endsWith('.')) {
				origName.chop(1);
			}
			const auto ext = DocumentExtensionFallback(
				media.document,
				media.type);
			if (!ext.isEmpty()) {
				origName += '.' + ext;
			}
		}
	} else {
		origName = u"photo_%1.jpg"_q.arg(media.mediaId);
	}
	const auto origInfo = QFileInfo(origName);
	const auto sent = base::unixtime::parse(item->date());
	const auto date = sent.date().toString(u"yyyy-MM-dd"_q);

	auto relative = std::move(templ);
	const auto vars = std::vector<std::pair<QString, QString>>{
		{ u"chat_title"_q, SanitizeNamePart(item->history()->peer->name()) },
		{ u"chat_id"_q, QString::number(item->history()->peer->id.value & PeerId::kChatTypeMask) },
		{ u"topic"_q, SanitizeNamePart(TopicNameForItem(item)) },
		{ u"topic_id"_q, item->history()->peer->isForum()
			? SanitizeNamePart(QString::number(item->topicRootId().bare))
			: QString() },
		// Channel discussion groups: the post the comment thread belongs
		// to ("post12345_Title excerpt"). Empty outside comment threads.
		{ u"post"_q, PostFolderForItem(item) },
		{ u"msg_id"_q, QString::number(item->id.bare) },
		{ u"media_id"_q, QString::number(media.mediaId) },
		{ u"type"_q, TypeName(media.type) },
		{ u"ext"_q, SanitizeNamePart(origInfo.suffix()) },
		{ u"orig_name"_q, SanitizeNamePart(origName) },
		{ u"date"_q, date },
		{ u"yyyy-MM-dd"_q, date },
		// Local wall-clock time of the send moment, for readable file
		// names ("14.35_x.jpg"); a colon would be hostile in paths on
		// some systems, the dot is not.
		{ u"time"_q, sent.time().toString(u"HH.mm"_q) },
	};
	for (const auto &[key, value] : vars) {
		relative.replace('{' + key + '}', value);
	}

	// Split into segments, dropping traversal, reserved names and
	// anything that ends up empty after sanitizing.
	auto segments = QStringList();
	for (const auto &part : relative.split('/', Qt::SkipEmptyParts)) {
		const auto segment = SanitizeSegment(part);
		if (!segment.isEmpty()) {
			segments.push_back(segment);
		}
	}
	// The mirror folder name is reserved at any depth: a chat or topic
	// literally named "(DEL)" (or a template segment) would land live
	// files inside the deleted tree and confuse the move idempotence
	// check, which treats any "(DEL)" segment as the mirror marker.
	for (auto &segment : segments) {
		if (segment == u"(DEL)"_q) {
			segment = u"_(DEL)"_q;
		}
	}
	if (segments.isEmpty()) {
		return QString();
	}

	// Version suffix goes before the final file name extension, and the
	// base name is shortened when the full path gets near the legacy
	// Windows MAX_PATH limit.
	const auto info = QFileInfo(segments.back());
	const auto ext = info.suffix().isEmpty() ? QString() : u'.' + info.suffix();
	auto base = info.completeBaseName();
	if (base.isEmpty()) {
		base = info.fileName();
	}
	const auto versionTag = version > 1
		? u"_v%1"_q.arg(version)
		: QString();
	auto dirPart = ResolveSaveRoot();
	if (segments.size() > 1) {
		dirPart += segments.mid(0, segments.size() - 1).join('/') + '/';
	}

	constexpr auto kMaxPathLen = 240;
	auto keep = kMaxPathLen
		- dirPart.size()
		- ext.size()
		- versionTag.size()
		- 5; // room for the short hash appended after truncation
	if (keep < 1) {
		// The directory part alone busts the budget; still keep a sane
		// file name, the download fails later if the path is too long.
		keep = 1;
	}
	if (base.size() > keep) {
		base = base.left(keep);
		if (base.at(base.size() - 1).isHighSurrogate()) {
			// Don't split a surrogate pair.
			base.chop(1);
		}
		const auto digest = QCryptographicHash::hash(
			base.toUtf8(),
			QCryptographicHash::Md5).toHex().left(4);
		base += u"_%1"_q.arg(QString::fromLatin1(digest));
	}
	segments.back() = base + versionTag + ext;
	return dirPart + segments.back();
}

EnsureResult EnsureMediaDownloaded(not_null<HistoryItem*> item) {
	if (!IsMonitored(item)) {
		return EnsureResult::NotMonitored;
	}
	const auto pending = ExtractMedia(item);
	if (!pending.has_value()) {
		return EnsureResult::NoMedia;
	}
	const auto &media = *pending;
	const auto &settings = AyuSettings::getInstance();
	const auto session = &item->history()->session();
	const auto userId = session->userId().bare & PeerId::kChatTypeMask;
	const auto peerId = item->history()->peer->id.value & PeerId::kChatTypeMask;
	const auto msgId = item->id.bare;
	const auto typeName = TypeName(media.type).toStdString();
	const auto origin = item->fullId();
	const auto sender = SenderInfoForItem(item);

	if (!TypeAllowed(media.type)) {
		// Global toggles are visible in the settings, no event spam.
		return EnsureResult::SkippedGlobalType;
	}
	if (!TargetAllowsType(userId, peerId, item->topicRootId().bare, media.type)) {
		AppendSkipEvent(
			userId,
			0,
			peerId,
			item->topicRootId().bare,
			msgId,
			u"target-type"_q,
			u"type not allowed by target: %1"_q.arg(TypeName(media.type)));
		return EnsureResult::SkippedTargetType;
	}

	auto photoSize = std::optional<Data::PhotoSize>();
	if (media.photo) {
		photoSize = ResolveBestPhotoSize(media.photo);
		if (!photoSize) {
			AppendSkipEvent(
				userId,
				2,
				peerId,
				item->topicRootId().bare,
				msgId,
				u"error-photo-size"_q,
				u"no valid photo size"_q);
			return EnsureResult::SkippedPhotoSize;
		}
	}

	const auto expectedSize = media.document
		? media.document->size
		: media.photo->imageByteSize(*photoSize);
	const auto maxSize = int64(settings.monitorMaxFileSizeMB()) * 1024 * 1024;
	if (maxSize > 0 && expectedSize > maxSize) {
		AppendSkipEvent(
			userId,
			1,
			peerId,
			item->topicRootId().bare,
			msgId,
			u"oversize"_q,
			u"oversize: %1"_q.arg(expectedSize));
		return EnsureResult::SkippedOversize;
	}

	const auto minFreeBytes = int64(settings.monitorMinDiskSpaceMB()) * 1024 * 1024;
	if (minFreeBytes > 0) {
		const auto root = ResolveSaveRoot();
		if (!QFileInfo::exists(root)) {
			QDir().mkpath(root);
		}
		const auto storage = QStorageInfo(root);
		const auto available = storage.bytesAvailable();
		if (storage.isValid() && available >= 0 && available < minFreeBytes) {
			AppendSkipEvent(
				userId,
				1,
				peerId,
				item->topicRootId().bare,
				msgId,
				u"low-disk"_q,
				u"low disk space: %1 MB free"_q.arg(available / (1024 * 1024)));
			return EnsureResult::SkippedLowDisk;
		}
	}

	auto row = std::optional<MonitorFile>();
	if (auto existing = AyuDatabase::Monitor::getMonitorFile(userId, media.mediaId, typeName)) {
		const auto status = existing->status;
		const auto rowPath = QString::fromStdString(existing->filePath);
		const auto rowInfo = QFileInfo(rowPath);
		const auto fileMissing = (status == int(MonitorFileStatus::done))
			&& !rowInfo.exists();
		// A same-path latecomer (non-unique template) or a truncated /
		// externally rewritten file can leave the recorded path
		// occupied by foreign bytes while the record says done.
		// Re-verify the recorded size for document rows; photo rows
		// keep an estimated size, so the check does not apply to them.
		auto sizeMismatch = false;
		if (!fileMissing
			&& status == int(MonitorFileStatus::done)
			&& existing->type != "photo"
			&& rowInfo.size() != existing->fileSize) {
			sizeMismatch = true;
		}
		// The media is archived from another message: record this
		// appearance as a duplicate row pointing at the first-seen
		// file, so "x expected, x-n on disk" is answerable. The row
		// never downloads - the file already exists.
		if (status == int(MonitorFileStatus::done)
			&& !fileMissing
			&& existing->messageId != msgId) {
			if (!AyuDatabase::Monitor::hasMonitorDuplicateRow(
					userId,
					media.mediaId,
					typeName,
					msgId)) {
				auto dup = MonitorFile();
				dup.userId = userId;
				dup.mediaId = media.mediaId;
				dup.peerId = peerId;
				dup.topicId = item->topicRootId().bare;
				dup.messageId = msgId;
				dup.version = 0;
				dup.type = typeName;
				dup.filePath = existing->filePath;
				dup.fileSize = existing->fileSize;
				dup.status = int(MonitorFileStatus::skipped);
				dup.errorInfo = "duplicate of #"
					+ std::to_string(existing->messageId);
				dup.date = item->date();
				dup.downloadedDate = base::unixtime::now();
				dup.fromId = sender.fromId;
				dup.fromName = sender.fromName;
				AyuDatabase::Monitor::addMonitorFile(dup);
				ScheduleMonitorReport(userId);
				AppendEvent(
					userId,
					0,
					u"duplicate"_q,
					peerId,
					msgId,
					u"duplicate: %1 (first seen in #%2)"_q
						.arg(
							rowInfo.fileName(),
							QString::number(existing->messageId)));
			}
			return EnsureResult::Duplicate;
		}
		const auto fileGone = fileMissing || sizeMismatch;
		if (status != int(MonitorFileStatus::failed) && !fileGone) {
			return EnsureResult::Archived;
		}
		// A vanished done-file is an explicit external action (the user
		// removed the file), retry it right away. A size mismatch, on
		// the other hand, may be a latecomer row occupying the same
		// path or a tool touching the file: treat it like a failure
		// and let the cooldown gate re-download loops - otherwise two
		// rows sharing a path would keep overwriting each other on
		// every edit event.
		if ((status == int(MonitorFileStatus::failed) || sizeMismatch)
			&& base::unixtime::now() - existing->downloadedDate < kFailedRetryCooldownSec) {
			return EnsureResult::Archived;
		}
		// Another task for this exact file may be active or queued
		// (same path via a second account or a non-unique template).
		// Bailing BEFORE touching the row keeps it failed: a pending
		// row with no task behind it would be stuck until restart.
		if (HasTaskForPath(rowPath)) {
			return EnsureResult::Archived;
		}
		// The file (or its whole directory) may have been removed while
		// the record still says done: recreate the directory or the
		// retry would fail for good.
		QDir().mkpath(rowInfo.absolutePath());
		existing->status = int(MonitorFileStatus::pending);
		existing->errorInfo.clear();
		existing->downloadedDate = base::unixtime::now();
		AyuDatabase::Monitor::updateMonitorFile(*existing);
		row = std::move(*existing);
	} else {
		const auto latestVersion = AyuDatabase::Monitor::getLatestFileVersion(userId, peerId, msgId);
		if (!latestVersion.has_value()) {
			AppendSkipEvent(
				userId,
				2,
				peerId,
				item->topicRootId().bare,
				msgId,
				u"error-version-query"_q,
				u"version query failed"_q);
			return EnsureResult::InternalError;
		}
		const auto version = *latestVersion + 1;
		auto path = BuildFilePath(item, version);
		if (path.isEmpty()) {
			return EnsureResult::InternalError;
		}
		// A template without a unique variable can map different
		// messages to the same path; never overwrite an existing
		// file, suffix it instead.
		if (QFileInfo::exists(path)) {
			const auto info = QFileInfo(path);
			const auto base = info.completeBaseName();
			const auto ext = info.suffix().isEmpty()
				? QString()
				: u'.' + info.suffix();
			auto seq = 1;
			while (true) {
				const auto candidate = info.dir().filePath(
					base + u"_%1"_q.arg(seq) + ext);
				if (!QFileInfo::exists(candidate)) {
					path = candidate;
					break;
				}
				++seq;
			}
		}
		const auto dir = QFileInfo(path).absolutePath();
		if (!QDir().mkpath(dir)) {
			AppendSkipEvent(
				userId,
				2,
				peerId,
				item->topicRootId().bare,
				msgId,
				u"error-mkpath"_q,
				u"mkpath failed: %1"_q.arg(dir));
			return EnsureResult::InternalError;
		}
		// Same-path collision guard before the row exists: a pending
		// row with no task behind it would be stuck until restart.
		if (HasTaskForPath(path)) {
			return EnsureResult::InternalError;
		}
		auto fresh = MonitorFile();
		fresh.userId = userId;
		fresh.mediaId = media.mediaId;
		fresh.peerId = peerId;
		fresh.topicId = item->topicRootId().bare;
		fresh.messageId = msgId;
		fresh.version = version;
		fresh.type = typeName;
		fresh.filePath = path.toStdString();
		fresh.fileSize = expectedSize;
		fresh.status = int(MonitorFileStatus::pending);
		fresh.date = item->date();
		fresh.downloadedDate = base::unixtime::now();
		fresh.fromId = sender.fromId;
		fresh.fromName = sender.fromName;
		const auto rowId = AyuDatabase::Monitor::addMonitorFile(fresh);
		if (!rowId.has_value()) {
			AppendSkipEvent(
				userId,
				2,
				peerId,
				item->topicRootId().bare,
				msgId,
				u"error-db-insert"_q,
				u"db insert failed"_q);
			return EnsureResult::InternalError;
		}
		fresh.fakeId = rowId.value();
		row = std::move(fresh);
		if (version >= 2) {
			// Earlier versions were replaced by this one: file them
			// into (DEL) - they are what disappeared from the chat.
			auto older = AyuDatabase::Monitor::getMonitorVersions(
				userId,
				peerId,
				msgId);
			for (auto &file : older) {
				if (file.version < version
					&& file.status == int(MonitorFileStatus::done)) {
					MoveIntoDeletedWithRetry(std::move(file));
				}
			}
		}
		ScheduleMonitorReport(userId);
	}

	const auto rowId = row->fakeId;
	const auto path = QString::fromStdString(row->filePath);
	const auto finish = [=](bool ok, DownloadFailure reason) {
		if (auto existing = AyuDatabase::Monitor::getMonitorFileById(userId, rowId)) {
			if (!ok
				&& existing->status == int(MonitorFileStatus::done)
				&& QFileInfo::exists(path)) {
				// A sibling task for this row already completed, don't
				// downgrade the row over its finished file.
				return;
			}
			existing->status = int(ok ? MonitorFileStatus::done : MonitorFileStatus::failed);
			existing->errorInfo = ok
				? std::string()
				: std::string("download failed: ") + ReasonName(reason);
			existing->downloadedDate = base::unixtime::now();
			AyuDatabase::Monitor::updateMonitorFile(*existing);
			AppendEvent(
				userId,
				ok ? 0 : 2,
				u"download"_q,
				peerId,
				msgId,
				ok
					? u"saved: %1"_q.arg(path)
					: u"failed (%1): %2"_q.arg(
						QString::fromLatin1(ReasonName(reason)),
						path));
			if (ok) {
				// The download may have finished after the message was
				// deleted or replaced: file the result into (DEL).
				const auto latest = AyuDatabase::Monitor::getLatestFileVersion(
					userId,
					peerId,
					msgId);
				if (existing->deletedDate > 0
					|| (latest.has_value() && *latest > existing->version)) {
					MoveIntoDeletedWithRetry(*existing);
				}
			}
			ScheduleMonitorReport(userId);
		}
	};

	// Duplicate-trigger defense lives before the row reset/creation
	// (HasTaskForPath above); the edit-before/edit-after hook pair is
	// additionally split by the pending-status check on reentry.
	if (media.document) {
		EnqueueDocumentDownload(session, media.document, origin, path, finish);
	} else {
		EnqueuePhotoDownload(session, media.photo, *photoSize, origin, path, finish);
	}
	return EnsureResult::Archived;
}

} // namespace

void InvalidateTargetsCache() {
	auto &cache = TargetsCacheInstance();
	cache.userId = 0;
	cache.targets.clear();
	cache.fetched = 0;
}

void SubscribeSession(not_null<Main::Session*> session) {
	session->lifetime().add([=] {
		ClearSessionDownloads(session);
	});

	const auto userId = session->userId().bare & PeerId::kChatTypeMask;
	AyuDatabase::Monitor::failPendingMonitorFiles(userId);
	// Refresh the HTML snapshot after a restart even when no new download
	// event fires (and after an app update replaced the report shell).
	ScheduleMonitorReport(userId);

	session->data().newItemAdded(
	) | rpl::filter([=](not_null<HistoryItem*> item) {
		return IsMonitored(item);
	}) | rpl::on_next([=](not_null<HistoryItem*> item) {
		EnsureMediaDownloaded(item);
	}, session->lifetime());
}

void HandleEditPreApply(not_null<HistoryItem*> item) {
	EnsureMediaDownloaded(item);
}

void HandleEditPostApply(not_null<HistoryItem*> item) {
	EnsureMediaDownloaded(item);
}

void HandleItemDeleted(
		not_null<HistoryItem*> item,
		DeleteReason reason) {
	if (!IsMonitored(item)) {
		return;
	}
	// Capture the media first (existing behavior), then record the
	// deletion itself so the timeline can answer "when was it deleted
	// and in what context".
	const auto result = EnsureMediaDownloaded(item);
	const auto session = &item->history()->session();
	const auto userId = session->userId().bare & PeerId::kChatTypeMask;
	const auto peerId = item->history()->peer->id.value & PeerId::kChatTypeMask;
	const auto msgId = item->id.bare;
	const auto caption = TruncateCaption(item);
	const auto now = base::unixtime::now();
	const auto hasRows = AyuDatabase::Monitor::hasMonitorMessageRows(
		userId,
		peerId,
		msgId);
	if (hasRows) {
		// Stamp every row of the message (all versions, duplicates) with
		// the deletion time and the caption excerpt - one UPDATE.
		AyuDatabase::Monitor::markMonitorFilesDeleted(
			userId,
			peerId,
			msgId,
			now,
			caption);
		// Archived files of the message move into the (DEL) mirror
		// tree, so the folder itself tells the story.
		MoveMessageFilesIntoDeleted(userId, peerId, msgId);
	} else {
		// The message carried media but nothing was archived from it:
		// leave a marker row, or the deletion would leave no trace at
		// all in the timeline.
		const auto pending = ExtractMedia(item);
		if (pending.has_value()) {
			const auto sender = SenderInfoForItem(item);
			auto marker = MonitorFile();
			marker.userId = userId;
			marker.mediaId = pending->mediaId;
			marker.peerId = peerId;
			marker.topicId = item->topicRootId().bare;
			marker.messageId = msgId;
			marker.version = 0;
			marker.type = TypeName(pending->type).toStdString();
			marker.filePath = std::string();
			marker.fileSize = 0;
			marker.status = int(MonitorFileStatus::skipped);
			marker.errorInfo = MarkerErrorInfo(result);
			marker.date = item->date();
			marker.downloadedDate = now;
			marker.deletedDate = now;
			marker.caption = caption;
			marker.fromId = sender.fromId;
			marker.fromName = sender.fromName;
			AyuDatabase::Monitor::addMonitorFile(marker);
		}
	}
	ScheduleMonitorReport(userId);
	AppendEvent(
		userId,
		1,
		u"delete"_q,
		peerId,
		msgId,
		u"deleted (%1)%2"_q
			.arg(DeleteReasonName(reason))
			.arg(caption.empty()
				? QString()
				: u": %1"_q.arg(QString::fromStdString(caption))));
}

} // namespace AyuFeatures::Monitor
