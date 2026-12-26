// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/monitor/monitor_report.h"
#include "ayu/features/monitor/monitor_report_shell.h"

#include "ayu/data/ayu_database.h"
#include "ayu/features/monitor/monitor.h"
#include "base/unixtime.h"
#include "logs.h"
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
#include <QFile>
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
// One data chunk / rendered page. The DB query itself is unbounded.
constexpr auto kReportPageSize = 2500;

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

[[nodiscard]] bool IsUnderRoot(
		const QString &path,
		const QString &root) {
#ifdef Q_OS_WIN
	return path.startsWith(root, Qt::CaseInsensitive);
#else
	return path.startsWith(root);
#endif
}

[[nodiscard]] QString ReportUrl(
		const QString &path,
		const QString &root) {
	if (path.isEmpty()) {
		return QString();
	}
	return IsUnderRoot(path, root)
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
		if (peerLoadedOk) {
			acc.name = group.chatName;
		} else if (!diskChatName.isEmpty()) {
			if (acc.name.isEmpty() || acc.name.startsWith(u"chat "_q)) {
				acc.name = diskChatName;
			}
		} else if (acc.name.isEmpty()) {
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

	// A marker-only group has no file path to derive a chat name from.
	// Reuse the name collected from sibling rows of the same peer instead
	// of leaving the card as "chat <peerId>".
	for (auto &group : groups) {
		const auto it = chatMap.find(group.peerId);
		if (it != end(chatMap)
			&& !it->second.name.isEmpty()
			&& (group.chatName.isEmpty()
				|| group.chatName.startsWith(u"chat "_q))) {
			group.chatName = it->second.name;
		}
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

// Compact JSON for an external JS data chunk. U+2028/U+2029 are legal
// JSON but hostile to JS parsers, so escape them explicitly.
void AppendJsonString(QByteArray &out, QStringView text) {
	out += '"';
	auto i = qsizetype(0);
	while (i < text.size()) {
		const auto ch = text[i];
		const auto code = ch.unicode();
		if (ch == u'"') {
			out += "\\\"";
			++i;
		} else if (ch == u'\\') {
			out += "\\\\";
			++i;
		} else if (code == 8) {
			out += "\\b";
			++i;
		} else if (code == 12) {
			out += "\\f";
			++i;
		} else if (code == 10) {
			out += "\\n";
			++i;
		} else if (code == 13) {
			out += "\\r";
			++i;
		} else if (code == 9) {
			out += "\\t";
			++i;
		} else if (code < 0x20) {
			out += "\\u";
			out += QByteArray::number(code, 16).rightJustified(4, '0');
			++i;
		} else if (code == 0x2028) {
			out += "\\u2028";
			++i;
		} else if (code == 0x2029) {
			out += "\\u2029";
			++i;
		} else {
			const auto start = i;
			while (i < text.size()) {
				const auto current = text[i];
				const auto currentCode = current.unicode();
				if (current == u'"'
					|| current == u'\\'
					|| currentCode < 0x20
					|| currentCode == 0x2028
					|| currentCode == 0x2029) {
					break;
				}
				if (current.isHighSurrogate()
					&& i + 1 < text.size()
					&& text[i + 1].isLowSurrogate()) {
					i += 2;
				} else {
					++i;
				}
			}
			out += text.mid(start, i - start).toString().toUtf8();
		}
	}
	out += '"';
}

void AppendJsonInt(QByteArray &out, qint64 value) {
	out += QByteArray::number(value);
}

void AppendJsonBool(QByteArray &out, bool value) {
	out += value ? '1' : '0';
}

void AppendStringArray(
		QByteArray &out,
		const std::vector<QString> &values) {
	out += '[';
	for (auto i = size_t(0); i != values.size(); ++i) {
		if (i) {
			out += ',';
		}
		AppendJsonString(out, values[i]);
	}
	out += ']';
}

struct DisplayTag {
	QString text;
	QString cls;
};

void AppendTagsJson(
		QByteArray &out,
		const std::vector<DisplayTag> &tags) {
	out += '[';
	for (auto i = size_t(0); i != tags.size(); ++i) {
		if (i) {
			out += ',';
		}
		out += '[';
		AppendJsonString(out, tags[i].text);
		out += ',';
		AppendJsonString(out, tags[i].cls);
		out += ']';
	}
	out += ']';
}

[[nodiscard]] QString GroupTypes(const Grouped &group) {
	auto types = QStringList();
	for (const auto *row : group.rows) {
		const auto type = QString::fromStdString(row->type);
		if (!type.isEmpty() && !types.contains(type)) {
			types.push_back(type);
		}
	}
	return types.join(QChar(' '));
}

[[nodiscard]] QString GroupSearchText(const Grouped &group) {
	auto parts = QStringList{
		group.chatName,
		group.contextLabel,
		group.senderName,
		u"#%1"_q.arg(group.messageId),
		group.caption,
	};
	for (const auto *row : group.rows) {
		const auto type = QString::fromStdString(row->type);
		if (!type.isEmpty()) {
			parts.push_back(type);
		}
		if (!row->filePath.empty()) {
			parts.push_back(
				QFileInfo(QString::fromStdString(row->filePath)).fileName());
		}
		if (!row->errorInfo.empty()) {
			parts.push_back(QString::fromStdString(row->errorInfo));
		}
	}
	return parts.join(QChar(' ')).simplified();
}

[[nodiscard]] std::vector<DisplayTag> GroupTags(const Grouped &group) {
	auto tags = std::vector<DisplayTag>();
	if (group.hasDeleted) {
		tags.push_back({ u"Del %1"_q.arg(ReportTime(group.deletedTs)), u"del"_q });
	}
	if (group.hasReplaced) {
		auto text = u"Replaced %1"_q.arg(group.maxRealVersion);
		text += QChar(0x00D7);
		tags.push_back({ std::move(text), u"rep"_q });
	}
	if (group.hasDuplicate) {
		tags.push_back({ u"Duplicate"_q, u"dup"_q });
	}
	if (group.hasFailed) {
		tags.push_back({ u"Failed"_q, u"fail"_q });
	}
	return tags;
}

struct FileDisplay {
	bool marker = false;
	QString reason;
	QString name;
	QString url;
	QString rel;
	QString type;
	QString sizeText;
	QString version;
	QString status;
	QString statusCls;
	bool lightbox = false;
	QString note;
	std::vector<DisplayTag> tags;
};

[[nodiscard]] FileDisplay MakeFileDisplay(
		const Grouped &group,
		const MonitorFile &row,
		const QString &root) {
	auto result = FileDisplay();
	const auto isMarker = (row.status == int(MonitorFileStatus::skipped))
		&& row.filePath.empty();
	if (isMarker) {
		result.marker = true;
		result.reason = QString::fromStdString(row.errorInfo);
		if (result.reason.isEmpty()) {
			result.reason = u"Deleted (media not archived)"_q;
		}
		return result;
	}

	const auto isDuplicate = (row.status == int(MonitorFileStatus::skipped))
		&& !row.filePath.empty();
	const auto path = QString::fromStdString(row.filePath);
	const auto underRoot = IsUnderRoot(path, root);
	result.rel = underRoot ? path.mid(root.size()) : path;
	result.url = ReportUrl(path, root);
	result.name = path.isEmpty() ? QString() : QFileInfo(path).fileName();
	result.type = QString::fromStdString(row.type);
	result.sizeText = FormatBytes(row.fileSize);
	result.version = (row.version > 0 && !isDuplicate)
		? u"v%1"_q.arg(row.version)
		: QString();
	const auto isSuperseded = group.hasReplaced
		&& !isDuplicate
		&& (row.version < group.maxRealVersion);
	const auto error = QString::fromStdString(row.errorInfo);

	if (row.deletedDate > 0) {
		result.status = u"Del %1"_q.arg(ReportTime(row.deletedDate));
		result.statusCls = u"del"_q;
	} else if (row.status == int(MonitorFileStatus::failed)) {
		result.status = error.isEmpty()
			? u"Failed"_q
			: u"Failed · %1"_q.arg(error);
		result.statusCls = u"fail"_q;
	} else if (isSuperseded) {
		result.status = u"Replaced by v%1"_q.arg(row.version + 1);
		result.statusCls = u"rep"_q;
	} else if (isDuplicate) {
		result.status = error.isEmpty() ? u"Duplicate"_q : error;
		result.statusCls = u"dup"_q;
	} else if (row.status == int(MonitorFileStatus::pending)) {
		result.status = u"Downloading"_q;
		result.statusCls = u"pend"_q;
	}

	if (row.deletedDate > 0) {
		result.tags.push_back({
			u"Del %1"_q.arg(ReportTime(row.deletedDate)),
			u"del"_q,
		});
	}
	if (isSuperseded) {
		auto text = u"Replaced "_q;
		text += QChar(0x2192);
		text += u" v%1"_q.arg(row.version + 1);
		result.tags.push_back({ std::move(text), u"rep"_q });
	}
	if (isDuplicate) {
		result.tags.push_back({ u"Duplicate"_q, u"dup"_q });
	}
	if (row.status == int(MonitorFileStatus::failed)) {
		result.tags.push_back({ u"Failed"_q, u"fail"_q });
	}
	if (row.status == int(MonitorFileStatus::pending)) {
		result.tags.push_back({ u"Downloading"_q, u"pend"_q });
	}

	result.note = result.type;
	if (isDuplicate && !error.isEmpty()) {
		result.note = error;
		if (result.note.startsWith(u"duplicate "_q)) {
			result.note = result.note.mid(10);
		}
	} else if (row.status == int(MonitorFileStatus::failed)
		&& !error.isEmpty()) {
		result.note = error;
	}
	result.lightbox = !result.url.isEmpty()
		&& (row.status == int(MonitorFileStatus::done) || isDuplicate);
	return result;
}

void AppendFileJson(
		QByteArray &out,
		const Grouped &group,
		const MonitorFile &row,
		const QString &root) {
	const auto display = MakeFileDisplay(group, row, root);
	if (display.marker) {
		out += "{\"k\":\"m\",\"r\":";
		AppendJsonString(out, display.reason);
		out += '}';
		return;
	}
	out += "{\"k\":\"f\",\"n\":";
	AppendJsonString(out, display.name);
	out += ",\"u\":";
	AppendJsonString(out, display.url);
	out += ",\"r\":";
	AppendJsonString(out, display.rel);
	out += ",\"ty\":";
	AppendJsonString(out, display.type);
	out += ",\"sz\":";
	AppendJsonString(out, display.sizeText);
	out += ",\"v\":";
	AppendJsonString(out, display.version);
	out += ",\"st\":";
	AppendJsonString(out, display.status);
	out += ",\"sc\":";
	AppendJsonString(out, display.statusCls);
	out += ",\"lb\":";
	AppendJsonBool(out, display.lightbox);
	out += ",\"note\":";
	AppendJsonString(out, display.note);
	out += ",\"tags\":";
	AppendTagsJson(out, display.tags);
	out += '}';
}

void AppendGroupJson(
		QByteArray &out,
		const Grouped &group,
		const QString &root) {
	const auto day = (group.ts > 0) ? ReportDay(group.ts) : u"Unknown date"_q;
	const auto time = (group.ts > 0) ? ReportTime(group.ts) : QString();
	out += "{\"p\":";
	AppendJsonInt(out, group.peerId);
	out += ",\"c\":";
	AppendJsonString(out, group.chatName);
	out += ",\"ck\":";
	AppendJsonString(out, group.contextKey);
	out += ",\"cc\":";
	AppendJsonString(out, group.contextKind);
	out += ",\"cl\":";
	AppendJsonString(out, group.contextLabel);
	out += ",\"m\":";
	AppendJsonInt(out, group.messageId);
	out += ",\"t\":";
	AppendJsonInt(out, group.ts);
	out += ",\"d\":";
	AppendJsonString(out, day);
	out += ",\"tm\":";
	AppendJsonString(out, time);
	out += ",\"si\":";
	AppendJsonInt(out, group.senderId);
	out += ",\"sn\":";
	AppendJsonString(out, group.senderName);
	out += ",\"cap\":";
	AppendJsonString(out, group.caption);
	out += ",\"ln\":";
	AppendJsonString(out, group.link);
	out += ",\"del\":";
	AppendJsonBool(out, group.hasDeleted);
	out += ",\"rep\":";
	AppendJsonInt(out, group.hasReplaced ? group.maxRealVersion : 0);
	out += ",\"dup\":";
	AppendJsonBool(out, group.hasDuplicate);
	out += ",\"fail\":";
	AppendJsonBool(out, group.hasFailed);
	out += ",\"dts\":";
	AppendJsonInt(out, group.deletedTs);
	out += ",\"ty\":";
	AppendJsonString(out, GroupTypes(group));
	out += ",\"q\":";
	AppendJsonString(out, GroupSearchText(group));
	out += ",\"tags\":";
	AppendTagsJson(out, GroupTags(group));
	out += ",\"f\":[";
	auto first = true;
	for (const auto *row : group.rows) {
		if (!first) {
			out += ',';
		}
		first = false;
		AppendFileJson(out, group, *row, root);
	}
	out += "]}";
}

void AppendChatJson(QByteArray &out, const ChatNode &chat) {
	out += "{\"id\":";
	AppendJsonInt(out, chat.peerId);
	out += ",\"name\":";
	AppendJsonString(out, chat.name);
	out += ",\"count\":";
	AppendJsonInt(out, chat.count);
	out += ",\"deleted\":";
	AppendJsonInt(out, chat.deletedCount);
	out += ",\"ts\":";
	AppendJsonInt(out, chat.latestTs);
	if (!chat.children.empty()) {
		out += ",\"children\":[";
		for (auto i = size_t(0); i != chat.children.size(); ++i) {
			if (i) {
				out += ',';
			}
			const auto &sub = chat.children[i];
			out += "{\"key\":";
			AppendJsonString(out, sub.key);
			out += ",\"kind\":";
			AppendJsonString(out, sub.kind);
			out += ",\"label\":";
			AppendJsonString(out, sub.label);
			out += ",\"count\":";
			AppendJsonInt(out, sub.count);
			out += ",\"deleted\":";
			AppendJsonInt(out, sub.deletedCount);
			out += ",\"ts\":";
			AppendJsonInt(out, sub.latestTs);
			out += '}';
		}
		out += ']';
	}
	out += '}';
}

void AppendSenderJson(QByteArray &out, const SenderNode &sender) {
	out += "{\"id\":";
	AppendJsonInt(out, sender.id);
	out += ",\"name\":";
	AppendJsonString(out, sender.name);
	out += ",\"count\":";
	AppendJsonInt(out, sender.count);
	out += ",\"deleted\":";
	AppendJsonInt(out, sender.deletedCount);
	out += ",\"ts\":";
	AppendJsonInt(out, sender.latestTs);
	out += '}';
}

void AppendManifestJson(
		QByteArray &out,
		const ReportSummary &summary,
		int rows,
		int groups,
		const QString &gen,
		const std::vector<QString> &chunks) {
	const auto now = base::unixtime::now();
	auto types = std::vector<QString>();
	types.reserve(summary.presentTypes.size());
	for (const auto &type : summary.presentTypes) {
		types.push_back(QString::fromStdString(type));
	}

	out += "{\"v\":2,\"gen\":";
	AppendJsonString(out, gen);
	out += ",\"generatedAt\":";
	AppendJsonInt(out, now);
	out += ",\"updatedText\":";
	AppendJsonString(out, ReportTime(now));
	out += ",\"rows\":";
	AppendJsonInt(out, rows);
	out += ",\"groups\":";
	AppendJsonInt(out, groups);
	out += ",\"bytesText\":";
	AppendJsonString(out, FormatBytes(summary.totalBytes));
	out += ",\"counts\":{\"deleted\":";
	AppendJsonInt(out, summary.deletedGroups);
	out += ",\"replaced\":";
	AppendJsonInt(out, summary.replacedGroups);
	out += ",\"duplicate\":";
	AppendJsonInt(out, summary.duplicateGroups);
	out += ",\"failed\":";
	AppendJsonInt(out, summary.failedGroups);
	out += "},\"types\":";
	AppendStringArray(out, types);
	out += ",\"chunks\":";
	AppendStringArray(out, chunks);
	out += ",\"chats\":[";
	for (auto i = size_t(0); i != summary.chatTree.size(); ++i) {
		if (i) {
			out += ',';
		}
		AppendChatJson(out, summary.chatTree[i]);
	}
	out += "],\"senders\":[";
	for (auto i = size_t(0); i != summary.senders.size(); ++i) {
		if (i) {
			out += ',';
		}
		AppendSenderJson(out, summary.senders[i]);
	}
	out += "]}";
}

[[nodiscard]] QByteArray BuildChunk(
		const std::vector<Grouped> &groups,
		const QString &root,
		int index,
		int begin,
		int end) {
	auto out = QByteArray();
	out.reserve(2 * 1024 * 1024);
	out += "MR_CHUNK(";
	out += QByteArray::number(index);
	out += ", [";
	for (auto i = begin; i < end; ++i) {
		if (i > begin) {
			out += ',';
		}
		AppendGroupJson(out, groups[i], root);
	}
	out += "]);\n";
	return out;
}

[[nodiscard]] bool WriteAtomically(
		const QString &path,
		const QByteArray &data) {
	auto file = QSaveFile(path);
	if (!file.open(QIODevice::WriteOnly)) {
		return false;
	}
	if (file.write(data) != data.size()) {
		file.cancelWriting();
		return false;
	}
	return file.commit();
}

[[nodiscard]] QString OldGeneration(const QString &path) {
	auto file = QFile(path);
	if (!file.open(QIODevice::ReadOnly)) {
		return QString();
	}
	const auto data = file.readAll();
	const auto marker = QByteArray("\"gen\":\"");
	const auto position = data.indexOf(marker);
	if (position < 0) {
		return QString();
	}
	const auto start = position + marker.size();
	const auto end = data.indexOf('"', start);
	if (end < 0) {
		return QString();
	}
	return QString::fromUtf8(data.mid(start, end - start));
}

// Keep the current and previous generations so an open report can finish
// loading while the next one is being written.
void CleanupChunks(
		const QString &directory,
		const QString &current,
		const QString &previous) {
	const auto entries = QDir(directory).entryList(
		{ u"chunk-*.js"_q },
		QDir::Files);
	for (const auto &name : entries) {
		const auto parts = name.split(QChar('-'));
		if (parts.size() < 3) {
			continue;
		}
		const auto generation = parts[1];
		if (generation == current || generation == previous) {
			continue;
		}
		QFile::remove(directory + name);
	}
}

void WriteMonitorReport(ID userId) {
	const auto root = ResolveSaveRoot();
	if (root.isEmpty()) {
		return;
	}
	const auto sessions = CollectActiveSessions();
	auto userIds = AyuDatabase::Monitor::getMonitorFileUserIds();
	const auto addUser = [&](ID id) {
		if (id && std::find(userIds.begin(), userIds.end(), id) == userIds.end()) {
			userIds.push_back(id);
		}
	};
	for (const auto &[uid, _] : sessions) {
		addUser(uid);
	}
	addUser(userId);
	if (userIds.empty()) {
		return;
	}

	const auto rows = AyuDatabase::Monitor::getAllMonitorReportFiles(userIds);
	auto groups = std::vector<Grouped>();
	auto summary = ReportSummary();
	CollectReportGroups(rows, sessions, root, groups, summary);

	const auto directory = root + u"MONITOR-REPORT-data/"_q;
	if (!QDir().mkpath(directory)) {
		LOG(("Failed to create monitor report data directory: %1").arg(directory));
		return;
	}
	const auto manifestPath = directory + u"manifest.js"_q;
	const auto previousGen = OldGeneration(manifestPath);
	static auto generationCounter = 0;
	const auto gen = QString::number(QDateTime::currentMSecsSinceEpoch())
		+ QString::number(++generationCounter);

	auto chunks = std::vector<QString>();
	const auto chunkCount = (int(groups.size()) + kReportPageSize - 1)
		/ kReportPageSize;
	for (auto index = 0; index < chunkCount; ++index) {
		const auto begin = index * kReportPageSize;
		const auto end = std::min(int(groups.size()), begin + kReportPageSize);
		const auto name = u"chunk-%1-%2.js"_q
			.arg(gen)
			.arg(QString::number(index + 1).rightJustified(4, QChar(u'0')));
		const auto data = BuildChunk(groups, root, index, begin, end);
		if (!WriteAtomically(directory + name, data)) {
			LOG(("Failed to write monitor report chunk: %1").arg(name));
			return;
		}
		chunks.push_back(name);
	}

	auto manifest = QByteArray();
	manifest += "window.MR_MANIFEST=";
	AppendManifestJson(
		manifest,
		summary,
		int(rows.size()),
		int(groups.size()),
		gen,
		chunks);
	manifest += ";\n";
	if (!WriteAtomically(manifestPath, manifest)) {
		LOG(("Failed to write monitor report manifest."));
		return;
	}
	if (!WriteAtomically(
			root + u"MONITOR-REPORT.html"_q,
			ReportShellHtml().toUtf8())) {
		LOG(("Failed to write monitor report shell."));
		return;
	}
	CleanupChunks(directory, gen, previousGen);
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
	// aggregates across all accounts sharing the save root.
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
