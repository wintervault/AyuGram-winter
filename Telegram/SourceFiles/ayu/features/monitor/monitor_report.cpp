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
#include <QTimer>

#include <map>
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

[[nodiscard]] QString ReportTime(int unixtime) {
	return base::unixtime::parse(unixtime).toString(u"MM-dd HH:mm"_q);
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

struct Grouped {
	ID peerId = 0;
	int messageId = 0;
	QString caption;
	std::vector<const MonitorFile *> rows;
};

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
	auto groupIndex = std::map<std::pair<ID, int>, size_t>();
	auto totalDone = 0;
	auto totalDeleted = 0;
	auto totalDuplicates = 0;
	for (const auto &row : page.rows) {
		if (row.status == int(MonitorFileStatus::done)) {
			++totalDone;
		}
		if (row.deletedDate > 0) {
			++totalDeleted;
		}
		if (row.status == int(MonitorFileStatus::skipped)
			&& !row.filePath.empty()) {
			++totalDuplicates;
		}
		const auto key = std::pair(row.peerId, row.messageId);
		const auto it = groupIndex.find(key);
		const auto index = (it == end(groupIndex))
			? groups.size()
			: it->second;
		if (it == end(groupIndex)) {
			groups.push_back(Grouped{ row.peerId, row.messageId });
			groupIndex.emplace(key, index);
		}
		auto &group = groups[index];
		group.rows.push_back(&row);
		if (group.caption.isEmpty() && !row.caption.empty()) {
			group.caption = QString::fromStdString(row.caption);
		}
	}

	auto html = QString();
	html.reserve(32 * 1024);
	html += uR"(<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Monitor report</title>
<style>
:root{--bg:#fafafa;--card:#fff;--ink:#18181b;--sub:#71717a;--line:#e4e4e7;--red:#dc2626;--soft:#f4f4f5}
*{box-sizing:border-box}
body{margin:0;background:var(--bg);color:var(--ink);font:15px/1.55 -apple-system,"Segoe UI",Roboto,system-ui,sans-serif}
main{max-width:860px;margin:0 auto;padding:40px 24px 80px}
h1{font-size:22px;font-weight:650;letter-spacing:-.01em;margin:0}
.meta{color:var(--sub);font-size:13px;margin:6px 0 0}
.stats{display:flex;gap:8px;flex-wrap:wrap;margin:20px 0 28px}
.stats span{background:var(--soft);border-radius:99px;padding:4px 12px;font-size:13px;color:var(--sub)}
.stats b{color:var(--ink);font-weight:600}
.group{background:var(--card);border:1px solid var(--line);border-radius:12px;padding:16px 18px;margin:0 0 14px}
.ghead{display:flex;align-items:baseline;gap:10px;flex-wrap:wrap}
.chat{font-weight:600}
.msg{color:var(--sub);font-size:13px}
.msg a{color:inherit;text-decoration:none}
.msg a:hover{text-decoration:underline}
.cap{margin:8px 0 0;color:var(--sub);font-size:14px}
.files{display:grid;grid-template-columns:repeat(auto-fill,minmax(150px,1fr));gap:10px;margin-top:12px}
.file{display:block;border:1px solid var(--line);border-radius:10px;overflow:hidden;text-decoration:none;color:inherit;background:var(--card);transition:border-color .15s}
.file:hover{border-color:#a1a1aa}
.thumb{width:100%;height:110px;object-fit:cover;display:block;background:var(--soft)}
.thumb.placeholder{display:flex;align-items:center;justify-content:center;color:var(--sub);font-size:12px}
.fmeta{padding:8px 10px}
.fname{font-size:13px;word-break:break-all}
.fsub{font-size:12px;color:var(--sub);margin-top:2px}
.badge{display:inline-block;border-radius:6px;padding:1px 7px;font-size:12px;font-weight:500}
.del{background:#fee2e2;color:var(--red)}
.dup{background:var(--soft);color:var(--sub)}
.fail{background:#fef2f2;color:var(--red);border:1px solid #fecaca}
.note{margin-top:12px;padding:10px 12px;border:1px dashed var(--line);border-radius:10px;color:var(--sub);font-size:13px}
.empty{padding:60px 0;text-align:center;color:var(--sub)}
</style></head><body><main>)"_q;

	const auto now = base::unixtime::now();
	html += u"<h1>Monitor</h1>"_q;
	html += u"<p class=\"meta\">%1 records &middot; updated %2</p>"_q
		.arg(page.rows.size())
		.arg(EscapeHtml(ReportTime(now)));
	html += u"<div class=\"stats\"><span><b>%1</b> done</span>"_q.arg(totalDone);
	html += u"<span class=\"badge del\" style=\"background:#fee2e2\"><b>%1</b> deleted</span>"_q.arg(totalDeleted);
	html += u"<span><b>%1</b> duplicates</span></div>"_q.arg(totalDuplicates);

	if (groups.empty()) {
		html += u"<p class=\"empty\">No downloads yet.</p>"_q;
	}

	for (const auto &group : groups) {
		auto chatName = u"chat %1"_q.arg(group.peerId);
		auto link = QString();
		if (session) {
			auto &data = session->data();
			const auto candidates = {
				peerFromChannel(ChannelId(group.peerId)),
				peerFromChat(ChatId(group.peerId)),
				peerFromUser(UserId(group.peerId)),
			};
			for (const auto &candidate : candidates) {
				if (const auto peer = data.peerLoaded(candidate)) {
					chatName = peer->name();
					if (peer->isChannel() || peer->isMegagroup()) {
						link = u"https://t.me/c/%1/%2"_q
							.arg(group.peerId)
							.arg(group.messageId);
					}
					break;
				}
			}
		}
		html += u"<section class=\"group\"><div class=\"ghead\">"_q;
		html += u"<span class=\"chat\">%1</span>"_q.arg(EscapeHtml(chatName));
		html += u"<span class=\"msg\">#%1"_q.arg(group.messageId);
		if (!link.isEmpty()) {
			html += u" &middot; <a href=\"%1\">open in chat</a>"_q
				.arg(link);
		}
		html += u"</span></div>"_q;
		if (!group.caption.isEmpty()) {
			html += u"<p class=\"cap\">%1</p>"_q
				.arg(EscapeHtml(group.caption));
		}
		for (const auto *row : group.rows) {
			const auto path = QString::fromStdString(row->filePath);
			const auto rel = IsUnderSaveRoot(path)
				? path.mid(root.size())
				: path;
			const auto name = rel.isEmpty()
				? QString()
				: QFileInfo(path).fileName();
			const auto isMarker = (row->status == int(MonitorFileStatus::skipped))
				&& row->filePath.empty();
			const auto isDuplicate = (row->status == int(MonitorFileStatus::skipped))
				&& !row->filePath.empty();
			if (isMarker) {
				// Deleted with nothing archived: a dashed note instead
				// of a file card.
				html += u"<p class=\"note\">%1</p>"_q.arg(EscapeHtml(
					QString::fromStdString(row->errorInfo)));
				continue;
			}
			html += u"<a class=\"file\" href=\"%1\">"_q
				.arg(EncodeUrlPath(rel));
			if (row->type == "photo"
				&& row->status == int(MonitorFileStatus::done)) {
				html += u"<img class=\"thumb\" loading=\"lazy\" src=\"%1\" alt=\"\">"_q
					.arg(EncodeUrlPath(rel));
			} else {
				html += u"<div class=\"thumb placeholder\">%1</div>"_q
					.arg(EscapeHtml(QString::fromStdString(row->type)));
			}
			html += u"<div class=\"fmeta\"><div class=\"fname\">%1</div>"_q
				.arg(EscapeHtml(name));
			html += u"<div class=\"fsub\">"_q;
			if (isDuplicate) {
				html += u"<span class=\"badge dup\">duplicate</span> "_q;
			}
			if (row->deletedDate > 0) {
				html += u"<span class=\"badge del\">del %1</span> "_q
					.arg(EscapeHtml(ReportTime(row->deletedDate)));
			}
			if (row->status == int(MonitorFileStatus::failed)) {
				html += u"<span class=\"badge fail\">failed</span> "_q;
			}
			if (row->status == int(MonitorFileStatus::pending)) {
				html += u"downloading "_q;
			}
			html += u"%1</div></div></a>"_q.arg(
				EscapeHtml(FormatBytes(row->fileSize)));
		}
		html += u"</section>"_q;
	}

	html += uR"(</main></body></html>)"_q;

	QDir().mkpath(root);
	auto file = QFile(root + u"MONITOR-REPORT.html"_q);
	if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		file.write(html.toUtf8());
		file.close();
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
