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
constexpr auto kReportRows = 500;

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

[[nodiscard]] Main::Session *FindSession(ID userId) {
	for (const auto &entry : Core::App().domain().accounts()) {
		const auto account = entry.account.get();
		if (account
			&& account->sessionExists()
			&& (account->session().userId().bare & PeerId::kChatTypeMask)
				== userId) {
			return &account->session();
		}
	}
	return nullptr;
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

// Extract a {post} folder segment ("post12345_Title" or "post12345") from
// a relative path when no forum topic is present. Pure local string scan.
[[nodiscard]] QString PostLabelFromRelPath(const QString &rel) {
	if (rel.isEmpty()) {
		return QString();
	}
	const auto parts = rel.split(QChar('/'), Qt::SkipEmptyParts);
	// Skip the trailing filename segment; only inspect directory folders.
	for (auto i = 0; i + 1 < parts.size(); ++i) {
		const auto &seg = parts[i];
		if (!seg.startsWith(u"post"_q) || seg.size() <= 4) {
			continue;
		}
		auto j = 4;
		while (j < seg.size() && seg[j].isDigit()) {
			++j;
		}
		if (j == 4) {
			continue;
		}
		if (j == seg.size()) {
			return seg;
		}
		if (seg[j] == u'_') {
			return seg;
		}
	}
	return QString();
}

struct Grouped {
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
	QString contextLabel;
	QString link;
	QString caption;
	std::vector<const MonitorFile *> rows;
};

struct ReportSummary {
	int deletedGroups = 0;
	int replacedGroups = 0;
	int duplicateGroups = 0;
	int failedGroups = 0;
	int64 totalBytes = 0;
	std::vector<std::tuple<ID, QString, int>> chats;
	std::set<std::string> presentTypes;
};

void CollectReportGroups(
		const MonitorFilePage &page,
		Main::Session *session,
		const QString &root,
		std::vector<Grouped> &groups,
		ReportSummary &summary) {
	auto groupIndex = std::map<std::pair<ID, int>, size_t>();
	for (const auto &row : page.rows) {
		if (row.status == int(MonitorFileStatus::done)) {
			summary.totalBytes += row.fileSize;
		}
		const auto key = std::pair(row.peerId, row.messageId);
		const auto it = groupIndex.find(key);
		const auto index = (it == end(groupIndex))
			? groups.size()
			: it->second;
		if (it == end(groupIndex)) {
			groups.push_back(Grouped{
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

	auto chatCounts = std::map<ID, std::pair<QString, int>>();
	for (auto &group : groups) {
		group.chatName = u"chat %1"_q.arg(group.peerId);
		if (session) {
			auto &data = session->data();
			const auto candidates = {
				peerFromChannel(ChannelId(group.peerId)),
				peerFromChat(ChatId(group.peerId)),
				peerFromUser(UserId(group.peerId)),
			};
			for (const auto &candidate : candidates) {
				if (const auto peer = data.peerLoaded(candidate)) {
					group.chatName = peer->name();
					if (peer->isChannel() || peer->isMegagroup()) {
						group.link = u"https://t.me/c/%1/%2"_q
							.arg(group.peerId)
							.arg(group.messageId);
					}
					if (peer->isForum() && group.topicId > 0) {
						if (const auto channel = peer->asChannel()) {
							if (const auto forum = channel->forum()) {
								if (const auto topic = forum->topicFor(
										MsgId(group.topicId))) {
									group.contextLabel = topic->title();
								}
							}
						}
						if (group.contextLabel.isEmpty()
							&& MsgId(group.topicId) == Data::ForumTopic::kGeneralId) {
							group.contextLabel = u"General"_q;
						}
					}
					break;
				}
			}
		}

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
			if (!row->type.empty()) {
				summary.presentTypes.insert(row->type);
			}
			if (group.contextLabel.isEmpty() && !row->filePath.empty()) {
				const auto path = QString::fromStdString(row->filePath);
				if (IsUnderSaveRoot(path)) {
					group.contextLabel = PostLabelFromRelPath(path.mid(root.size()));
				}
			}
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

		auto &entry = chatCounts[group.peerId];
		if (entry.first.isEmpty()) {
			entry.first = group.chatName;
		}
		++entry.second;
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

	summary.chats.reserve(chatCounts.size());
	for (const auto &[peerId, info] : chatCounts) {
		summary.chats.emplace_back(peerId, info.first, info.second);
	}
	std::sort(
		summary.chats.begin(),
		summary.chats.end(),
		[](const auto &a, const auto &b) {
			if (std::get<2>(a) != std::get<2>(b)) {
				return std::get<2>(a) > std::get<2>(b);
			}
			return QString::compare(
				std::get<1>(a),
				std::get<1>(b),
				Qt::CaseInsensitive) < 0;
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
.topbar-inner{max-width:1120px;margin:0 auto;padding:20px 24px 16px;display:flex;align-items:center;justify-content:space-between;gap:16px;flex-wrap:wrap}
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
.toolbar{max-width:1120px;margin:0 auto;padding:10px 24px;display:flex;align-items:center;gap:8px;flex-wrap:wrap}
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
.toolbar-right{margin-left:auto;display:flex;align-items:center;gap:8px}
.result-count{font-size:12px;color:var(--ink-3);font-variant-numeric:tabular-nums;white-space:nowrap}
.btn-link{border:0;background:transparent;color:var(--primary);padding:4px 6px;border-radius:var(--r-sm);cursor:pointer;font-size:13px}
.btn-link:hover{color:var(--primary-hover);background:var(--primary-bg)}
.btn-link[hidden]{display:none}
main{max-width:1120px;margin:0 auto;padding:20px 24px 72px}
.day-header{display:flex;align-items:center;gap:10px;margin:20px 0 10px;font-size:12px;font-weight:600;color:var(--ink-3);font-variant-numeric:tabular-nums}
.day-header:first-child{margin-top:4px}
.day-header::after{content:"";flex:1;height:1px;background:var(--border-soft)}
.day-header[hidden]{display:none}
.group{background:var(--bg-container);border:1px solid var(--border-soft);border-radius:var(--r-lg);box-shadow:var(--shadow-card);padding:16px 20px;margin-bottom:12px;transition:border-color .15s var(--ease),box-shadow .15s var(--ease)}
.group:hover{border-color:var(--border)}
.group[data-deleted="1"]{box-shadow:var(--shadow-card),inset 3px 0 0 var(--error)}
.group[data-deleted="0"][data-replaced="1"]{box-shadow:var(--shadow-card),inset 3px 0 0 var(--warn)}
.group[hidden]{display:none}
.ghead{display:flex;align-items:center;justify-content:space-between;gap:12px;flex-wrap:wrap}
.ghead-left{display:flex;align-items:center;gap:8px;flex-wrap:wrap;min-width:0}
.chat{font-size:15px;font-weight:600;color:var(--ink-1)}
.topic-pill{font-size:12px;color:var(--ink-2);background:var(--bg-hover);border-radius:var(--r-sm);padding:1px 7px;max-width:260px;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
.msgid{font-family:var(--font-mono);font-size:12px;color:var(--ink-3);font-variant-numeric:tabular-nums}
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
.files{display:grid;grid-template-columns:repeat(auto-fill,minmax(196px,1fr));gap:12px;margin-top:12px}
.file{display:flex;flex-direction:column;border:1px solid var(--border-soft);border-radius:var(--r-lg);overflow:hidden;text-decoration:none;color:inherit;background:var(--bg-container);transition:border-color .15s var(--ease),box-shadow .15s var(--ease)}
.file:hover{border-color:var(--primary-border);box-shadow:0 4px 12px rgba(0,0,0,.06)}
.thumb-wrap{position:relative;width:100%;height:136px;background:var(--bg-layout);overflow:hidden}
.thumb{width:100%;height:100%;object-fit:cover;display:block;transition:transform .25s var(--ease)}
.file:hover .thumb{transform:scale(1.03)}
.thumb-placeholder{width:100%;height:100%;display:flex;flex-direction:column;align-items:center;justify-content:center;gap:6px;color:var(--ink-3);background:linear-gradient(180deg,#fafafa 0%,#f0f2f5 100%)}
.thumb-placeholder span{font-size:11px;font-weight:600;letter-spacing:.04em;text-transform:uppercase;padding:2px 7px;border-radius:var(--r-sm);background:rgba(0,0,0,.05);color:var(--ink-2)}
.ver-pill{position:absolute;top:8px;left:8px;padding:1px 6px;border-radius:var(--r-sm);background:rgba(0,0,0,.65);color:#fff;font-family:var(--font-mono);font-size:11px;line-height:18px;backdrop-filter:blur(4px)}
)HTML"_q;

	html += uR"HTML(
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
@media (max-width:640px){
  .topbar-inner,.toolbar,main{padding-left:14px;padding-right:14px}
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
  <p class="empty-desc">Try adjusting the search text or status filters.</p>
  <button id="empty-reset" class="btn-default" type="button">Reset filters</button>
</div>
</main>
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
  const chatSel=document.getElementById('chat-filter');
  const typeSel=document.getElementById('type-filter');
  const sortSel=document.getElementById('sort-mode');
  const statusBtns=Array.from(document.querySelectorAll('[data-filter-status]'));
  const visibleCount=document.getElementById('visible-count');
  const resetBtn=document.getElementById('reset-filters');
  const emptyResetBtn=document.getElementById('empty-reset');
  const backTop=document.getElementById('back-top');
  let activeStatus='all';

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

  function applySortAndFilters(){
    const query=qInput.value.trim().toLowerCase();
    const peer=chatSel.value;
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
      const headerMap=new Map(dayHeaders.map(h=>[h.dataset.day,h]));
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
      if(ok&&peer!=='all'&&g.dataset.peer!==peer)ok=false;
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
      for(const h of dayHeaders)h.hidden=!(dayVisible.get(h.dataset.day)>0);
    }
    const total=groups.length;
    visibleCount.textContent=shown+' / '+total+' messages';
    const filtered=activeStatus!=='all'||peer!=='all'||type!=='all'||query!==''||sort!=='newest';
    resetBtn.hidden=!filtered;
    emptyBox.hidden=total===0||shown>0;
  }

  for(const btn of statusBtns){
    btn.addEventListener('click',()=>{
      activeStatus=btn.dataset.filterStatus;
      for(const b of statusBtns)b.setAttribute('aria-pressed',b===btn?'true':'false');
      applySortAndFilters();
    });
  }
  qInput.addEventListener('input',applySortAndFilters);
  qClear.addEventListener('click',()=>{qInput.value='';qInput.focus();applySortAndFilters();});
  chatSel.addEventListener('change',applySortAndFilters);
  typeSel.addEventListener('change',applySortAndFilters);
  sortSel.addEventListener('change',applySortAndFilters);

  function resetAll(){
    activeStatus='all';
    for(const b of statusBtns)b.setAttribute('aria-pressed',b.dataset.filterStatus==='all'?'true':'false');
    qInput.value='';chatSel.value='all';typeSel.value='all';sortSel.value='newest';
    applySortAndFilters();
  }
  resetBtn.addEventListener('click',resetAll);
  emptyResetBtn.addEventListener('click',resetAll);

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

    lbMeta.textContent=[d.chat,d.msg,d.time,d.type,d.size].filter(Boolean).join(' · ');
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
    if(e.key==='/'&&document.activeElement!==qInput&&!['INPUT','TEXTAREA','SELECT'].includes(document.activeElement?.tagName)){
      e.preventDefault();qInput.focus();
    }
  });
})();
</script></body></html>)HTML"_q;
}

void AppendHeaderAndToolbar(
		QString &html,
		int recordCount,
		int groupCount,
		const ReportSummary &summary) {
	const auto now = base::unixtime::now();
	const auto recordLabel = (recordCount >= kReportRows)
		? u"Latest %1 records"_q.arg(recordCount)
		: u"%1 records"_q.arg(recordCount);
	html += uR"HTML(<header class="topbar"><div class="topbar-inner"><div class="brand"><div class="brand-icon" aria-hidden="true"><svg width="20" height="20" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M21 15v4a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2v-4"/><polyline points="7 10 12 15 17 10"/><line x1="12" y1="15" x2="12" y2="3"/></svg></div><div><h1>Monitor Report</h1><p class="brand-meta"><span>Updated %1</span> &middot; <span>%2</span> &middot; <span>%3 messages</span> &middot; <span>%4</span></p></div></div>)HTML"_q
		.arg(EscapeHtml(ReportTime(now)))
		.arg(EscapeHtml(recordLabel))
		.arg(groupCount)
		.arg(EscapeHtml(FormatBytes(summary.totalBytes)));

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

	html += uR"HTML(<div class="toolbar-wrap"><div class="toolbar"><div class="search-box"><svg class="search-icon" width="14" height="14" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><circle cx="11" cy="11" r="8"/><path d="m21 21-4.3-4.3"/></svg><input id="q" class="ctrl search-input" type="search" aria-label="Search messages, files, captions" placeholder="Search chat, #id, filename, caption... ( / )"><button id="q-clear" class="search-clear" type="button" aria-label="Clear search" hidden><svg width="10" height="10" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.5" stroke-linecap="round"><path d="M18 6 6 18M6 6l12 12"/></svg></button></div>)HTML"_q;

	html += u"<select id=\"chat-filter\" class=\"ctrl select-ctrl\" aria-label=\"Filter by chat\"><option value=\"all\">All chats (%1)</option>"_q
		.arg(groupCount);
	for (const auto &[peerId, name, count] : summary.chats) {
		html += u"<option value=\"%1\">%2 (%3)</option>"_q
			.arg(peerId)
			.arg(EscapeHtml(name))
			.arg(count);
	}
	html += u"</select>"_q;

	html += u"<select id=\"type-filter\" class=\"ctrl select-ctrl\" aria-label=\"Filter by media type\"><option value=\"all\">All types</option>"_q;
	for (const auto &type : summary.presentTypes) {
		const auto raw = QString::fromStdString(type);
		html += u"<option value=\"%1\">%2</option>"_q
			.arg(EscapeHtml(raw))
			.arg(EscapeHtml(TypeLabel(type)));
	}
	html += u"</select>"_q;

	html += uR"HTML(<select id="sort-mode" class="ctrl select-ctrl" aria-label="Sort order"><option value="newest">Newest first</option><option value="invisible">Deleted &amp; Replaced first</option><option value="oldest">Oldest first</option></select><div class="toolbar-right"><span id="visible-count" class="result-count">%1 / %1 messages</span><button id="reset-filters" class="btn-link" type="button" hidden>Reset</button></div></div></div><main id="feed">)HTML"_q
		.arg(groupCount);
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
	} else if (isSuperseded) {
		lbStatus = u"Replaced by v%1"_q.arg(row.version + 1);
		lbStatusCls = u"rep"_q;
	} else if (isDuplicate) {
		const auto err = QString::fromStdString(row.errorInfo);
		lbStatus = err.isEmpty() ? u"Duplicate"_q : err;
		lbStatusCls = u"dup"_q;
	} else if (row.status == int(MonitorFileStatus::failed)) {
		const auto err = QString::fromStdString(row.errorInfo);
		lbStatus = err.isEmpty() ? u"Failed"_q : u"Failed · %1"_q.arg(err);
		lbStatusCls = u"fail"_q;
	} else if (row.status == int(MonitorFileStatus::pending)) {
		lbStatus = u"Downloading"_q;
		lbStatusCls = u"pend"_q;
	}

	const auto canLightbox = !url.isEmpty()
		&& (row.status == int(MonitorFileStatus::done) || isDuplicate);

	html += u"<a class=\"file\" href=\"%1\" target=\"_blank\" rel=\"noopener noreferrer\" data-lb=\"%2\" data-type=\"%3\" data-name=\"%4\" data-rel=\"%5\" data-chat=\"%6\" data-msg=\"#%7\" data-time=\"%8\" data-size=\"%9\" data-ver=\"%10\" data-status=\"%11\" data-status-cls=\"%12\" data-cap=\"%13\" data-link=\"%14\">"_q
		.arg(EscapeHtml(url))
		.arg(canLightbox ? 1 : 0)
		.arg(EscapeHtml(typeQ))
		.arg(EscapeHtml(name))
		.arg(EscapeHtml(rel))
		.arg(EscapeHtml(group.chatName))
		.arg(group.messageId)
		.arg(EscapeHtml(timeStr))
		.arg(EscapeHtml(sizeStr))
		.arg(EscapeHtml(verStr))
		.arg(EscapeHtml(lbStatus))
		.arg(EscapeHtml(lbStatusCls))
		.arg(EscapeHtml(group.caption))
		.arg(EscapeHtml(group.link));

	html += u"<div class=\"thumb-wrap\">"_q;
	if (row.type == "photo" && canLightbox) {
		html += u"<img class=\"thumb\" loading=\"lazy\" decoding=\"async\" src=\"%1\" alt=\"\">"_q
			.arg(EscapeHtml(url));
	} else {
		html += u"<div class=\"thumb-placeholder\">%1<span>%2</span></div>"_q
			.arg(MediaTypeIconSvg(row.type))
			.arg(EscapeHtml(typeQ));
	}
	if (!verStr.isEmpty()) {
		html += u"<span class=\"ver-pill\">%1</span>"_q
			.arg(EscapeHtml(verStr));
	}
	html += u"</div>"_q;

	html += u"<div class=\"fmeta\"><div class=\"fname\" title=\"%1\">%1</div>"_q
		.arg(EscapeHtml(name));

	const auto hasTags = isDuplicate
		|| (row.deletedDate > 0)
		|| isSuperseded
		|| (row.status == int(MonitorFileStatus::failed))
		|| (row.status == int(MonitorFileStatus::pending));
	if (hasTags) {
		html += u"<div class=\"ftags\">"_q;
		if (row.deletedDate > 0) {
			html += u"<span class=\"tag del\">Del %1</span>"_q
				.arg(EscapeHtml(ReportTime(row.deletedDate)));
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
	html += u"<div class=\"fsub\"><span class=\"fnote\" title=\"%1\">%1</span><span>%2</span></div></div></a>"_q
		.arg(EscapeHtml(leftNote))
		.arg(EscapeHtml(sizeStr));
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
		html += u"<div class=\"day-header\" data-day=\"%1\">%1</div>"_q
			.arg(EscapeHtml(day));
	}

	auto typesList = QStringList();
	auto searchParts = QStringList{
		group.chatName,
		group.contextLabel,
		u"#%1"_q.arg(group.messageId),
		group.caption,
	};
	for (const auto *row : group.rows) {
		const auto typeQ = QString::fromStdString(row->type);
		if (!typeQ.isEmpty() && !typesList.contains(typeQ)) {
			typesList.push_back(typeQ);
		}
		const auto path = QString::fromStdString(row->filePath);
		const auto rel = IsUnderSaveRoot(path)
			? path.mid(root.size())
			: path;
		if (!rel.isEmpty()) {
			searchParts.push_back(QFileInfo(path).fileName());
			searchParts.push_back(rel);
		}
		if (!row->errorInfo.empty()) {
			searchParts.push_back(QString::fromStdString(row->errorInfo));
		}
		searchParts.push_back(typeQ);
	}
	const auto searchText = searchParts.join(QChar(' ')).simplified();

	html += u"<section class=\"group\" data-peer=\"%1\" data-msg=\"%2\" data-day=\"%3\" data-ts=\"%4\" data-deleted=\"%5\" data-del-ts=\"%6\" data-replaced=\"%7\" data-duplicate=\"%8\" data-failed=\"%9\" data-types=\"%10\" data-search=\"%11\">"_q
		.arg(group.peerId)
		.arg(group.messageId)
		.arg(EscapeHtml(day))
		.arg(group.ts)
		.arg(group.hasDeleted ? 1 : 0)
		.arg(group.deletedTs)
		.arg(group.hasReplaced ? 1 : 0)
		.arg(group.hasDuplicate ? 1 : 0)
		.arg(group.hasFailed ? 1 : 0)
		.arg(EscapeHtml(typesList.join(QChar(' '))))
		.arg(EscapeHtml(searchText));

	html += u"<div class=\"ghead\"><div class=\"ghead-left\">"_q;
	html += u"<span class=\"chat\">%1</span>"_q.arg(EscapeHtml(group.chatName));
	if (!group.contextLabel.isEmpty()) {
		html += u"<span class=\"topic-pill\" title=\"%1\">%1</span>"_q
			.arg(EscapeHtml(group.contextLabel));
	}
	html += u"<span class=\"msgid\">#%1</span>"_q.arg(group.messageId);
	if (!timeStr.isEmpty()) {
		html += u"<span class=\"mtime\">%1</span>"_q.arg(EscapeHtml(timeStr));
	}
	if (group.hasDeleted) {
		html += u"<span class=\"tag del\">Del %1</span>"_q
			.arg(EscapeHtml(ReportTime(group.deletedTs)));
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
		html += u"<div class=\"ghead-actions\"><a class=\"chat-link\" href=\"%1\" target=\"_blank\" rel=\"noopener noreferrer\">Open in chat &#8599;</a></div>"_q
			.arg(EscapeHtml(group.link));
	}
	html += u"</div>"_q;

	if (!group.caption.isEmpty()) {
		html += u"<p class=\"cap\">%1</p>"_q
			.arg(EscapeHtml(group.caption));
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
			html += uR"HTML(<p class="note"><svg width="15" height="15" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><circle cx="12" cy="12" r="10"/><line x1="12" y1="8" x2="12" y2="12"/><line x1="12" y1="16" x2="12.01" y2="16"/></svg><span>%1</span></p>)HTML"_q
				.arg(EscapeHtml(reason.isEmpty()
					? u"Deleted (media not archived)"_q
					: reason));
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
	const auto session = FindSession(userId);

	// The most recent records, newest first (keyset order).
	const auto page = AyuDatabase::Monitor::getMonitorFilesPage(
		userId,
		MonitorFileFilter(),
		0,
		kReportRows);

	auto groups = std::vector<Grouped>();
	auto summary = ReportSummary();
	CollectReportGroups(page, session, root, groups, summary);

	auto html = QString();
	html.reserve(96 * 1024);
	AppendHeadStyles(html);
	AppendHeaderAndToolbar(
		html,
		int(page.rows.size()),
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
	// Coalesce everything into the latest requester; single-account use
	// means this is the same account in practice.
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
