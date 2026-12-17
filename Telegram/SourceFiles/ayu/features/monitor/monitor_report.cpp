// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/monitor/monitor_report.h"

#include "ayu/data/ayu_database.h"
#include "ayu/features/monitor/monitor.h"
#include "base/unixtime.h"
#include "core/application.h"
#include "data/data_channel.h"
#include "data/data_forum.h"
#include "data/data_forum_topic.h"
#include "data/data_peer.h"
#include "data/data_peer_id.h"
#include "data/data_session.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QSaveFile>
#include <QTimer>
#include <QUrl>

#include <algorithm>
#include <map>
#include <set>
#include <tuple>
#include <vector>

namespace AyuFeatures::Monitor {
namespace {

// One rewrite per minute at most: download storms would otherwise
// rewrite the file per terminal state.
constexpr auto kReportThrottleMs = 60 * 1000;
constexpr auto kReportTotalLimit = 2500;
constexpr auto kReportPerPeerReserve = 120;

// Leaked singleton: no destruction-order issues at app exit (the same
// pattern as the queue's tick timer).
QTimer &ReportTimer() {
	static const auto result = new QTimer();
	result->setSingleShot(true);
	return *result;
}

ID &PendingUserId() {
	static ID result = 0;
	return result;
}

[[nodiscard]] QString EscapeHtml(const QString &text) {
	auto out = QString();
	out.reserve(text.size());
	for (const auto ch : text) {
		if (ch == u'&') {
			out += u"&amp;"_q;
		} else if (ch == u'<') {
			out += u"&lt;"_q;
		} else if (ch == u'>') {
			out += u"&gt;"_q;
		} else if (ch == u'"') {
			out += u"&quot;"_q;
		} else if (ch == u'\'') {
			out += u"&#39;"_q;
		} else {
			out += ch;
		}
	}
	return out;
}

// Always write HTML attributes via AppendAttr rather than chained QString::arg():
// percent-encoded URLs (%E2%9B%A9) and arbitrary captions contain %N sequences
// that chained .arg() calls would substitute as placeholders and corrupt.
void AppendAttr(QString &out, QStringView key, const QString &value) {
	out += u' ';
	out += key;
	out += u"=\""_q;
	out += EscapeHtml(value);
	out += u'"';
}

void AppendAttrInt(QString &out, QStringView key, qint64 value) {
	out += u' ';
	out += key;
	out += u"=\""_q;
	out += QString::number(value);
	out += u'"';
}

// Percent-encode a relative file path for href/src: keeps the path
// structure but escapes everything URL-hostile - a "#" in a chat or
// file name would otherwise truncate the link at the fragment.
// Surrogate pairs (emoji are common in chat titles) must be encoded as
// one unit, or their halves corrupt into U+FFFD bytes.
[[nodiscard]] QString EncodeUrlPath(const QString &path) {
	auto out = QString();
	out.reserve(path.size());
	for (auto i = 0; i < path.size();) {
		const auto ch = path[i];
		const auto unreserved = (ch == u'/' || ch == u'-' || ch == u'_'
				|| ch == u'.' || ch == u'~')
			|| (ch >= u'0' && ch <= u'9')
			|| (ch >= u'a' && ch <= u'z')
			|| (ch >= u'A' && ch <= u'Z');
		if (unreserved) {
			out += ch;
			++i;
			continue;
		}
		const auto low = (i + 1 < path.size())
			? path[i + 1]
			: QChar();
		const auto pair = (ch.isHighSurrogate() && low.isLowSurrogate())
			? 2
			: 1;
		const auto bytes = path.mid(i, pair).toUtf8();
		for (const auto b : bytes) {
			out += u'%';
			out += QString::number(uchar(b), 16).rightJustified(2, u'0').toUpper();
		}
		i += pair;
	}
	return out;
}

[[nodiscard]] QString ReportUrl(
		const QString &path,
		const QString &root) {
	if (path.isEmpty()) {
		return QString();
	}
	return IsUnderSaveRoot(path)
		? EncodeUrlPath(path.mid(root.size()))
		: QUrl::fromLocalFile(path).toString();
}

[[nodiscard]] QString ReportTime(int unixtime) {
	return base::unixtime::parse(unixtime).toString(u"MM-dd HH:mm"_q);
}

[[nodiscard]] QString ReportDay(int unixtime) {
	return base::unixtime::parse(unixtime).toString(u"yyyy-MM-dd"_q);
}

[[nodiscard]] std::map<ID, Main::Session*> CollectActiveSessions() {
	auto sessions = std::map<ID, Main::Session*>();
	for (const auto &entry : Core::App().domain().accounts()) {
		const auto account = entry.account.get();
		if (account && account->sessionExists()) {
			auto &session = account->session();
			const auto uid = session.userId().bare & PeerId::kChatTypeMask;
			sessions.emplace(uid, &session);
		}
	}
	return sessions;
}

[[nodiscard]] QString FormatBytes(int64 bytes) {
	constexpr auto kb = int64(1024);
	constexpr auto mb = kb * 1024;
	constexpr auto gb = mb * 1024;
	if (bytes >= gb) {
		return u"%1 GB"_q.arg(QString::number(bytes / double(gb), 'f', 1));
	} else if (bytes >= mb) {
		return u"%1 MB"_q.arg(QString::number(bytes / double(mb), 'f', 1));
	} else if (bytes >= kb) {
		return u"%1 KB"_q.arg(qint64(bytes / kb));
	}
	return u"%1 B"_q.arg(qint64(bytes));
}

[[nodiscard]] QString TypeLabel(const std::string &type) {
	if (type == "photo") {
		return u"Photo"_q;
	} else if (type == "video") {
		return u"Video"_q;
	} else if (type == "gif") {
		return u"GIF"_q;
	} else if (type == "video_note") {
		return u"Video note"_q;
	} else if (type == "audio") {
		return u"Audio"_q;
	} else if (type == "voice") {
		return u"Voice"_q;
	} else if (type == "document") {
		return u"Document"_q;
	}
	return QString::fromStdString(type);
}

[[nodiscard]] QString MediaTypeIconSvg(const std::string &type) {
	if (type == "video" || type == "video_note") {
		return uR"HTML(<svg width="26" height="26" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><polygon points="6 3 20 12 6 21 6 3"/></svg>)HTML"_q;
	} else if (type == "gif") {
		return uR"HTML(<svg width="26" height="26" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><rect x="2" y="4" width="20" height="16" rx="2"/><path d="M10 9l5 3-5 3V9z"/></svg>)HTML"_q;
	} else if (type == "voice" || type == "audio") {
		return uR"HTML(<svg width="26" height="26" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M12 2a3 3 0 0 0-3 3v7a3 3 0 0 0 6 0V5a3 3 0 0 0-3-3Z"/><path d="M19 10v2a7 7 0 0 1-14 0v-2"/><line x1="12" y1="19" x2="12" y2="22"/></svg>)HTML"_q;
	}
	return uR"HTML(<svg width="26" height="26" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M14 2H6a2 2 0 0 0-2 2v16a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2V8z"/><polyline points="14 2 14 8 20 8"/></svg>)HTML"_q;
}

[[nodiscard]] bool LooksLikeDateFolder(const QString &seg) {
	return (seg.size() == 10)
		&& seg[4] == u'-'
		&& seg[7] == u'-'
		&& seg[0].isDigit() && seg[1].isDigit()
		&& seg[2].isDigit() && seg[3].isDigit()
		&& seg[5].isDigit() && seg[6].isDigit()
		&& seg[8].isDigit() && seg[9].isDigit();
}

struct ParsedPostFolder {
	bool matched = false;
	QString postId;
	QString title;
};

[[nodiscard]] ParsedPostFolder ParsePostSegment(const QString &seg) {
	if (!seg.startsWith(u"post"_q) || seg.size() <= 4) {
		return {};
	}
	auto j = 4;
	while (j < seg.size() && seg[j].isDigit()) {
		++j;
	}
	if (j == 4) {
		return {};
	}
	if (j == seg.size()) {
		return { true, seg.mid(4), QString() };
	}
	if (seg[j] == u'_') {
		return { true, seg.mid(4, j - 4), seg.mid(j + 1) };
	}
	return {};
}

struct PathFolders {
	QString chatFolder;
	QString topicOrPostFolder;
	ParsedPostFolder post;
};

// Inspect a relative path under saveRoot:
// {chat_title}/[(DEL)/][{topic}|{post}/]{yyyy-MM-dd}/{file}
[[nodiscard]] PathFolders ParseRelFolders(const QString &rel) {
	auto out = PathFolders();
	if (rel.isEmpty()) {
		return out;
	}
	const auto parts = rel.split(QChar('/'), Qt::SkipEmptyParts);
	if (parts.size() < 2) {
		return out;
	}
	auto idx = 0;
	if (parts[idx] == u"(DEL)"_q && idx + 1 < parts.size()) {
		++idx;
	}
	if (idx + 1 >= parts.size()) {
		return out;
	}
	if (!LooksLikeDateFolder(parts[idx])) {
		out.chatFolder = parts[idx];
		++idx;
	}
	// Skip the trailing filename segment; examine middle directory folders.
	for (; idx + 1 < parts.size(); ++idx) {
		const auto &seg = parts[idx];
		if (seg == u"(DEL)"_q) {
			continue;
		}
		if (LooksLikeDateFolder(seg)) {
			break;
		}
		const auto parsed = ParsePostSegment(seg);
		if (parsed.matched) {
			out.topicOrPostFolder = seg;
			out.post = parsed;
			break;
		}
		if (out.topicOrPostFolder.isEmpty()) {
			out.topicOrPostFolder = seg;
		}
	}
	return out;
}

struct Grouped {
	ID userId = 0;
	ID peerId = 0;
	ID topicId = 0;
	int messageId = 0;
	int ts = 0;
	int deletedTs = 0;
	int maxRealVersion = 0;
	bool hasDeleted = false;
	bool hasReplaced = false;
	bool hasDuplicate = false;
	bool hasFailed = false;
	QString chatName;
	QString contextKind;  // "topic" | "post" | ""
	QString contextKey;   // per-chat sub-scope key (e.g. "topic:...", "post:112483", "_direct")
	QString contextLabel; // human-readable badge/tree text
	QString link;
	QString caption;
	ID senderId = 0;
	QString senderName;
	std::vector<const MonitorFile *> rows;
};

struct SubScopeNode {
	QString key;
	QString kind; // "topic" | "post" | "direct"
	QString label;
	int count = 0;
	int deletedCount = 0;
	int latestTs = 0;
};

struct ChatNode {
	ID peerId = 0;
	QString name;
	int count = 0;
	int deletedCount = 0;
	int latestTs = 0;
	std::vector<SubScopeNode> children;
};

struct SenderNode {
	ID id = 0;
	QString name;
	int count = 0;
	int deletedCount = 0;
	int latestTs = 0;
};

struct ReportSummary {
	int deletedGroups = 0;
	int replacedGroups = 0;
	int duplicateGroups = 0;
	int failedGroups = 0;
	int64 totalBytes = 0;
	std::vector<ChatNode> chatTree;
	std::vector<SenderNode> senders;
	std::set<std::string> presentTypes;
};

void CollectReportGroups(
		const std::vector<MonitorFile> &rows,
		const std::map<ID, Main::Session*> &sessions,
		const QString &root,
		std::vector<Grouped> &groups,
		ReportSummary &summary) {
	auto groupIndex = std::map<std::tuple<ID, ID, int>, size_t>();
	for (const auto &row : rows) {
		if (row.status == int(MonitorFileStatus::done)) {
			summary.totalBytes += row.fileSize;
		}
		const auto key = std::tuple(row.userId, row.peerId, row.messageId);
		const auto it = groupIndex.find(key);
		const auto index = (it == end(groupIndex))
			? groups.size()
			: it->second;
		if (it == end(groupIndex)) {
			groups.push_back(Grouped{
				.userId = row.userId,
				.peerId = row.peerId,
				.topicId = row.topicId,
				.messageId = row.messageId,
			});
			groupIndex.emplace(key, index);
		}
		auto &group = groups[index];
		group.rows.push_back(&row);
		const auto rowTs = (row.date > 0)
			? row.date
			: ((row.downloadedDate > 0)
				? row.downloadedDate
				: row.deletedDate);
		group.ts = std::max(group.ts, rowTs);
		if (group.topicId == 0 && row.topicId > 0) {
			group.topicId = row.topicId;
		}
		if (group.caption.isEmpty() && !row.caption.empty()) {
			group.caption = QString::fromStdString(row.caption);
		}
	}

	struct ChatAccum {
		QString name;
		int count = 0;
		int deletedCount = 0;
		int latestTs = 0;
		std::map<QString, SubScopeNode> subs;
	};
	auto chatMap = std::map<ID, ChatAccum>();
	auto senderMap = std::map<ID, SenderNode>();

	for (auto &group : groups) {
		auto peerLoadedOk = false;
		auto peerIsForum = false;
		const auto sit = sessions.find(group.userId);
		const auto session = (sit != end(sessions)) ? sit->second : nullptr;
		if (session) {
			auto &data = session->data();
			const auto candidates = {
				peerFromChannel(ChannelId(group.peerId)),
				peerFromChat(ChatId(group.peerId)),
				peerFromUser(UserId(group.peerId)),
			};
			for (const auto &candidate : candidates) {
				if (const auto peer = data.peerLoaded(candidate)) {
					peerLoadedOk = true;
					peerIsForum = peer->isForum();
					group.chatName = peer->name();
					if (peer->isChannel() || peer->isMegagroup()) {
						group.link = u"https://t.me/c/%1/%2"_q
							.arg(group.peerId)
							.arg(group.messageId);
					}
					if (peerIsForum && group.topicId > 0) {
						if (const auto channel = peer->asChannel()) {
							if (const auto forum = channel->forum()) {
								if (const auto topic = forum->topicFor(
										MsgId(group.topicId))) {
									group.contextKind = u"topic"_q;
									group.contextLabel = topic->title();
									group.contextKey = u"topic:%1"_q.arg(group.topicId);
								}
							}
						}
						if (group.contextLabel.isEmpty()
							&& MsgId(group.topicId) == Data::ForumTopic::kGeneralId) {
							group.contextKind = u"topic"_q;
							group.contextLabel = u"General"_q;
							group.contextKey = u"topic:%1"_q.arg(group.topicId);
						}
					}
					break;
				}
			}
		}

		auto diskChatName = QString();
		for (const auto *row : group.rows) {
			const auto isMarker = (row->status == int(MonitorFileStatus::skipped))
				&& row->filePath.empty();
			const auto isDuplicate = (row->status == int(MonitorFileStatus::skipped))
				&& !row->filePath.empty();
			if (!isMarker && !isDuplicate) {
				group.maxRealVersion = std::max(group.maxRealVersion, row->version);
			}
			if (row->deletedDate > 0) {
				group.hasDeleted = true;
				group.deletedTs = std::max(group.deletedTs, row->deletedDate);
			}
			if (isDuplicate) {
				group.hasDuplicate = true;
			}
			if (row->status == int(MonitorFileStatus::failed)) {
				group.hasFailed = true;
			}
			if (group.senderId == 0 && row->fromId > 0) {
				group.senderId = row->fromId;
				group.senderName = QString::fromStdString(row->fromName);
			}
			if (!row->type.empty()) {
				summary.presentTypes.insert(row->type);
			}
			if (!row->filePath.empty()) {
				const auto path = QString::fromStdString(row->filePath);
				const auto rel = IsUnderSaveRoot(path)
					? path.mid(root.size())
					: QString();
				const auto folders = ParseRelFolders(rel);
				if (diskChatName.isEmpty() && !folders.chatFolder.isEmpty()) {
					diskChatName = folders.chatFolder;
				}
				if (group.contextLabel.isEmpty() && !folders.topicOrPostFolder.isEmpty()) {
					if (folders.post.matched) {
						group.contextKind = u"post"_q;
						group.contextKey = u"post:%1"_q.arg(folders.post.postId);
						group.contextLabel = folders.post.title.isEmpty()
							? u"Post #%1"_q.arg(folders.post.postId)
							: u"#%1 · %2"_q.arg(folders.post.postId, folders.post.title);
					} else {
						group.contextKind = u"topic"_q;
						group.contextKey = (group.topicId > 0)
							? u"topic:%1"_q.arg(group.topicId)
							: u"topic:%1"_q.arg(folders.topicOrPostFolder);
						group.contextLabel = folders.topicOrPostFolder;
					}
				}
			}
		}

		if (group.senderId > 0) {
			if (group.senderId == group.peerId) {
				// Channel posts, private chats and anonymous admins send
				// as the chat itself: the chat name already tells it.
				group.senderId = 0;
				group.senderName.clear();
			} else {
				if (session) {
					auto &data = session->data();
					const auto senderCandidates = {
						peerFromUser(UserId(group.senderId)),
						peerFromChannel(ChannelId(group.senderId)),
						peerFromChat(ChatId(group.senderId)),
					};
					for (const auto &candidate : senderCandidates) {
						if (const auto sender = data.peerLoaded(candidate)) {
							const auto liveName = sender->name();
							if (!liveName.isEmpty()) {
								group.senderName = liveName;
							}
							break;
						}
					}
				}
				if (group.senderName.isEmpty()) {
					group.senderName = u"#%1"_q.arg(group.senderId);
				}
			}
		}

		if (group.senderId > 0) {
			auto &sender = senderMap[group.senderId];
			sender.id = group.senderId;
			if (!group.senderName.isEmpty()
				&& (sender.name.isEmpty() || group.ts >= sender.latestTs)) {
				sender.name = group.senderName;
			}
			++sender.count;
			if (group.hasDeleted) {
				++sender.deletedCount;
			}
			sender.latestTs = std::max(sender.latestTs, group.ts);
		}

		if (!peerLoadedOk || group.chatName.isEmpty()) {
			group.chatName = diskChatName.isEmpty()
				? u"chat %1"_q.arg(group.peerId)
				: diskChatName;
		}
		if (group.contextLabel.isEmpty() && peerIsForum && group.topicId > 0) {
			group.contextKind = u"topic"_q;
			group.contextKey = u"topic:%1"_q.arg(group.topicId);
			group.contextLabel = u"Topic #%1"_q.arg(group.topicId);
		}
		if (group.contextKey.isEmpty()) {
			group.contextKey = u"_direct"_q;
		}

		group.hasReplaced = (group.maxRealVersion > 1);
		if (group.hasDeleted) {
			++summary.deletedGroups;
		}
		if (group.hasReplaced) {
			++summary.replacedGroups;
		}
		if (group.hasDuplicate) {
			++summary.duplicateGroups;
		}
		if (group.hasFailed) {
			++summary.failedGroups;
		}

		// Sort versions inside a group ascending (v1 -> v2) so replaced
		// originals sit next to their replacements left-to-right.
		std::stable_sort(
			group.rows.begin(),
			group.rows.end(),
			[](const MonitorFile *a, const MonitorFile *b) {
				const auto rank = [](const MonitorFile *r) {
					return (r->status == int(MonitorFileStatus::skipped)) ? 1 : 0;
				};
				if (rank(a) != rank(b)) {
					return rank(a) < rank(b);
				}
				if (a->version != b->version) {
					return a->version < b->version;
				}
				return a->fakeId < b->fakeId;
			});

		auto &acc = chatMap[group.peerId];
		if (acc.name.isEmpty() || peerLoadedOk) {
			acc.name = group.chatName;
		}
		++acc.count;
		if (group.hasDeleted) {
			++acc.deletedCount;
		}
		acc.latestTs = std::max(acc.latestTs, group.ts);

		auto &sub = acc.subs[group.contextKey];
		if (sub.key.isEmpty()) {
			sub.key = group.contextKey;
			sub.kind = group.contextKind.isEmpty() ? u"direct"_q : group.contextKind;
			sub.label = group.contextLabel.isEmpty()
				? u"Direct / Unthreaded"_q
				: group.contextLabel;
		} else if (sub.label.startsWith(u"Topic #"_q)
			&& !group.contextLabel.isEmpty()
			&& !group.contextLabel.startsWith(u"Topic #"_q)) {
			sub.label = group.contextLabel;
		}
		++sub.count;
		if (group.hasDeleted) {
			++sub.deletedCount;
		}
		sub.latestTs = std::max(sub.latestTs, group.ts);
	}

	// Keep day-grouped sections strictly monotonic by message time.
	std::stable_sort(
		groups.begin(),
		groups.end(),
		[](const Grouped &a, const Grouped &b) {
			if (a.ts != b.ts) {
				return a.ts > b.ts;
			}
			return a.messageId > b.messageId;
		});

	summary.chatTree.reserve(chatMap.size());
	for (auto &[peerId, acc] : chatMap) {
		auto node = ChatNode{
			.peerId = peerId,
			.name = acc.name,
			.count = acc.count,
			.deletedCount = acc.deletedCount,
			.latestTs = acc.latestTs,
		};
		// Only expose sub-levels when a chat actually has topics or posts
		// (a plain single-level chat stays a clean leaf without a redundant child).
		const auto hasNested = std::any_of(
			acc.subs.begin(),
			acc.subs.end(),
			[](const auto &kv) { return kv.first != u"_direct"_q; });
		if (hasNested) {
			node.children.reserve(acc.subs.size());
			for (auto &[k, sub] : acc.subs) {
				node.children.push_back(std::move(sub));
			}
			std::sort(
				node.children.begin(),
				node.children.end(),
				[](const SubScopeNode &a, const SubScopeNode &b) {
					if (a.kind == u"direct"_q && b.kind != u"direct"_q) {
						return false;
					}
					if (a.kind != u"direct"_q && b.kind == u"direct"_q) {
						return true;
					}
					if (a.latestTs != b.latestTs) {
						return a.latestTs > b.latestTs;
					}
					return a.count > b.count;
				});
		}
		summary.chatTree.push_back(std::move(node));
	}
	std::sort(
		summary.chatTree.begin(),
		summary.chatTree.end(),
		[](const ChatNode &a, const ChatNode &b) {
			if (a.latestTs != b.latestTs) {
				return a.latestTs > b.latestTs;
			}
			return a.count > b.count;
		});

	summary.senders.reserve(senderMap.size());
	for (auto &[id, node] : senderMap) {
		summary.senders.push_back(std::move(node));
	}
	std::sort(
		summary.senders.begin(),
		summary.senders.end(),
		[](const SenderNode &a, const SenderNode &b) {
			if (a.count != b.count) {
				return a.count > b.count;
			}
			if (a.latestTs != b.latestTs) {
				return a.latestTs > b.latestTs;
			}
			return a.id < b.id;
		});
}

void AppendHeadStyles(QString &html) {
	// Split across raw string chunks (<8 KB each) to stay well below
	// MSVC's 16,380-byte single string literal limit.
	html += uR"HTML(<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Monitor Report</title>
<link rel="icon" type="image/svg+xml" href="data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24' fill='none' stroke='%231677ff' stroke-width='2' stroke-linecap='round' stroke-linejoin='round'%3E%3Cpath d='M21 15v4a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2v-4'/%3E%3Cpolyline points='7 10 12 15 17 10'/%3E%3Cline x1='12' y1='15' x2='12' y2='3'/%3E%3C/svg%3E">
<style>
:root{
  --bg-layout:#f5f5f5;--bg-container:#fff;--bg-subtle:#fafafa;--bg-hover:rgba(0,0,0,.04);
  --ink-1:rgba(0,0,0,.88);--ink-2:rgba(0,0,0,.65);--ink-3:rgba(0,0,0,.56);--ink-4:rgba(0,0,0,.35);
  --border:#d9d9d9;--border-soft:#f0f0f0;
  --primary:#1677ff;--primary-hover:#4096ff;--primary-active:#0958d9;--primary-bg:#e6f4ff;--primary-border:#91caff;
  --error:#ff4d4f;--error-text:#cf1322;--error-bg:#fff2f0;--error-border:#ffccc7;
  --warn:#fa8c16;--warn-text:#d46b08;--warn-bg:#fff7e6;--warn-border:#ffd591;
  --shadow-card:0 1px 2px 0 rgba(0,0,0,.03),0 1px 6px -1px rgba(0,0,0,.02),0 2px 4px 0 rgba(0,0,0,.02);
  --shadow-popup:0 6px 16px 0 rgba(0,0,0,.08),0 3px 6px -4px rgba(0,0,0,.12),0 9px 28px 8px rgba(0,0,0,.05);
  --r-sm:4px;--r-md:6px;--r-lg:8px;
  --ease:cubic-bezier(.645,.045,.355,1);
  --font-sans:-apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,"Helvetica Neue",Arial,"Noto Sans",sans-serif;
  --font-mono:"SFMono-Regular",Consolas,"Liberation Mono",Menlo,Courier,monospace;
}
*,*::before,*::after{box-sizing:border-box}
html{background:var(--bg-layout);color:var(--ink-1);font:400 14px/1.5714 var(--font-sans);-webkit-font-smoothing:antialiased}
body{margin:0;min-height:100vh}
button,input,select{font:inherit;color:inherit}
:where(a,button,input,select):focus-visible{outline:2px solid var(--primary);outline-offset:2px}
.topbar{background:var(--bg-container);border-bottom:1px solid var(--border-soft)}
.topbar-inner{max-width:1360px;margin:0 auto;padding:16px 24px 14px;display:flex;align-items:center;justify-content:space-between;gap:16px;flex-wrap:wrap}
.brand{display:flex;align-items:center;gap:12px;min-width:0}
.brand-icon{width:36px;height:36px;border-radius:var(--r-lg);background:var(--primary-bg);color:var(--primary);display:grid;place-items:center;flex-shrink:0}
.brand h1{margin:0;font-size:20px;font-weight:600;line-height:28px;letter-spacing:-.01em}
.brand-meta{margin:2px 0 0;font-size:12px;line-height:20px;color:var(--ink-3);font-variant-numeric:tabular-nums}
.brand-meta span{white-space:nowrap}
.seg{display:inline-flex;align-items:center;padding:3px;background:var(--bg-hover);border-radius:var(--r-md);gap:2px;flex-wrap:wrap}
.seg-btn{appearance:none;border:0;background:transparent;border-radius:var(--r-sm);padding:4px 10px;height:28px;display:inline-flex;align-items:center;gap:6px;font-size:13px;color:var(--ink-2);cursor:pointer;transition:color .15s var(--ease),background-color .15s var(--ease),box-shadow .15s var(--ease);white-space:nowrap}
.seg-btn:hover:not([aria-pressed="true"]){color:var(--ink-1);background:var(--bg-hover)}
.seg-btn[aria-pressed="true"]{background:var(--bg-container);color:var(--ink-1);font-weight:600;box-shadow:0 1px 2px rgba(0,0,0,.08)}
.seg-dot{width:6px;height:6px;border-radius:999px;flex-shrink:0}
.seg-dot.del{background:var(--error)}.seg-dot.rep{background:var(--warn)}.seg-dot.dup{background:var(--ink-3)}.seg-dot.fail{background:var(--error-text)}
.seg-cnt{font-size:12px;color:var(--ink-3);font-variant-numeric:tabular-nums}
.seg-btn[aria-pressed="true"] .seg-cnt{color:var(--primary)}
.toolbar-wrap{position:sticky;top:0;z-index:20;background:rgba(255,255,255,.94);backdrop-filter:blur(8px);border-bottom:1px solid var(--border-soft)}
.toolbar{max-width:1360px;margin:0 auto;padding:10px 24px;display:flex;align-items:center;gap:8px;flex-wrap:wrap}
.search-box{position:relative;flex:1 1 240px;min-width:180px;display:flex;align-items:center}
.search-icon{position:absolute;left:10px;color:var(--ink-3);pointer-events:none}
.ctrl{height:32px;border:1px solid var(--border);border-radius:var(--r-md);background:var(--bg-container);color:var(--ink-1);font-size:13px;transition:border-color .15s var(--ease),box-shadow .15s var(--ease)}
.ctrl:hover{border-color:var(--primary-hover)}
.ctrl:focus{outline:none;border-color:var(--primary);box-shadow:0 0 0 2px rgba(22,119,255,.16)}
.search-input{width:100%;padding:4px 30px 4px 32px}
.search-input::placeholder{color:var(--ink-4)}
.search-input::-webkit-search-cancel-button{-webkit-appearance:none}
.search-clear{position:absolute;right:6px;width:20px;height:20px;border:0;border-radius:999px;background:rgba(0,0,0,.08);color:var(--ink-2);display:grid;place-items:center;cursor:pointer;padding:0}
.search-clear:hover{background:rgba(0,0,0,.16);color:var(--ink-1)}
.search-clear[hidden]{display:none}
)HTML"_q;

	html += uR"HTML(
.select-ctrl{padding:0 28px 0 10px;max-width:210px;cursor:pointer;appearance:none;background-image:url("data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' width='12' height='12' viewBox='0 0 24 24' fill='none' stroke='rgba(0,0,0,0.45)' stroke-width='2' stroke-linecap='round' stroke-linejoin='round'%3E%3Cpath d='m6 9 6 6 6-6'/%3E%3C/svg%3E");background-repeat:no-repeat;background-position:right 9px center;text-overflow:ellipsis}
.sider-toggle{height:32px;padding:0 10px;border:1px solid var(--border);border-radius:var(--r-md);background:var(--bg-container);color:var(--ink-2);display:inline-flex;align-items:center;gap:6px;cursor:pointer;font-size:13px;white-space:nowrap;transition:border-color .15s var(--ease),color .15s var(--ease)}
.sider-toggle:hover{border-color:var(--primary-hover);color:var(--primary)}
.scope-chip{display:inline-flex;align-items:center;gap:6px;height:26px;padding:0 8px 0 10px;background:var(--primary-bg);border:1px solid var(--primary-border);border-radius:var(--r-sm);color:var(--primary-active);font-size:12px;max-width:280px}
.scope-chip[hidden]{display:none}
.scope-chip span{overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.scope-chip button{border:0;background:transparent;color:inherit;cursor:pointer;padding:0 2px;line-height:1;font-size:14px}
.toolbar-right{margin-left:auto;display:flex;align-items:center;gap:8px}
.result-count{font-size:12px;color:var(--ink-3);font-variant-numeric:tabular-nums;white-space:nowrap}
.btn-link{border:0;background:transparent;color:var(--primary);padding:4px 6px;border-radius:var(--r-sm);cursor:pointer;font-size:13px}
.btn-link:hover{color:var(--primary-hover);background:var(--primary-bg)}
.btn-link[hidden]{display:none}
.shell{max-width:1360px;margin:0 auto;padding:18px 24px 72px;display:flex;align-items:flex-start;gap:20px}
.sider{width:288px;flex-shrink:0;position:sticky;top:62px;max-height:calc(100vh - 80px);display:flex;flex-direction:column;background:var(--bg-container);border:1px solid var(--border-soft);border-radius:var(--r-lg);box-shadow:var(--shadow-card);overflow:hidden}
body.sider-collapsed .sider{display:none}
.sider-head{padding:10px 12px;border-bottom:1px solid var(--border-soft);display:flex;flex-direction:column;gap:8px}
.sider-title-row{display:flex;align-items:center;justify-content:space-between;gap:8px}
.sider-tabs{display:flex;flex:1;align-items:center;gap:2px;background:rgba(0,0,0,.04);border-radius:var(--r-md);padding:3px}
.sider-tab{appearance:none;border:0;background:transparent;border-radius:var(--r-sm);height:28px;padding:0 8px;font-size:13px;color:var(--ink-2);cursor:pointer;display:inline-flex;align-items:center;justify-content:center;gap:6px;flex:1;position:relative;transition:color .15s var(--ease),background-color .15s var(--ease),box-shadow .15s var(--ease)}
.sider-tab:hover:not([aria-selected="true"]){color:var(--ink-1);background:var(--bg-hover)}
.sider-tab[aria-selected="true"]{background:var(--bg-container);color:var(--ink-1);font-weight:600;box-shadow:0 1px 2px rgba(0,0,0,.08)}
.sider-tab .tab-cnt{font-size:11px;color:var(--ink-3);font-variant-numeric:tabular-nums}
.sider-tab[aria-selected="true"] .tab-cnt{color:var(--primary)}
.sider-tab.has-filter::after{content:"";position:absolute;top:6px;right:7px;width:6px;height:6px;border-radius:99px;background:var(--primary)}
.sider-close{display:none;border:0;background:transparent;color:var(--ink-3);cursor:pointer;padding:2px 6px;border-radius:var(--r-sm)}
.sider-filter{width:100%;height:28px;padding:2px 8px;border:1px solid var(--border);border-radius:var(--r-sm);font-size:12px;background:var(--bg-subtle)}
.sider-filter:focus{outline:none;border-color:var(--primary);background:var(--bg-container)}
.tree{overflow-y:auto;padding:6px;scrollbar-width:thin}
.tree-item{display:flex;align-items:center;gap:4px;min-height:32px;padding:4px 8px;border-radius:var(--r-md);cursor:pointer;font-size:13px;color:var(--ink-2);transition:background-color .12s var(--ease),color .12s var(--ease);user-select:none}
.tree-item:hover{background:var(--bg-hover);color:var(--ink-1)}
.tree-item:focus-visible{outline:2px solid var(--primary);outline-offset:-2px}
.tree-item.selected{background:var(--primary-bg);color:var(--primary-active);font-weight:600}
.tree-item[hidden],.tree-children[hidden],.tree-group[hidden]{display:none}
.tree-exp{width:20px;height:20px;flex-shrink:0;border:0;background:transparent;border-radius:var(--r-sm);display:grid;place-items:center;color:var(--ink-3);cursor:pointer;padding:0;transition:transform .15s var(--ease)}
.tree-exp:hover{background:rgba(0,0,0,.06);color:var(--ink-1)}
.tree-exp[aria-expanded="true"] svg{transform:rotate(90deg)}
.tree-spacer{width:20px;flex-shrink:0}
.tree-label{flex:1;min-width:0;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.tree-badges{display:inline-flex;align-items:center;gap:5px;flex-shrink:0;font-size:11px;font-variant-numeric:tabular-nums}
.tree-del{color:var(--error-text);background:var(--error-bg);padding:0 5px;border-radius:99px;line-height:16px}
.tree-cnt{color:var(--ink-3)}
.tree-item.selected .tree-cnt{color:var(--primary)}
.tree-children{padding-left:18px;margin:2px 0 4px}
.tree-sub-item{min-height:28px;padding:3px 8px;font-size:12px}
.tree-kind{flex-shrink:0;font-size:10px;line-height:15px;padding:0 4px;border-radius:3px;background:rgba(0,0,0,.05);color:var(--ink-3);font-family:var(--font-mono)}
.tree-kind.post{background:#fff7e6;color:#d46b08}
.tree-id{flex-shrink:0;font-family:var(--font-mono);font-size:10px;color:var(--ink-3)}
.sender-avatar{width:20px;height:20px;flex-shrink:0;border-radius:999px;background:var(--bg-hover);color:var(--ink-3);display:grid;place-items:center}
.sider-backdrop{display:none}
main#feed{flex:1;min-width:0}
.day-header{display:flex;align-items:center;gap:10px;margin:20px 0 10px;font-size:12px;font-weight:600;color:var(--ink-3);font-variant-numeric:tabular-nums}
.day-header:first-child{margin-top:0}
.day-header::after{content:"";flex:1;height:1px;background:var(--border-soft)}
.day-header[hidden]{display:none}
.group{background:var(--bg-container);border:1px solid var(--border-soft);border-radius:var(--r-lg);box-shadow:var(--shadow-card);padding:16px 20px;margin-bottom:12px;transition:border-color .15s var(--ease),box-shadow .15s var(--ease);content-visibility:auto;contain-intrinsic-size:auto 240px}
.group:hover{border-color:var(--border)}
.group[data-deleted="1"]{box-shadow:var(--shadow-card),inset 3px 0 0 var(--error)}
.group[data-deleted="0"][data-replaced="1"]{box-shadow:var(--shadow-card),inset 3px 0 0 var(--warn)}
.group[hidden]{display:none}
)HTML"_q;

	html += uR"HTML(
.ghead{display:flex;align-items:center;justify-content:space-between;gap:12px;flex-wrap:wrap}
.ghead-left{display:flex;align-items:center;gap:8px;flex-wrap:wrap;min-width:0}
.chat{font-size:15px;font-weight:600;color:var(--ink-1)}
.topic-pill{font-size:12px;color:var(--ink-2);background:var(--bg-hover);border-radius:var(--r-sm);padding:1px 7px;max-width:300px;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.topic-pill.post{background:var(--warn-bg);color:var(--warn-text)}
.msgid{font-family:var(--font-mono);font-size:12px;color:var(--ink-3);font-variant-numeric:tabular-nums}
.sender{font-size:12px;color:var(--ink-2);max-width:180px;overflow:hidden;text-overflow:ellipsis;white-space:nowrap;border:0;background:transparent;padding:0;cursor:pointer;text-align:left}
.sender:hover{color:var(--primary)}
.mtime{font-size:12px;color:var(--ink-3);font-variant-numeric:tabular-nums}
.ghead-actions{display:flex;align-items:center;gap:8px}
.chat-link{display:inline-flex;align-items:center;gap:4px;font-size:12px;color:var(--primary);text-decoration:none;padding:3px 8px;border-radius:var(--r-sm);transition:background-color .15s var(--ease),color .15s var(--ease)}
.chat-link:hover{background:var(--primary-bg);color:var(--primary-active)}
.cap{margin:10px 0 0;padding:8px 12px;background:var(--bg-subtle);border-left:2px solid var(--border);border-radius:0 var(--r-sm) var(--r-sm) 0;color:var(--ink-2);font-size:13px;line-height:1.55;white-space:pre-wrap;word-break:break-word}
.tag{display:inline-flex;align-items:center;gap:4px;border-radius:var(--r-sm);padding:0 7px;height:22px;font-size:12px;line-height:20px;border:1px solid var(--border);background:var(--bg-subtle);color:var(--ink-2);white-space:nowrap;font-variant-numeric:tabular-nums}
.tag.del{background:var(--error-bg);border-color:var(--error-border);color:var(--error-text)}
.tag.rep{background:var(--warn-bg);border-color:var(--warn-border);color:var(--warn-text)}
.tag.dup{background:rgba(0,0,0,.03);border-color:var(--border);color:var(--ink-2)}
.tag.fail{background:var(--error-bg);border-color:var(--error-border);color:var(--error-text)}
.tag.pend{background:var(--primary-bg);border-color:var(--primary-border);color:var(--primary-active)}
.files{display:grid;grid-template-columns:repeat(auto-fill,minmax(190px,1fr));gap:12px;margin-top:12px}
.file{display:flex;flex-direction:column;border:1px solid var(--border-soft);border-radius:var(--r-lg);overflow:hidden;text-decoration:none;color:inherit;background:var(--bg-container);transition:border-color .15s var(--ease),box-shadow .15s var(--ease)}
.file:hover{border-color:var(--primary-border);box-shadow:0 4px 12px rgba(0,0,0,.06)}
.thumb-wrap{position:relative;width:100%;height:134px;background:var(--bg-layout);overflow:hidden}
.thumb{width:100%;height:100%;object-fit:cover;display:block;transition:transform .25s var(--ease)}
.file:hover .thumb{transform:scale(1.03)}
.thumb-placeholder{width:100%;height:100%;display:flex;flex-direction:column;align-items:center;justify-content:center;gap:6px;color:var(--ink-3);background:linear-gradient(180deg,#fafafa 0%,#f0f2f5 100%)}
.thumb-placeholder span{font-size:11px;font-weight:600;letter-spacing:.04em;text-transform:uppercase;padding:2px 7px;border-radius:var(--r-sm);background:rgba(0,0,0,.05);color:var(--ink-2)}
.ver-pill{position:absolute;top:8px;left:8px;padding:1px 6px;border-radius:var(--r-sm);background:rgba(0,0,0,.65);color:#fff;font-family:var(--font-mono);font-size:11px;line-height:18px;backdrop-filter:blur(4px)}
.fmeta{padding:10px 12px;display:flex;flex-direction:column;gap:6px;flex:1}
.fname{font-size:13px;font-weight:500;line-height:1.4;color:var(--ink-1);overflow:hidden;display:-webkit-box;-webkit-line-clamp:2;-webkit-box-orient:vertical;overflow-wrap:anywhere;word-break:normal}
.ftags{display:flex;flex-wrap:wrap;gap:4px}
.fsub{margin-top:auto;display:flex;align-items:center;justify-content:space-between;gap:6px;font-size:12px;color:var(--ink-3);font-variant-numeric:tabular-nums}
.fnote{overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.note{margin:12px 0 0;padding:10px 12px;border:1px dashed var(--error-border);background:var(--error-bg);border-radius:var(--r-md);color:var(--error-text);font-size:13px;display:flex;align-items:center;gap:8px;flex-wrap:wrap}
.empty-state{background:var(--bg-container);border:1px solid var(--border-soft);border-radius:var(--r-lg);padding:56px 24px;text-align:center;color:var(--ink-3)}
.empty-state[hidden]{display:none}
.empty-title{margin:12px 0 4px;font-size:15px;font-weight:600;color:var(--ink-1)}
.empty-desc{margin:0 0 16px;font-size:13px}
.btn-default{height:32px;padding:0 15px;border-radius:var(--r-md);border:1px solid var(--border);background:var(--bg-container);color:var(--ink-1);cursor:pointer;transition:border-color .15s var(--ease),color .15s var(--ease)}
.btn-default:hover{border-color:var(--primary-hover);color:var(--primary-hover)}
.btn-primary{height:32px;padding:0 15px;border-radius:var(--r-md);border:1px solid var(--primary);background:var(--primary);color:#fff;cursor:pointer;text-decoration:none;display:inline-flex;align-items:center;gap:6px;transition:background-color .15s var(--ease)}
.btn-primary:hover{background:var(--primary-hover);border-color:var(--primary-hover)}
.back-top{position:fixed;right:24px;bottom:24px;width:40px;height:40px;border-radius:999px;border:1px solid var(--border-soft);background:var(--bg-container);color:var(--ink-2);box-shadow:var(--shadow-popup);display:grid;place-items:center;cursor:pointer;opacity:0;pointer-events:none;transform:translateY(8px);transition:opacity .2s var(--ease),transform .2s var(--ease),color .15s var(--ease)}
.back-top.visible{opacity:1;pointer-events:auto;transform:translateY(0)}
.back-top:hover{color:var(--primary)}
)HTML"_q;

	html += uR"HTML(
dialog#lightbox{border:0;padding:0;border-radius:var(--r-lg);background:var(--bg-container);color:var(--ink-1);width:min(1040px,94vw);max-height:92vh;box-shadow:var(--shadow-popup);overflow:hidden}
dialog#lightbox[open]{display:flex;flex-direction:column}
dialog#lightbox:modal{overscroll-behavior:contain}
dialog#lightbox::backdrop{background:rgba(0,0,0,.72);backdrop-filter:blur(4px);overflow:hidden;overscroll-behavior:contain}
.lb-head{display:flex;align-items:center;justify-content:space-between;gap:12px;padding:12px 16px;border-bottom:1px solid var(--border-soft)}
.lb-title-wrap{display:flex;align-items:center;gap:8px;min-width:0;flex-wrap:wrap}
.lb-title{margin:0;font-size:15px;font-weight:600;overflow:hidden;text-overflow:ellipsis;white-space:nowrap;max-width:48vw}
.lb-controls{display:flex;align-items:center;gap:6px;flex-shrink:0}
.lb-index{font-size:12px;color:var(--ink-3);font-variant-numeric:tabular-nums;margin-right:4px}
.icon-btn{width:32px;height:32px;border-radius:var(--r-md);border:1px solid var(--border);background:var(--bg-container);color:var(--ink-2);display:grid;place-items:center;cursor:pointer;transition:border-color .15s var(--ease),color .15s var(--ease)}
.icon-btn:hover:not(:disabled){border-color:var(--primary-hover);color:var(--primary)}
.icon-btn:disabled{opacity:.4;cursor:not-allowed}
.lb-stage{background:#141416;display:flex;align-items:center;justify-content:center;min-height:280px;max-height:62vh;overflow:hidden;position:relative}
.lb-stage img,.lb-stage video{max-width:100%;max-height:62vh;object-fit:contain;display:block}
.lb-stage audio{width:min(440px,86%)}
.lb-fallback{color:rgba(255,255,255,.85);text-align:center;padding:36px 24px}
.lb-foot{padding:14px 16px;border-top:1px solid var(--border-soft);display:flex;align-items:flex-start;justify-content:space-between;gap:16px;flex-wrap:wrap}
.lb-info{flex:1 1 360px;min-width:0}
.lb-meta{font-size:13px;color:var(--ink-2);display:flex;align-items:center;gap:8px;flex-wrap:wrap}
.lb-cap{margin:6px 0 0;font-size:13px;color:var(--ink-1);line-height:1.5;max-height:66px;overflow-y:auto}
.lb-path-row{margin-top:8px;display:flex;align-items:center;gap:8px;flex-wrap:wrap}
.lb-path{font-family:var(--font-mono);font-size:12px;background:var(--bg-layout);padding:3px 8px;border-radius:var(--r-sm);color:var(--ink-2);word-break:break-all}
.lb-actions{display:flex;align-items:center;gap:8px;flex-shrink:0}
.btn-default-link{height:32px;padding:0 14px;border-radius:var(--r-md);border:1px solid var(--border);background:var(--bg-container);color:var(--ink-1);text-decoration:none;display:inline-flex;align-items:center;gap:6px;font-size:13px;transition:border-color .15s var(--ease),color .15s var(--ease)}
.btn-default-link:hover{border-color:var(--primary-hover);color:var(--primary)}
@media (max-width:960px){
  .sider{display:none}
  body.drawer-open .sider{display:flex;position:fixed;left:0;top:0;bottom:0;width:min(320px,86vw);max-height:none;z-index:40;border-radius:0;box-shadow:var(--shadow-popup)}
  body.drawer-open .sider-backdrop{display:block;position:fixed;inset:0;background:rgba(0,0,0,.45);z-index:39}
  body.drawer-open .sider-close{display:inline-block}
}
@media (max-width:640px){
  .topbar-inner,.toolbar,.shell{padding-left:14px;padding-right:14px}
  .group{padding:14px}
  .files{grid-template-columns:repeat(auto-fill,minmax(152px,1fr));gap:10px}
  .thumb-wrap{height:112px}
  .toolbar-right{width:100%;justify-content:space-between;margin-left:0}
  .select-ctrl{flex:1 1 120px;max-width:none}
}
</style></head><body>
)HTML"_q;
}

void AppendFooterAndScript(QString &html) {
	html += uR"HTML(
<div id="empty-filter" class="empty-state" hidden>
  <svg width="40" height="40" viewBox="0 0 24 24" fill="none" stroke="rgba(0,0,0,0.25)" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><circle cx="11" cy="11" r="8"/><path d="m21 21-4.3-4.3"/></svg>
  <p class="empty-title">No matching records</p>
  <p class="empty-desc">Try adjusting the search text, chat scope, or status filters.</p>
  <button id="empty-reset" class="btn-default" type="button">Reset filters</button>
</div>
</main></div>
<button id="back-top" class="back-top" type="button" aria-label="Back to top">
  <svg width="18" height="18" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="m18 15-6-6-6 6"/></svg>
</button>
<dialog id="lightbox" closedby="any" aria-labelledby="lb-title">
  <div class="lb-head">
    <div class="lb-title-wrap">
      <h1 id="lb-title" class="lb-title">Preview</h1>
      <span id="lb-ver" class="tag" hidden></span>
      <span id="lb-status" class="tag" hidden></span>
    </div>
    <div class="lb-controls">
      <span id="lb-index" class="lb-index">1 / 1</span>
      <button id="lb-prev" class="icon-btn" type="button" aria-label="Previous item">
        <svg width="16" height="16" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="m15 18-6-6 6-6"/></svg>
      </button>
      <button id="lb-next" class="icon-btn" type="button" aria-label="Next item">
        <svg width="16" height="16" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="m9 18 6-6-6-6"/></svg>
      </button>
      <button id="lb-close" class="icon-btn" type="button" aria-label="Close preview">
        <svg width="16" height="16" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M18 6 6 18M6 6l12 12"/></svg>
      </button>
    </div>
  </div>
  <div id="lb-stage" class="lb-stage"></div>
  <div class="lb-foot">
    <div class="lb-info">
      <div id="lb-meta" class="lb-meta"></div>
      <p id="lb-cap" class="lb-cap" hidden></p>
      <div class="lb-path-row">
        <code id="lb-path" class="lb-path"></code>
        <button id="lb-copy" class="btn-link" type="button">Copy path</button>
      </div>
    </div>
    <div class="lb-actions">
      <a id="lb-raw" class="btn-default-link" href="#" target="_blank" rel="noopener noreferrer">Open file &#8599;</a>
      <a id="lb-chat" class="btn-primary" href="#" target="_blank" rel="noopener noreferrer" hidden>Open in chat &#8599;</a>
    </div>
  </div>
</dialog>
)HTML"_q;

	html += uR"HTML(
<script>
(()=>{
  const feed=document.getElementById('feed');
  const groups=Array.from(feed.querySelectorAll('.group'));
  const dayHeaders=Array.from(feed.querySelectorAll('.day-header'));
  const emptyBox=document.getElementById('empty-filter');
  const qInput=document.getElementById('q');
  const qClear=document.getElementById('q-clear');
  const typeSel=document.getElementById('type-filter');
  const sortSel=document.getElementById('sort-mode');
  const statusBtns=Array.from(document.querySelectorAll('[data-filter-status]'));
  const visibleCount=document.getElementById('visible-count');
  const resetBtn=document.getElementById('reset-filters');
  const emptyResetBtn=document.getElementById('empty-reset');
  const backTop=document.getElementById('back-top');
  const tree=document.getElementById('tree');
  const treeFilter=document.getElementById('tree-filter');
  const siderToggle=document.getElementById('sider-toggle');
  const siderClose=document.getElementById('sider-close');
  const siderBackdrop=document.getElementById('sider-backdrop');
  const scopeChip=document.getElementById('scope-chip');
  const scopeLabel=document.getElementById('scope-label');
  const scopeClear=document.getElementById('scope-clear');
  const senderChip=document.getElementById('sender-chip');
  const senderLabel=document.getElementById('sender-label');
  const senderClear=document.getElementById('sender-clear');
  const tabChats=document.getElementById('tab-chats');
  const tabSenders=document.getElementById('tab-senders');
  const chatPane=document.getElementById('chat-pane');
  const senderPane=document.getElementById('sender-pane');
  const topbar=document.querySelector('.topbar');
  const toolbarWrap=document.querySelector('.toolbar-wrap');

  let activeStatus='all';
  let activePeer='all';
  let activeCtx='all';
  let activeSender='all';
  let activeSenderName='';
  let activeSenderLabel='';
  let activeTab='chats';
  let chatFilterText='';
  let senderFilterText='';

  for(const img of feed.querySelectorAll('img.thumb')){
    img.addEventListener('error',()=>{
      const wrap=img.parentElement;
      if(!wrap)return;
      img.remove();
      const ph=document.createElement('div');
      ph.className='thumb-placeholder';
      const lbl=document.createElement('span');
      lbl.textContent='missing';
      ph.appendChild(lbl);
      wrap.prepend(ph);
    },{once:true});
  }

  const senderAllCounts=new Map();
  const senderAllDeleted=new Map();
  const senderPeerCounts=new Map();
  const senderPeerDeleted=new Map();
  const senderCtxCounts=new Map();
  const senderCtxDeleted=new Map();
  for(const g of groups){
    const sid=g.dataset.sender;
    if(!sid||sid==='0')continue;
    const peer=g.dataset.peer;
    const skey=peer+'|'+g.dataset.ctx;
    const deleted=g.dataset.deleted==='1';
    senderAllCounts.set(sid,(senderAllCounts.get(sid)||0)+1);
    let pm=senderPeerCounts.get(peer);
    if(!pm)senderPeerCounts.set(peer,pm=new Map());
    pm.set(sid,(pm.get(sid)||0)+1);
    let cm=senderCtxCounts.get(skey);
    if(!cm)senderCtxCounts.set(skey,cm=new Map());
    cm.set(sid,(cm.get(sid)||0)+1);
    if(deleted){
      senderAllDeleted.set(sid,(senderAllDeleted.get(sid)||0)+1);
      let pd=senderPeerDeleted.get(peer);
      if(!pd)senderPeerDeleted.set(peer,pd=new Map());
      pd.set(sid,(pd.get(sid)||0)+1);
      let cd=senderCtxDeleted.get(skey);
      if(!cd)senderCtxDeleted.set(skey,cd=new Map());
      cd.set(sid,(cd.get(sid)||0)+1);
    }
  }
  let senderScopeSig='';
  function applySenderVisibility(force){
    const sig=activePeer+'|'+activeCtx;
    if(!force&&sig===senderScopeSig)return;
    senderScopeSig=sig;
    const peerCounts=(activePeer==='all')
      ?senderAllCounts
      :(activeCtx==='all'
        ?(senderPeerCounts.get(activePeer)||new Map())
        :(senderCtxCounts.get(activePeer+'|'+activeCtx)||new Map()));
    const peerDeleted=(activePeer==='all')
      ?senderAllDeleted
      :(activeCtx==='all'
        ?(senderPeerDeleted.get(activePeer)||new Map())
        :(senderCtxDeleted.get(activePeer+'|'+activeCtx)||new Map()));
    const q=treeFilter.value.trim().toLowerCase();
    let inScope=0;
    for(const row of senderPane.querySelectorAll('.tree-sender-item')){
      if(row.dataset.senderId==='all')continue;
      const sid=row.dataset.senderId;
      const count=peerCounts.get(sid)||0;
      const selected=row.classList.contains('selected');
      const visible=count>0||selected;
      const hay=((row.querySelector('.tree-label')?.textContent||'')+' '+sid).toLowerCase();
      row.hidden=!visible||(!!q&&!hay.includes(q));
      const cnt=row.querySelector('.tree-cnt');
      if(cnt)cnt.textContent=String(count);
      const del=row.querySelector('.tree-del');
      if(del){
        const dc=peerDeleted.get(sid)||0;
        del.textContent=String(dc);
        del.hidden=dc===0;
      }
      if(count>0)++inScope;
    }
    const allRow=senderPane.querySelector('.tree-sender-item[data-sender-id="all"]');
    if(allRow){
      const cnt=allRow.querySelector('.tree-cnt');
      if(cnt)cnt.textContent=String(inScope);
    }
    const tabCnt=tabSenders.querySelector('.tab-cnt');
    if(tabCnt)tabCnt.textContent=String(inScope);
    tabSenders.title=(activePeer==='all')
      ?(inScope+' senders')
      :(inScope+' senders in this scope');
  }

)HTML"_q;

	html += uR"HTML(
  function updateScopeChip(){
    const sel=tree.querySelector('.tree-item.selected:not(.tree-sender-item)');
    if(activePeer==='all'){
      scopeChip.hidden=true;
    }else{
      const chatText=sel?.dataset.chatName||sel?.querySelector('.tree-label')?.textContent||'';
      const subText=activeCtx!=='all'?(sel?.querySelector('.tree-label')?.textContent||''):'';
      scopeLabel.textContent=subText?(chatText+' › '+subText):chatText;
      scopeChip.hidden=false;
    }
    if(activeSender==='all'){
      senderChip.hidden=true;
    }else{
      senderLabel.textContent='by '+(activeSenderLabel||activeSenderName);
      senderChip.hidden=false;
    }
    tabChats.classList.toggle('has-filter',activePeer!=='all'||activeCtx!=='all');
    tabSenders.classList.toggle('has-filter',activeSender!=='all');
    scopeLabel.title=scopeLabel.textContent;
    senderLabel.title=senderLabel.textContent;
  }

  function applySortAndFilters(){
    const query=qInput.value.trim().toLowerCase();
    const type=typeSel.value;
    const sort=sortSel.value;
    qClear.hidden=query.length===0;

    const ordered=groups.slice();
    if(sort==='oldest'){
      ordered.sort((a,b)=>(Number(a.dataset.ts)-Number(b.dataset.ts))||(Number(a.dataset.msg)-Number(b.dataset.msg)));
    }else if(sort==='invisible'){
      ordered.sort((a,b)=>{
        const pa=a.dataset.deleted==='1'?2:(a.dataset.replaced==='1'?1:0);
        const pb=b.dataset.deleted==='1'?2:(b.dataset.replaced==='1'?1:0);
        if(pa!==pb)return pb-pa;
        const da=Number(a.dataset.delTs||0);
        const db=Number(b.dataset.delTs||0);
        if(da!==db)return db-da;
        return (Number(b.dataset.ts)-Number(a.dataset.ts))||(Number(b.dataset.msg)-Number(a.dataset.msg));
      });
    }else{
      ordered.sort((a,b)=>(Number(b.dataset.ts)-Number(a.dataset.ts))||(Number(b.dataset.msg)-Number(a.dataset.msg)));
    }

    const byDay=sort!=='invisible';
    if(byDay){
      const headerMap=new Map();
      for(const h of dayHeaders){
        if(!headerMap.has(h.dataset.day))headerMap.set(h.dataset.day,h);
        else h.hidden=true;
      }
      const usedDays=new Set();
      for(const g of ordered){
        const d=g.dataset.day;
        if(!usedDays.has(d)&&headerMap.has(d)){
          usedDays.add(d);
          feed.insertBefore(headerMap.get(d),emptyBox);
        }
        feed.insertBefore(g,emptyBox);
      }
    }else{
      for(const h of dayHeaders)h.hidden=true;
      for(const g of ordered)feed.insertBefore(g,emptyBox);
    }

    let shown=0;
    const dayVisible=new Map();
    for(const g of ordered){
      let ok=true;
      if(activeStatus!=='all'&&g.dataset[activeStatus]!=='1')ok=false;
      if(ok&&activePeer!=='all'&&g.dataset.peer!==activePeer)ok=false;
      if(ok&&activeCtx!=='all'&&g.dataset.ctx!==activeCtx)ok=false;
      if(ok&&activeSender!=='all'&&g.dataset.sender!==activeSender)ok=false;
      if(ok&&type!=='all'){
        const types=(g.dataset.types||'').split(' ');
        if(!types.includes(type))ok=false;
      }
      if(ok&&query){
        const hay=(g.dataset.search||'').toLowerCase();
        if(!hay.includes(query))ok=false;
      }
      g.hidden=!ok;
      if(ok){
        shown++;
        dayVisible.set(g.dataset.day,(dayVisible.get(g.dataset.day)||0)+1);
      }
    }
    if(byDay){
      const seenDays=new Set();
      for(const h of dayHeaders){
        const show=(dayVisible.get(h.dataset.day)>0)&&!seenDays.has(h.dataset.day);
        h.hidden=!show;
        if(show)seenDays.add(h.dataset.day);
      }
    }
    const total=groups.length;
    visibleCount.textContent=shown+' / '+total+' messages';
    const filtered=activeStatus!=='all'||activePeer!=='all'||activeCtx!=='all'||activeSender!=='all'||type!=='all'||query!==''||sort!=='newest';
    resetBtn.hidden=!filtered;
    emptyBox.hidden=total===0||shown>0;
    updateScopeChip();
    applySenderVisibility();
  }
)HTML"_q;

	html += uR"HTML(
  function selectTreeItem(item){
    for(const el of tree.querySelectorAll('.tree-item.selected:not(.tree-sender-item)'))el.classList.remove('selected');
    item.classList.add('selected');
    activePeer=item.dataset.peer||'all';
    activeCtx=item.dataset.ctx||'all';
    setDrawer(false);
    applySortAndFilters();
  }

  function selectSenderItem(item){
    if(activeTab!=='senders')setTab('senders');
    for(const el of tree.querySelectorAll('.tree-sender-item.selected'))el.classList.remove('selected');
    item.classList.add('selected');
    activeSender=item.dataset.senderId||'all';
    activeSenderName=item.dataset.senderName||'';
    activeSenderLabel=(activeSender==='all')
      ?''
      :(item.dataset.senderDup==='1'
        ?(activeSenderName+' #'+activeSender)
        :activeSenderName);
    setDrawer(false);
    applySortAndFilters();
  }

  tree.addEventListener('click',e=>{
    const exp=e.target.closest('.tree-exp');
    if(exp){
      e.stopPropagation();
      const grp=exp.closest('.tree-group');
      const list=grp?.querySelector('.tree-children');
      if(list){
        const open=exp.getAttribute('aria-expanded')==='true';
        exp.setAttribute('aria-expanded',open?'false':'true');
        list.hidden=open;
      }
      return;
    }
    const senderItem=e.target.closest('.tree-sender-item');
    if(senderItem){
      selectSenderItem(senderItem);
      return;
    }
    const item=e.target.closest('.tree-item');
    if(!item)return;
    selectTreeItem(item);
  });

  tree.addEventListener('keydown',e=>{
    if(e.key==='Enter'||e.key===' '){
      const senderItem=e.target.closest('.tree-sender-item');
      if(senderItem&&!e.target.closest('.tree-exp')){
        e.preventDefault();
        selectSenderItem(senderItem);
        return;
      }
      const item=e.target.closest('.tree-item');
      if(item&&!e.target.closest('.tree-exp')){
        e.preventDefault();
        selectTreeItem(item);
      }
    }
  });

  function applyTreeFilter(){
    const q=treeFilter.value.trim().toLowerCase();
    if(activeTab==='senders'){
      applySenderVisibility(true);
      return;
    }
    for(const grp of tree.querySelectorAll('.tree-group')){
      const chatItem=grp.querySelector(':scope > .tree-item');
      const chatText=(chatItem?.querySelector('.tree-label')?.textContent||'').toLowerCase();
      const children=Array.from(grp.querySelectorAll('.tree-sub-item'));
      const list=grp.querySelector('.tree-children');
      const exp=grp.querySelector('.tree-exp');
      if(!q){
        grp.hidden=false;
        for(const c of children)c.hidden=false;
        if(list&&exp)list.hidden=exp.getAttribute('aria-expanded')!=='true';
        continue;
      }
      const chatMatches=chatText.includes(q);
      let anyChild=false;
      for(const c of children){
        const subText=(c.querySelector('.tree-label')?.textContent||'').toLowerCase();
        const match=chatMatches||subText.includes(q);
        c.hidden=!match;
        if(match)anyChild=true;
      }
      grp.hidden=!(chatMatches||anyChild);
      if(list&&anyChild){
        list.hidden=false;
        if(exp)exp.setAttribute('aria-expanded','true');
      }
    }
  }

  function setTab(tab){
    if(activeTab==='chats')chatFilterText=treeFilter.value;
    else senderFilterText=treeFilter.value;
    activeTab=tab;
    tabChats.setAttribute('aria-pressed',tab==='chats'?'true':'false');
    tabSenders.setAttribute('aria-pressed',tab==='senders'?'true':'false');
    chatPane.hidden=tab!=='chats';
    senderPane.hidden=tab!=='senders';
    treeFilter.value=(tab==='chats')?chatFilterText:senderFilterText;
    treeFilter.placeholder=tab==='chats'
      ?'Filter chats, topics, posts...'
      :'Filter senders by name or #id...';
    applyTreeFilter();
  }

  function setDrawer(open){
    const wasOpen=document.body.classList.contains('drawer-open');
    if(open){
      document.body.classList.add('drawer-open');
      feed.inert=true;
      topbar.inert=true;
      toolbarWrap.inert=true;
      (activeTab==='senders'?tabSenders:tabChats).focus();
    }else{
      document.body.classList.remove('drawer-open');
      feed.inert=false;
      topbar.inert=false;
      toolbarWrap.inert=false;
      if(wasOpen&&window.innerWidth<=960)siderToggle.focus();
    }
  }

  tabChats.addEventListener('click',()=>setTab('chats'));
  tabSenders.addEventListener('click',()=>setTab('senders'));
  treeFilter.addEventListener('input',()=>{
    if(activeTab==='chats')chatFilterText=treeFilter.value;
    else senderFilterText=treeFilter.value;
    applyTreeFilter();
  });

  siderToggle.addEventListener('click',()=>{
    if(window.innerWidth<=960){
      setDrawer(!document.body.classList.contains('drawer-open'));
    }else{
      document.body.classList.toggle('sider-collapsed');
    }
  });
  siderClose.addEventListener('click',()=>setDrawer(false));
  siderBackdrop.addEventListener('click',()=>setDrawer(false));
  function focusBrowserTab(tab){
    if(window.innerWidth<=960){
      siderToggle.focus();
    }else if(document.body.classList.contains('sider-collapsed')){
      qInput.focus();
    }else{
      (tab==='senders'?tabSenders:tabChats).focus();
    }
  }

  scopeClear.addEventListener('click',()=>{
    const rootItem=tree.querySelector('.tree-item[data-peer="all"]');
    if(rootItem)selectTreeItem(rootItem);
    focusBrowserTab('chats');
  });
  senderClear.addEventListener('click',()=>{
    const allItem=tree.querySelector('.tree-sender-item[data-sender-id="all"]');
    if(allItem){
      selectSenderItem(allItem);
    }else{
      activeSender='all';activeSenderName='';activeSenderLabel='';
      applySortAndFilters();
    }
    focusBrowserTab('senders');
  });

  for(const btn of statusBtns){
    btn.addEventListener('click',()=>{
      activeStatus=btn.dataset.filterStatus;
      for(const b of statusBtns)b.setAttribute('aria-pressed',b===btn?'true':'false');
      applySortAndFilters();
    });
  }
  qInput.addEventListener('input',applySortAndFilters);
  qClear.addEventListener('click',()=>{qInput.value='';qInput.focus();applySortAndFilters();});
  typeSel.addEventListener('change',applySortAndFilters);
  sortSel.addEventListener('change',applySortAndFilters);

  feed.addEventListener('click',e=>{
    const btn=e.target.closest('.sender[data-sender-id]');
    if(!btn)return;
    e.preventDefault();
    const item=tree.querySelector('.tree-sender-item[data-sender-id="'+btn.dataset.senderId+'"]');
    if(item)selectSenderItem(item);
  });

  function resetAll(){
    chatFilterText='';senderFilterText='';treeFilter.value='';
    setTab('chats');
    activeStatus='all';
    for(const b of statusBtns)b.setAttribute('aria-pressed',b.dataset.filterStatus==='all'?'true':'false');
    qInput.value='';typeSel.value='all';sortSel.value='newest';
    const rootItem=tree.querySelector('.tree-item[data-peer="all"]');
    if(rootItem){
      for(const el of tree.querySelectorAll('.tree-item.selected:not(.tree-sender-item)'))el.classList.remove('selected');
      rootItem.classList.add('selected');
    }
    for(const el of tree.querySelectorAll('.tree-sender-item.selected'))el.classList.remove('selected');
    const allSender=tree.querySelector('.tree-sender-item[data-sender-id="all"]');
    if(allSender)allSender.classList.add('selected');
    activePeer='all';activeCtx='all';activeSender='all';activeSenderName='';activeSenderLabel='';
    applySortAndFilters();
    qInput.focus();
  }
  resetBtn.addEventListener('click',resetAll);
  emptyResetBtn.addEventListener('click',resetAll);

  window.addEventListener('resize',()=>{
    if(window.innerWidth>960&&document.body.classList.contains('drawer-open')){
      setDrawer(false);
    }
  });
  window.addEventListener('scroll',()=>{
    backTop.classList.toggle('visible',window.scrollY>360);
  },{passive:true});
  backTop.addEventListener('click',()=>{window.scrollTo({top:0,behavior:'smooth'});});
)HTML"_q;

	html += uR"HTML(
  const dialog=document.getElementById('lightbox');
  const lbTitle=document.getElementById('lb-title');
  const lbVer=document.getElementById('lb-ver');
  const lbStatus=document.getElementById('lb-status');
  const lbIndex=document.getElementById('lb-index');
  const lbPrev=document.getElementById('lb-prev');
  const lbNext=document.getElementById('lb-next');
  const lbClose=document.getElementById('lb-close');
  const lbStage=document.getElementById('lb-stage');
  const lbMeta=document.getElementById('lb-meta');
  const lbCap=document.getElementById('lb-cap');
  const lbPath=document.getElementById('lb-path');
  const lbCopy=document.getElementById('lb-copy');
  const lbRaw=document.getElementById('lb-raw');
  const lbChat=document.getElementById('lb-chat');
  let currentList=[];
  let currentIdx=-1;

  function visibleMediaCards(){
    return Array.from(feed.querySelectorAll('.file[data-lb="1"]')).filter(el=>{
      const grp=el.closest('.group');
      return grp&&!grp.hidden;
    });
  }

  function showStageFallback(msg){
    lbStage.innerHTML='';
    const box=document.createElement('div');
    box.className='lb-fallback';
    box.textContent=msg;
    lbStage.appendChild(box);
  }

  function renderLightbox(idx){
    if(idx<0||idx>=currentList.length)return;
    currentIdx=idx;
    const el=currentList[idx];
    const d=el.dataset;
    lbTitle.textContent=d.name||'Preview';
    lbIndex.textContent=(idx+1)+' / '+currentList.length;
    lbPrev.disabled=idx===0;
    lbNext.disabled=idx===currentList.length-1;
    if(d.ver){lbVer.textContent=d.ver;lbVer.hidden=false;}else{lbVer.hidden=true;}
    if(d.status){
      lbStatus.textContent=d.status;
      lbStatus.className='tag '+(d.statusCls||'');
      lbStatus.hidden=false;
    }else{lbStatus.hidden=true;}

    lbStage.innerHTML='';
    const href=el.getAttribute('href')||'';
    if(d.type==='photo'){
      const img=document.createElement('img');
      img.src=href;
      img.alt=d.name||'';
      img.addEventListener('error',()=>showStageFallback('File not found on disk'),{once:true});
      lbStage.appendChild(img);
    }else if(d.type==='video'||d.type==='gif'||d.type==='video_note'){
      const vid=document.createElement('video');
      vid.src=href;vid.controls=true;vid.autoplay=true;vid.playsInline=true;
      if(d.type==='gif'){vid.loop=true;vid.muted=true;}
      vid.addEventListener('error',()=>showStageFallback((d.type||'Media').toUpperCase()+' preview unavailable · use Open file'),{once:true});
      lbStage.appendChild(vid);
    }else if(d.type==='audio'||d.type==='voice'){
      const aud=document.createElement('audio');
      aud.src=href;aud.controls=true;
      aud.addEventListener('error',()=>showStageFallback('Audio preview unavailable · use Open file'),{once:true});
      lbStage.appendChild(aud);
    }else{
      showStageFallback((d.type||'document').toUpperCase()+(d.size?' · '+d.size:''));
    }

    const sender=d.sender?('by '+d.sender):'';
    lbMeta.textContent=[d.chat,sender,d.msg,d.time,d.type,d.size].filter(Boolean).join(' · ');
    if(d.cap){lbCap.textContent=d.cap;lbCap.hidden=false;}else{lbCap.hidden=true;}
    lbPath.textContent=d.rel||href;
    lbCopy.textContent='Copy path';
    lbRaw.href=href;
    if(d.link){lbChat.href=d.link;lbChat.hidden=false;}else{lbChat.hidden=true;}
  }

  feed.addEventListener('click',e=>{
    const file=e.target.closest('.file[data-lb="1"]');
    if(!file)return;
    if(e.metaKey||e.ctrlKey||e.shiftKey||e.altKey||e.button!==0)return;
    e.preventDefault();
    currentList=visibleMediaCards();
    const idx=currentList.indexOf(file);
    if(idx<0)return;
    renderLightbox(idx);
    dialog.showModal();
  });

  lbPrev.addEventListener('click',()=>renderLightbox(currentIdx-1));
  lbNext.addEventListener('click',()=>renderLightbox(currentIdx+1));
  lbClose.addEventListener('click',()=>dialog.close());
  dialog.addEventListener('close',()=>{lbStage.innerHTML='';dialog.returnValue='';});

  if(!('closedBy' in HTMLDialogElement.prototype)){
    const outside=e=>{
      const r=dialog.getBoundingClientRect();
      return e.clientX<r.left||e.clientX>r.right||e.clientY<r.top||e.clientY>r.bottom;
    };
    let pressedOutside=false;
    dialog.addEventListener('pointerdown',e=>{pressedOutside=outside(e);});
    dialog.addEventListener('pointerup',e=>{if(pressedOutside&&outside(e))dialog.close();});
  }

  lbCopy.addEventListener('click',async()=>{
    const text=lbPath.textContent||'';
    try{
      await navigator.clipboard.writeText(text);
    }catch{
      const ta=document.createElement('textarea');
      ta.value=text;ta.style.position='fixed';ta.style.opacity='0';
      document.body.appendChild(ta);ta.select();document.execCommand('copy');ta.remove();
    }
    lbCopy.textContent='Copied ✓';
    setTimeout(()=>{lbCopy.textContent='Copy path';},1400);
  });

  document.addEventListener('keydown',e=>{
    if(dialog.open){
      if(e.key==='ArrowLeft'){e.preventDefault();renderLightbox(currentIdx-1);}
      else if(e.key==='ArrowRight'){e.preventDefault();renderLightbox(currentIdx+1);}
      return;
    }
    if(e.key==='Escape'&&document.body.classList.contains('drawer-open')){
      setDrawer(false);
      return;
    }
    if(e.key==='/'&&document.activeElement!==qInput&&!['INPUT','TEXTAREA','SELECT'].includes(document.activeElement?.tagName)){
      e.preventDefault();qInput.focus();
    }
  });
})();
</script></body></html>)HTML"_q;
}

void AppendHeaderAndSidebar(
		QString &html,
		int recordCount,
		int groupCount,
		const ReportSummary &summary) {
	const auto now = base::unixtime::now();
	const auto recordLabel = (recordCount >= kReportTotalLimit)
		? u"Latest %1 records"_q.arg(recordCount)
		: u"%1 records"_q.arg(recordCount);

	html += uR"HTML(<header class="topbar"><div class="topbar-inner"><div class="brand"><div class="brand-icon" aria-hidden="true"><svg width="20" height="20" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M21 15v4a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2v-4"/><polyline points="7 10 12 15 17 10"/><line x1="12" y1="15" x2="12" y2="3"/></svg></div><div><h1>Monitor Report</h1><p class="brand-meta"><span>Updated )HTML"_q;
	html += EscapeHtml(ReportTime(now));
	html += u"</span> &middot; <span>"_q;
	html += EscapeHtml(recordLabel);
	html += u"</span> &middot; <span>"_q;
	html += QString::number(groupCount);
	html += u" messages</span> &middot; <span>"_q;
	html += EscapeHtml(FormatBytes(summary.totalBytes));
	html += u"</span></p></div></div>"_q;

	html += uR"HTML(<div class="seg" role="group" aria-label="Filter by status">)HTML"_q;
	html += u"<button type=\"button\" class=\"seg-btn\" data-filter-status=\"all\" aria-pressed=\"true\">All <span class=\"seg-cnt\">%1</span></button>"_q
		.arg(groupCount);
	html += u"<button type=\"button\" class=\"seg-btn\" data-filter-status=\"deleted\" aria-pressed=\"false\"><span class=\"seg-dot del\"></span>Deleted <span class=\"seg-cnt\">%1</span></button>"_q
		.arg(summary.deletedGroups);
	html += u"<button type=\"button\" class=\"seg-btn\" data-filter-status=\"replaced\" aria-pressed=\"false\"><span class=\"seg-dot rep\"></span>Replaced <span class=\"seg-cnt\">%1</span></button>"_q
		.arg(summary.replacedGroups);
	html += u"<button type=\"button\" class=\"seg-btn\" data-filter-status=\"duplicate\" aria-pressed=\"false\"><span class=\"seg-dot dup\"></span>Duplicate <span class=\"seg-cnt\">%1</span></button>"_q
		.arg(summary.duplicateGroups);
	html += u"<button type=\"button\" class=\"seg-btn\" data-filter-status=\"failed\" aria-pressed=\"false\"><span class=\"seg-dot fail\"></span>Failed <span class=\"seg-cnt\">%1</span></button>"_q
		.arg(summary.failedGroups);
	html += u"</div></div></header>"_q;

	html += uR"HTML(<div class="toolbar-wrap"><div class="toolbar"><button id="sider-toggle" class="sider-toggle" type="button" aria-label="Toggle conversations tree"><svg width="14" height="14" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><rect x="3" y="3" width="18" height="18" rx="2"/><line x1="9" y1="3" x2="9" y2="21"/></svg><span>Browse</span></button><div id="scope-chip" class="scope-chip" hidden><span id="scope-label"></span><button id="scope-clear" type="button" aria-label="Clear chat scope">&times;</button></div><div id="sender-chip" class="scope-chip" hidden><span id="sender-label"></span><button id="sender-clear" type="button" aria-label="Clear sender filter">&times;</button></div><div class="search-box"><svg class="search-icon" width="14" height="14" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><circle cx="11" cy="11" r="8"/><path d="m21 21-4.3-4.3"/></svg><input id="q" class="ctrl search-input" type="search" aria-label="Search messages, files, captions" placeholder="Search chat, topic, post, #id, file... ( / )"><button id="q-clear" class="search-clear" type="button" aria-label="Clear search" hidden><svg width="10" height="10" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.5" stroke-linecap="round"><path d="M18 6 6 18M6 6l12 12"/></svg></button></div>)HTML"_q;

	html += u"<select id=\"type-filter\" class=\"ctrl select-ctrl\" aria-label=\"Filter by media type\"><option value=\"all\">All types</option>"_q;
	for (const auto &type : summary.presentTypes) {
		const auto raw = QString::fromStdString(type);
		html += u"<option"_q;
		AppendAttr(html, u"value", raw);
		html += u'>';
		html += EscapeHtml(TypeLabel(type));
		html += u"</option>"_q;
	}
	html += u"</select>"_q;

	html += uR"HTML(<select id="sort-mode" class="ctrl select-ctrl" aria-label="Sort order"><option value="newest">Newest first</option><option value="invisible">Deleted &amp; Replaced first</option><option value="oldest">Oldest first</option></select><div class="toolbar-right"><span id="visible-count" class="result-count">)HTML"_q;
	html += QString::number(groupCount);
	html += u" / "_q;
	html += QString::number(groupCount);
	html += uR"HTML( messages</span><button id="reset-filters" class="btn-link" type="button" hidden>Reset</button></div></div></div>)HTML"_q;

	html += uR"HTML(<div class="shell"><div id="sider-backdrop" class="sider-backdrop"></div><aside class="sider" aria-label="Browser"><div class="sider-head"><div class="sider-title-row"><div class="sider-tabs" role="group" aria-label="Browser"><button id="tab-chats" class="sider-tab" type="button" aria-pressed="true">Chats <span class="tab-cnt">)HTML"_q;
	html += QString::number(groupCount);
	html += uR"HTML(</span></button><button id="tab-senders" class="sider-tab" type="button" aria-pressed="false">Senders <span class="tab-cnt">)HTML"_q;
	html += QString::number(summary.senders.size());
	html += uR"HTML(</span></button></div><button id="sider-close" class="sider-close" type="button" aria-label="Close sidebar">&times;</button></div><input id="tree-filter" class="tree-filter sider-filter" type="search" placeholder="Filter chats, topics, posts..." aria-label="Filter browser"></div><div id="tree" class="tree"><div id="chat-pane">)HTML"_q;

	html += u"<div class=\"tree-item selected\" role=\"treeitem\" tabindex=\"0\" data-peer=\"all\" data-ctx=\"all\"><span class=\"tree-spacer\"></span><span class=\"tree-label\">All chats</span><span class=\"tree-badges\"><span class=\"tree-cnt\">%1</span></span></div>"_q
		.arg(groupCount);

	// Auto-expand chats that have a manageable number of sub-items, or the first chat.
	auto chatIdx = 0;
	for (const auto &chat : summary.chatTree) {
		const auto hasChildren = !chat.children.empty();
		const auto expanded = hasChildren && (chat.children.size() <= 8 || chatIdx == 0);
		++chatIdx;

		html += u"<div class=\"tree-group\">"_q;
		html += u"<div class=\"tree-item\" role=\"treeitem\" tabindex=\"0\""_q;
		AppendAttrInt(html, u"data-peer", chat.peerId);
		AppendAttr(html, u"data-ctx", u"all"_q);
		AppendAttr(html, u"data-chat-name", chat.name);
		html += u'>';
		if (hasChildren) {
			html += u"<button type=\"button\" class=\"tree-exp\" aria-label=\"Toggle sub-items\" aria-expanded=\"%1\"><svg width=\"12\" height=\"12\" viewBox=\"0 0 24 24\" fill=\"none\" stroke=\"currentColor\" stroke-width=\"2.2\" stroke-linecap=\"round\" stroke-linejoin=\"round\"><path d=\"m9 18 6-6-6-6\"/></svg></button>"_q
				.arg(expanded ? u"true"_q : u"false"_q);
		} else {
			html += u"<span class=\"tree-spacer\"></span>"_q;
		}
		html += u"<span class=\"tree-label\""_q;
		AppendAttr(html, u"title", chat.name);
		html += u'>';
		html += EscapeHtml(chat.name);
		html += u"</span><span class=\"tree-badges\">"_q;
		if (chat.deletedCount > 0) {
			html += u"<span class=\"tree-del\">%1</span>"_q.arg(chat.deletedCount);
		}
		html += u"<span class=\"tree-cnt\">%1</span></span></div>"_q.arg(chat.count);

		if (hasChildren) {
			html += u"<div class=\"tree-children\" role=\"group\""_q;
			if (!expanded) {
				html += u" hidden"_q;
			}
			html += u'>';
			for (const auto &sub : chat.children) {
				html += u"<div class=\"tree-item tree-sub-item\" role=\"treeitem\" tabindex=\"0\""_q;
				AppendAttrInt(html, u"data-peer", chat.peerId);
				AppendAttr(html, u"data-ctx", sub.key);
				AppendAttr(html, u"data-chat-name", chat.name);
				html += u'>';
				if (sub.kind == u"post"_q) {
					html += u"<span class=\"tree-kind post\">P</span>"_q;
				} else if (sub.kind == u"topic"_q) {
					html += u"<span class=\"tree-kind\">#</span>"_q;
				}
				html += u"<span class=\"tree-label\""_q;
				AppendAttr(html, u"title", sub.label);
				html += u'>';
				html += EscapeHtml(sub.label);
				html += u"</span><span class=\"tree-badges\">"_q;
				if (sub.deletedCount > 0) {
					html += u"<span class=\"tree-del\">%1</span>"_q.arg(sub.deletedCount);
				}
				html += u"<span class=\"tree-cnt\">%1</span></span></div>"_q.arg(sub.count);
			}
			html += u"</div>"_q;
		}
		html += u"</div>"_q;
	}

	html += u"</div>"_q;

	auto senderTotal = int(summary.senders.size());
	auto senderNameCounts = std::map<QString, int>();
	for (const auto &sender : summary.senders) {
		++senderNameCounts[sender.name.toCaseFolded()];
	}
	html += uR"HTML(<div id="sender-pane" hidden>)HTML"_q;
	html += u"<div class=\"tree-item tree-sender-item selected\" role=\"treeitem\" tabindex=\"0\" data-sender-id=\"all\"><span class=\"tree-spacer\"></span><span class=\"tree-label\">All senders</span><span class=\"tree-badges\"><span class=\"tree-cnt\">%1</span></span></div>"_q
		.arg(senderTotal);
	for (const auto &sender : summary.senders) {
		const auto duplicatedName =
			(senderNameCounts[sender.name.toCaseFolded()] > 1);
		html += u"<div class=\"tree-item tree-sender-item\" role=\"treeitem\" tabindex=\"0\""_q;
		AppendAttrInt(html, u"data-sender-id", sender.id);
		AppendAttr(html, u"data-sender-name", sender.name);
		if (duplicatedName) {
			html += u" data-sender-dup=\"1\""_q;
		}
		html += u'>';
		html += uR"HTML(<span class="sender-avatar" aria-hidden="true"><svg width="12" height="12" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M20 21v-2a4 4 0 0 0-4-4H8a4 4 0 0 0-4 4v2"/><circle cx="12" cy="7" r="4"/></svg></span>)HTML"_q;
		html += u"<span class=\"tree-label\""_q;
		AppendAttr(
			html,
			u"title",
			u"%1 (#%2)"_q.arg(sender.name, QString::number(sender.id)));
		html += u'>';
		html += EscapeHtml(sender.name);
		html += u"</span>"_q;
		if (duplicatedName) {
			html += u"<span class=\"tree-id\">#%1</span>"_q.arg(sender.id);
		}
		html += u"<span class=\"tree-badges\">"_q;
		if (sender.deletedCount > 0) {
			html += u"<span class=\"tree-del\">%1</span>"_q
				.arg(sender.deletedCount);
		}
		html += u"<span class=\"tree-cnt\">%1</span></span></div>"_q
			.arg(sender.count);
	}
	html += u"</div>"_q;

	html += u"</div></aside><main id=\"feed\">"_q;
}

void AppendFileCard(
		QString &html,
		const Grouped &group,
		const MonitorFile &row,
		const QString &root,
		const QString &timeStr) {
	const auto isDuplicate = (row.status == int(MonitorFileStatus::skipped))
		&& !row.filePath.empty();
	const auto path = QString::fromStdString(row.filePath);
	const auto rel = IsUnderSaveRoot(path)
		? path.mid(root.size())
		: path;
	const auto url = ReportUrl(path, root);
	const auto name = path.isEmpty()
		? QString()
		: QFileInfo(path).fileName();
	const auto typeQ = QString::fromStdString(row.type);
	const auto sizeStr = FormatBytes(row.fileSize);
	const auto verStr = (row.version > 0 && !isDuplicate)
		? u"v%1"_q.arg(row.version)
		: QString();
	const auto isSuperseded = group.hasReplaced
		&& !isDuplicate
		&& (row.version < group.maxRealVersion);

	auto lbStatus = QString();
	auto lbStatusCls = QString();
	if (row.deletedDate > 0) {
		lbStatus = u"Del %1"_q.arg(ReportTime(row.deletedDate));
		lbStatusCls = u"del"_q;
	} else if (row.status == int(MonitorFileStatus::failed)) {
		const auto err = QString::fromStdString(row.errorInfo);
		lbStatus = err.isEmpty() ? u"Failed"_q : u"Failed · %1"_q.arg(err);
		lbStatusCls = u"fail"_q;
	} else if (isSuperseded) {
		lbStatus = u"Replaced by v%1"_q.arg(row.version + 1);
		lbStatusCls = u"rep"_q;
	} else if (isDuplicate) {
		const auto err = QString::fromStdString(row.errorInfo);
		lbStatus = err.isEmpty() ? u"Duplicate"_q : err;
		lbStatusCls = u"dup"_q;
	} else if (row.status == int(MonitorFileStatus::pending)) {
		lbStatus = u"Downloading"_q;
		lbStatusCls = u"pend"_q;
	}

	const auto canLightbox = !url.isEmpty()
		&& (row.status == int(MonitorFileStatus::done) || isDuplicate);

	html += u"<a class=\"file\" target=\"_blank\" rel=\"noopener noreferrer\""_q;
	AppendAttr(html, u"href", url);
	AppendAttrInt(html, u"data-lb", canLightbox ? 1 : 0);
	AppendAttr(html, u"data-type", typeQ);
	AppendAttr(html, u"data-name", name);
	AppendAttr(html, u"data-rel", rel);
	AppendAttr(html, u"data-chat", group.chatName);
	AppendAttr(html, u"data-sender", group.senderName);
	AppendAttr(html, u"data-msg", u"#%1"_q.arg(group.messageId));
	AppendAttr(html, u"data-time", timeStr);
	AppendAttr(html, u"data-size", sizeStr);
	AppendAttr(html, u"data-ver", verStr);
	AppendAttr(html, u"data-status", lbStatus);
	AppendAttr(html, u"data-status-cls", lbStatusCls);
	AppendAttr(html, u"data-cap", group.caption);
	AppendAttr(html, u"data-link", group.link);
	html += u'>';

	html += u"<div class=\"thumb-wrap\">"_q;
	if (row.type == "photo" && canLightbox) {
		html += u"<img class=\"thumb\" loading=\"lazy\" decoding=\"async\" alt=\"\""_q;
		AppendAttr(html, u"src", url);
		html += u'>';
	} else {
		html += u"<div class=\"thumb-placeholder\">"_q;
		html += MediaTypeIconSvg(row.type);
		html += u"<span>"_q;
		html += EscapeHtml(typeQ);
		html += u"</span></div>"_q;
	}
	if (!verStr.isEmpty()) {
		html += u"<span class=\"ver-pill\">"_q;
		html += EscapeHtml(verStr);
		html += u"</span>"_q;
	}
	html += u"</div>"_q;

	html += u"<div class=\"fmeta\"><div class=\"fname\""_q;
	AppendAttr(html, u"title", name);
	html += u'>';
	html += EscapeHtml(name);
	html += u"</div>"_q;

	const auto hasTags = isDuplicate
		|| (row.deletedDate > 0)
		|| isSuperseded
		|| (row.status == int(MonitorFileStatus::failed))
		|| (row.status == int(MonitorFileStatus::pending));
	if (hasTags) {
		html += u"<div class=\"ftags\">"_q;
		if (row.deletedDate > 0) {
			html += u"<span class=\"tag del\">Del "_q;
			html += EscapeHtml(ReportTime(row.deletedDate));
			html += u"</span>"_q;
		}
		if (isSuperseded) {
			html += u"<span class=\"tag rep\">Replaced &rarr; v%1</span>"_q
				.arg(row.version + 1);
		}
		if (isDuplicate) {
			html += u"<span class=\"tag dup\">Duplicate</span>"_q;
		}
		if (row.status == int(MonitorFileStatus::failed)) {
			html += u"<span class=\"tag fail\">Failed</span>"_q;
		}
		if (row.status == int(MonitorFileStatus::pending)) {
			html += u"<span class=\"tag pend\">Downloading</span>"_q;
		}
		html += u"</div>"_q;
	}

	auto leftNote = typeQ;
	if (isDuplicate && !row.errorInfo.empty()) {
		auto note = QString::fromStdString(row.errorInfo);
		if (note.startsWith(u"duplicate "_q)) {
			note = note.mid(10);
		}
		leftNote = note;
	} else if (row.status == int(MonitorFileStatus::failed)
		&& !row.errorInfo.empty()) {
		leftNote = QString::fromStdString(row.errorInfo);
	}
	html += u"<div class=\"fsub\"><span class=\"fnote\""_q;
	AppendAttr(html, u"title", leftNote);
	html += u'>';
	html += EscapeHtml(leftNote);
	html += u"</span><span>"_q;
	html += EscapeHtml(sizeStr);
	html += u"</span></div></div></a>"_q;
}

void AppendGroupHtml(
		QString &html,
		const Grouped &group,
		const QString &root,
		QString &currentDay) {
	const auto day = (group.ts > 0)
		? ReportDay(group.ts)
		: u"Unknown date"_q;
	const auto timeStr = (group.ts > 0)
		? ReportTime(group.ts)
		: QString();
	if (day != currentDay) {
		currentDay = day;
		html += u"<div class=\"day-header\""_q;
		AppendAttr(html, u"data-day", day);
		html += u'>';
		html += EscapeHtml(day);
		html += u"</div>"_q;
	}

	auto typesList = QStringList();
	auto searchParts = QStringList{
		group.chatName,
		group.contextLabel,
		group.senderName,
		u"#%1"_q.arg(group.messageId),
		group.caption,
	};
	for (const auto *row : group.rows) {
		const auto typeQ = QString::fromStdString(row->type);
		if (!typeQ.isEmpty() && !typesList.contains(typeQ)) {
			typesList.push_back(typeQ);
		}
		if (!row->filePath.empty()) {
			searchParts.push_back(
				QFileInfo(QString::fromStdString(row->filePath)).fileName());
		}
		if (!row->errorInfo.empty()) {
			searchParts.push_back(QString::fromStdString(row->errorInfo));
		}
		searchParts.push_back(typeQ);
	}
	const auto searchText = searchParts.join(QChar(' ')).simplified();

	html += u"<section class=\"group\""_q;
	AppendAttrInt(html, u"data-peer", group.peerId);
	AppendAttr(html, u"data-ctx", group.contextKey);
	AppendAttrInt(html, u"data-sender", group.senderId);
	AppendAttrInt(html, u"data-msg", group.messageId);
	AppendAttr(html, u"data-day", day);
	AppendAttrInt(html, u"data-ts", group.ts);
	AppendAttrInt(html, u"data-deleted", group.hasDeleted ? 1 : 0);
	AppendAttrInt(html, u"data-del-ts", group.deletedTs);
	AppendAttrInt(html, u"data-replaced", group.hasReplaced ? 1 : 0);
	AppendAttrInt(html, u"data-duplicate", group.hasDuplicate ? 1 : 0);
	AppendAttrInt(html, u"data-failed", group.hasFailed ? 1 : 0);
	AppendAttr(html, u"data-types", typesList.join(QChar(' ')));
	AppendAttr(html, u"data-search", searchText);
	html += u'>';

	html += u"<div class=\"ghead\"><div class=\"ghead-left\">"_q;
	html += u"<span class=\"chat\">"_q;
	html += EscapeHtml(group.chatName);
	html += u"</span>"_q;
	if (!group.contextLabel.isEmpty()) {
		html += u"<span"_q;
		AppendAttr(
			html,
			u"class",
			(group.contextKind == u"post"_q)
				? u"topic-pill post"_q
				: u"topic-pill"_q);
		AppendAttr(html, u"title", group.contextLabel);
		html += u'>';
		html += EscapeHtml(group.contextLabel);
		html += u"</span>"_q;
	}
	html += u"<span class=\"msgid\">#%1</span>"_q.arg(group.messageId);
	if (group.senderId > 0 && !group.senderName.isEmpty()) {
		html += u"<button type=\"button\" class=\"sender\""_q;
		AppendAttrInt(html, u"data-sender-id", group.senderId);
		AppendAttr(html, u"title", u"Filter by this sender"_q);
		html += u'>';
		html += u"by "_q;
		html += EscapeHtml(group.senderName);
		html += u"</button>"_q;
	}
	if (!timeStr.isEmpty()) {
		html += u"<span class=\"mtime\">"_q;
		html += EscapeHtml(timeStr);
		html += u"</span>"_q;
	}
	if (group.hasDeleted) {
		html += u"<span class=\"tag del\">Del "_q;
		html += EscapeHtml(ReportTime(group.deletedTs));
		html += u"</span>"_q;
	}
	if (group.hasReplaced) {
		html += u"<span class=\"tag rep\">Replaced %1&times;</span>"_q
			.arg(group.maxRealVersion);
	}
	if (group.hasDuplicate) {
		html += u"<span class=\"tag dup\">Duplicate</span>"_q;
	}
	if (group.hasFailed) {
		html += u"<span class=\"tag fail\">Failed</span>"_q;
	}
	html += u"</div>"_q;
	if (!group.link.isEmpty()) {
		html += u"<div class=\"ghead-actions\"><a class=\"chat-link\" target=\"_blank\" rel=\"noopener noreferrer\""_q;
		AppendAttr(html, u"href", group.link);
		html += u">Open in chat &#8599;</a></div>"_q;
	}
	html += u"</div>"_q;

	if (!group.caption.isEmpty()) {
		html += u"<p class=\"cap\">"_q;
		html += EscapeHtml(group.caption);
		html += u"</p>"_q;
	}

	auto inGrid = false;
	for (const auto *row : group.rows) {
		const auto isMarker = (row->status == int(MonitorFileStatus::skipped))
			&& row->filePath.empty();
		if (isMarker) {
			if (inGrid) {
				html += u"</div>"_q;
				inGrid = false;
			}
			const auto reason = QString::fromStdString(row->errorInfo);
			html += uR"HTML(<p class="note"><svg width="15" height="15" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><circle cx="12" cy="12" r="10"/><line x1="12" y1="8" x2="12" y2="12"/><line x1="12" y1="16" x2="12.01" y2="16"/></svg><span>)HTML"_q;
			html += EscapeHtml(reason.isEmpty()
				? u"Deleted (media not archived)"_q
				: reason);
			html += u"</span></p>"_q;
			continue;
		}
		if (!inGrid) {
			html += u"<div class=\"files\">"_q;
			inGrid = true;
		}
		AppendFileCard(html, group, *row, root, timeStr);
	}
	if (inGrid) {
		html += u"</div>"_q;
	}
	html += u"</section>"_q;
}

void WriteMonitorReport(ID userId) {
	const auto root = ResolveSaveRoot();
	if (root.isEmpty()) {
		return;
	}
	const auto sessions = CollectActiveSessions();
	auto userIds = std::vector<ID>();
	userIds.reserve(sessions.size() + 1);
	for (const auto &[uid, _] : sessions) {
		userIds.push_back(uid);
	}
	if (userId && sessions.find(userId) == end(sessions)) {
		userIds.push_back(userId);
	}
	if (userIds.empty()) {
		return;
	}

	const auto rows = AyuDatabase::Monitor::getMonitorReportFiles(
		userIds,
		kReportTotalLimit,
		kReportPerPeerReserve);

	auto groups = std::vector<Grouped>();
	auto summary = ReportSummary();
	CollectReportGroups(rows, sessions, root, groups, summary);

	auto html = QString();
	html.reserve(128 * 1024);
	AppendHeadStyles(html);
	AppendHeaderAndSidebar(
		html,
		int(rows.size()),
		int(groups.size()),
		summary);

	if (groups.empty()) {
		html += uR"HTML(<div class="empty-state"><p class="empty-title">No downloads yet</p><p class="empty-desc">Archived media from monitored chats will appear here.</p></div>)HTML"_q;
	}

	auto currentDay = QString();
	for (const auto &group : groups) {
		AppendGroupHtml(html, group, root, currentDay);
	}

	AppendFooterAndScript(html);

	QDir().mkpath(root);
	// Atomic swap via QSaveFile so a browser reload mid-write never
	// observes a truncated HTML file.
	auto file = QSaveFile(root + u"MONITOR-REPORT.html"_q);
	if (file.open(QIODevice::WriteOnly)) {
		file.write(html.toUtf8());
		file.commit();
	}
}

void FlushReport() {
	const auto userId = PendingUserId();
	PendingUserId() = 0;
	if (userId) {
		WriteMonitorReport(userId);
	}
}

} // namespace

void ScheduleMonitorReport(ID userId) {
	// Coalesce everything into the latest requester; WriteMonitorReport
	// aggregates across all active accounts sharing the save root.
	static const auto connected = [] {
		QObject::connect(&ReportTimer(), &QTimer::timeout, [] {
			FlushReport();
		});
		return true;
	}();
	Q_UNUSED(connected);
	PendingUserId() = userId;
	if (!ReportTimer().isActive()) {
		ReportTimer().start(kReportThrottleMs);
	}
}

} // namespace AyuFeatures::Monitor
