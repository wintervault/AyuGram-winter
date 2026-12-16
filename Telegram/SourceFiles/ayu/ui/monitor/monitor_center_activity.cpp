// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/ui/monitor/monitor_center_activity.h"

#include "ayu/data/ayu_database.h"
#include "ayu/data/entities.h"
#include "ayu/features/monitor/monitor_queue.h"
#include "ayu/features/monitor/monitor_report.h"
#include "ayu/ui/monitor/monitor_center.h"
#include "base/unixtime.h"
#include "base/unique_qptr.h"
#include "core/file_utilities.h"
#include "data/data_peer_id.h"
#include "data/data_session.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "styles/style_boxes.h"
#include "styles/style_menu_icons.h"
#include "styles/style_window.h"
#include "ui/painter.h"
#include "ui/style/style_core_scale.h"
#include "ui/widgets/popup_menu.h"
#include "window/window_session_controller.h"

#include <QDesktopServices>
#include <QFileInfo>
#include <QUrl>
#include <algorithm>
#include <map>
#include <set>

namespace MonitorCenter {
namespace {

constexpr auto kPageSize = 50;

// Handwritten pixel constants below are "design pixels" for a 13px font:
// font metrics (normalFont->height = 26 at 2x) are already scaled, so
// every constant goes through style::ConvertScale to match them.
[[nodiscard]] int RightMargin() {
	// The overlay scrollbar (style width 14 + deltax 5) is scaled already.
	return style::ConvertScale(19);
}
[[nodiscard]] int TilesHeight() {
	return st::semiboldFont->height
		+ style::ConvertScale(4)
		+ st::normalFont->height
		+ 2 * style::ConvertScale(12);
}
[[nodiscard]] int FiltersHeight() {
	return st::normalFont->height
		+ style::ConvertScale(10)
		+ 2 * style::ConvertScale(6);
}
[[nodiscard]] int ChipHeight() {
	return st::normalFont->height + style::ConvertScale(10);
}
[[nodiscard]] int GroupHeaderHeight() {
	return st::semiboldFont->height + style::ConvertScale(10);
}
[[nodiscard]] int VersionHeight() {
	return st::normalFont->height + style::ConvertScale(4);
}
[[nodiscard]] int GroupPad() {
	return style::ConvertScale(8);
}
[[nodiscard]] int BottomPad() {
	return style::ConvertScale(14);
}

constexpr auto kStatusDone = 0;
constexpr auto kStatusPending = 1;
constexpr auto kStatusFailed = 2;
constexpr auto kStatusDeleted = 3;

[[nodiscard]] QString TimeText(int unixtime) {
	const auto parsed = base::unixtime::parse(unixtime);
	return (parsed.date() == QDate::currentDate())
		? parsed.time().toString(u"HH:mm"_q)
		: parsed.date().toString(u"MM-dd HH:mm"_q);
}

[[nodiscard]] QString DateText(int unixtime) {
	return base::unixtime::parse(unixtime).date().toString(u"MM-dd HH:mm"_q);
}

[[nodiscard]] QString StatusText(const MonitorFile &file, int *color) {
	if (file.status == int(MonitorFileStatus::skipped)) {
		if (file.deletedDate > 0) {
			// A deleted duplicate still shows its deletion moment (and
			// markers carry the stamp from creation); the kind of the
			// row stays readable in its name/meta.
			*color = kStatusDeleted;
			return u"Del %1"_q.arg(TimeText(file.deletedDate));
		}
		// Bookkeeping rows: duplicates point at the first-seen file,
		// markers carry no file at all.
		*color = kStatusPending;
		return file.filePath.empty() ? u"Deleted"_q : u"Duplicate"_q;
	}
	if (file.deletedDate > 0) {
		// The deletion is the more important timestamp: the download
		// time lives on in the meta of the marker/duplicate rows only.
		*color = kStatusDeleted;
		return u"Del %1"_q.arg(TimeText(file.deletedDate));
	}
	if (file.status == int(MonitorFileStatus::done)) {
		*color = kStatusDone;
		return TimeText(file.downloadedDate);
	} else if (file.status == int(MonitorFileStatus::failed)) {
		*color = kStatusFailed;
		return u"Failed"_q;
	}
	*color = kStatusPending;
	return u"Pending"_q;
}

} // namespace

ActivityView::ActivityView(
	QWidget *parent,
	not_null<Window::SessionController*> controller,
	Fn<void()> scrollToTop)
: Ui::RpWidget(parent)
, _controller(controller)
, _scrollToTop(std::move(scrollToTop)) {
	_typeOptions = { u"All"_q };
	const auto names = {
		u"Photo"_q,
		u"Video"_q,
		u"Voice"_q,
		u"Audio"_q,
		u"Video note"_q,
		u"GIF"_q,
		u"Document"_q,
	};
	const auto types = {
		std::string("photo"),
		std::string("video"),
		std::string("voice"),
		std::string("audio"),
		std::string("video_note"),
		std::string("gif"),
		std::string("document"),
	};
	auto nameIt = names.begin();
	for (const auto &type : types) {
		_typeNames.push_back(QString::fromStdString(type));
		_typeOptions.push_back(*nameIt);
		++nameIt;
	}
	_statusOptions = {
		u"All"_q,
		u"Downloading"_q,
		u"Done"_q,
		u"Failed"_q,
		u"Replaced"_q,
		u"Deleted"_q,
		u"Duplicate"_q,
	};
	// loadPage reads this; the full list arrives in refreshStats().
	_targetOptions.emplace_back(0, u"All targets"_q);

	loadPage();

	setMouseTracking(true);
	installEventFilter(this);

	// Live overlay: repaint on queue changes, refresh rows that just
	// finished (their DB status moved on since the page was loaded).
	_statsFlushTimer.setSingleShot(true);
	connect(&_statsFlushTimer, &QTimer::timeout, [=] {
		flushFinishedPending();
	});

	AyuFeatures::Monitor::QueueChanged(
	) | rpl::on_next([=] {
		const auto snap = AyuFeatures::Monitor::SnapshotQueue();
		const auto current = std::set<QString>(
			snap.activePaths.begin(),
			snap.activePaths.end());
		auto finished = std::vector<QString>();
		for (const auto &path : _lastActivePaths) {
			if (!current.contains(path)) {
				finished.push_back(path);
			}
		}
		_lastActivePaths = current;
		if (!finished.empty()) {
			// Throttle the DB-heavy flush (row refresh + aggregate
			// stats): terminal states arrive faster than the queries
			// should run during download storms.
			_pendingFinished.insert(
				_pendingFinished.end(),
				finished.begin(),
				finished.end());
			if (!_statsFlushTimer.isActive()) {
				_statsFlushTimer.start(250);
			}
		}
		// Keep unconditional: the queue tile reads fresh counts here
		// (enqueue/drain change them without touching activePaths), and
		// update() itself is cheap - the paint is the expensive part.
		update();
	}, lifetime());
}

void ActivityView::flushFinishedPending() {
	if (_pendingFinished.empty()) {
		return;
	}
	refreshFinishedRows(_pendingFinished);
	_pendingFinished.clear();
	refreshStats();
	update();
}

void ActivityView::refreshStats() {
	const auto session = &_controller->session();
	const auto userId = session->userId().bare & PeerId::kChatTypeMask;
	const auto now = base::unixtime::now();
	const auto dayStart = int(QDateTime(
		base::unixtime::parse(now).date(),
		QTime(0, 0)).toSecsSinceEpoch());
	const auto stats = AyuDatabase::Monitor::getGlobalStats(userId, dayStart);

	_todayTile = u"+%1 · %2"_q
		.arg(stats.todayCount)
		.arg(MonitorFormatBytes(stats.todayBytes));
	_totalTile = u"%1 · %2"_q
		.arg(stats.totalCount)
		.arg(MonitorFormatBytes(stats.totalBytes));
	_failedTile = (stats.failedCount > 0)
		? QString::number(stats.failedCount)
		: u"–"_q;
	_failedCount = stats.failedCount;
	_deletedTile = (stats.deletedCount > 0)
		? QString::number(stats.deletedCount)
		: u"–"_q;
	_deletedCount = stats.deletedCount;

	// Target filter options: all monitored targets plus any target that
	// has downloads. Keep the current selection if it survives rebuild.
	const auto selected = (_targetFilter >= 0
		&& _targetFilter < int(_targetOptions.size()))
		? _targetOptions[_targetFilter].first
		: 0;
	auto seen = std::map<long long, QString>();
	for (const auto &target : AyuDatabase::Monitor::getAllMonitorTargets(userId)) {
		seen.emplace(target.peerId, MonitorPeerName(_controller, target.peerId));
	}
	for (const auto &targetStats : AyuDatabase::Monitor::getTargetStats(userId)) {
		seen.emplace(targetStats.peerId, MonitorPeerName(_controller, targetStats.peerId));
	}
	_targetOptions.clear();
	_targetOptions.emplace_back(0, u"All targets"_q);
	_targetFilter = 0;
	for (const auto &[peerId, name] : seen) {
		_targetOptions.emplace_back(peerId, name);
		if (peerId == selected) {
			_targetFilter = int(_targetOptions.size()) - 1;
		}
	}
	update();
	// A selected target that vanished from both lists (removed and
	// without download records) silently resets the filter chip, but
	// the loaded groups still match the old filter: reload them.
	if (selected != 0 && _targetFilter == 0) {
		_groups.clear();
		_groupedMessages.clear();
		_oldestFakeId = 0;
		_endReached = false;
		loadPage();
		_scrollToTop();
	}
}

void ActivityView::loadPage() {
	if (_loading || _endReached) {
		return;
	}
	_loading = true;
	const auto session = &_controller->session();
	const auto userId = session->userId().bare & PeerId::kChatTypeMask;

	auto filter = MonitorFileFilter();
	filter.peerId = _targetOptions[_targetFilter].first;
	filter.type = (_typeFilter > 0)
		? _typeNames[_typeFilter - 1].toStdString()
		: std::string();
	switch (_statusFilter) {
	case 1: filter.status = int(MonitorFileStatus::pending); break;
	case 2: filter.status = int(MonitorFileStatus::done); break;
	case 3: filter.status = int(MonitorFileStatus::failed); break;
	case 4: filter.minVersion = 2; break;
	case 5: filter.deletedOnly = true; break;
	case 6: filter.duplicateOnly = true; break;
	default: break;
	}

	const auto page = AyuDatabase::Monitor::getMonitorFilesPage(
		userId,
		filter,
		_oldestFakeId,
		kPageSize);
	_endReached = page.endReached;
	_oldestFakeId = page.nextFakeId;
	if (!page.rows.empty()) {
		// Merge rows into groups by (peerId, messageId), loading the
		// full version list of every message (index-backed query).
		auto current = std::optional<Group>();
		for (const auto &row : page.rows) {
			const auto key = std::pair(row.peerId, row.messageId);
			if (_groupedMessages.contains(key)) {
				// This message was already grouped on an earlier page.
				continue;
			}
			if (current.has_value()
				&& current->peerId == row.peerId
				&& current->messageId == row.messageId) {
				// Versions are already complete from the first row.
				continue;
			}
			if (current.has_value()) {
				_groups.push_back(std::move(*current));
			}
			auto group = Group();
			group.peerId = row.peerId;
			group.messageId = row.messageId;
			_groupedMessages.insert(key);
			const auto versions = AyuDatabase::Monitor::getMonitorVersions(
				userId,
				row.peerId,
				row.messageId);
			auto maxRealVersion = 0;
			for (const auto &version : versions) {
				const auto isMarker = (version.status == int(MonitorFileStatus::skipped))
					&& version.filePath.empty();
				const auto isDuplicate = (version.status == int(MonitorFileStatus::skipped))
					&& !version.filePath.empty();
				auto line = VersionRow();
				line.fakeId = version.fakeId;
				line.path = QString::fromStdString(version.filePath);
				line.name = isMarker
					? u"(media not archived)"_q
					: QFileInfo(line.path).fileName();
				if (isMarker || isDuplicate) {
					// The stored errorInfo is the human-readable note
					// ("duplicate of #A" / "not archived: oversize").
					line.meta = QString::fromStdString(version.errorInfo);
				} else {
					line.meta = u"v%1 · %2"_q
						.arg(version.version)
						.arg(MonitorFormatBytes(version.fileSize));
					maxRealVersion = std::max(maxRealVersion, version.version);
				}
				line.done = (version.status == int(MonitorFileStatus::done))
					|| (isDuplicate && QFileInfo::exists(line.path));
				line.status = StatusText(version, &line.statusColor);
				line.deletedDate = version.deletedDate;
				line.duplicate = isDuplicate;
				line.marker = isMarker;
				if (!version.caption.empty() && group.caption.isEmpty()) {
					group.caption = QString::fromStdString(version.caption);
				}
				group.rows.push_back(std::move(line));
			}
			// In a multi-version group every archived version below the
			// latest is the one that disappeared from the chat - the
			// whole point of the archive. Label it with what replaced
			// it; deletion timestamps win over the replaced note.
			for (auto i = 0; i < int(group.rows.size()); ++i) {
				const auto &version = versions[i];
				const auto replacedOut = (maxRealVersion > 1)
					&& (version.version < maxRealVersion)
					&& !group.rows[i].marker
					&& !group.rows[i].duplicate;
				if (replacedOut && group.rows[i].deletedDate == 0) {
					group.rows[i].superseded = true;
					group.rows[i].status = u"Replaced by v%1"_q
						.arg(version.version + 1);
					group.rows[i].statusColor = kStatusPending;
				}
			}
			group.maxRealVersion = maxRealVersion;
			group.header = MonitorPeerName(_controller, row.peerId)
				+ u"  ·  #%1"_q.arg(row.messageId);
			current = std::move(group);
		}
		if (current.has_value()) {
			_groups.push_back(std::move(*current));
		}
	}
	if (_statusFilter == 5) {
		// Deleted view: the interesting order is by deletion time, not
		// by download time. In-memory reorder of the loaded groups
		// (pagination stays insert-ordered across pages).
		const auto latestDeletion = [](const Group &group) {
			auto latest = 0;
			for (const auto &row : group.rows) {
				latest = std::max(latest, row.deletedDate);
			}
			return latest;
		};
		std::stable_sort(
			_groups.begin(),
			_groups.end(),
			[&](const Group &a, const Group &b) {
				return latestDeletion(a) > latestDeletion(b);
			});
	}
	resizeToWidth(width());
	update();
	_loading = false;
}

void ActivityView::refreshFinishedRows(
		const std::vector<QString> &finished) {
	const auto session = &_controller->session();
	const auto userId = session->userId().bare & PeerId::kChatTypeMask;
	for (auto &group : _groups) {
		for (auto &row : group.rows) {
			if (std::find(finished.begin(), finished.end(), row.path)
				== finished.end()) {
				continue;
			}
			const auto fresh = AyuDatabase::Monitor::getMonitorFileById(
				userId,
				row.fakeId);
			if (!fresh.has_value()) {
				continue;
			}
			// The DB path may have moved into the (DEL) tree while the
			// task was running; follow it here too. The deletion stamp
			// may have landed in the same window.
			row.path = QString::fromStdString(fresh->filePath);
			row.deletedDate = fresh->deletedDate;
			row.done = (fresh->status == int(MonitorFileStatus::done))
				|| (row.duplicate && QFileInfo::exists(row.path));
			row.status = StatusText(*fresh, &row.statusColor);
			if (row.duplicate || row.marker) {
				// meta keeps the human note ("duplicate of #A" / the
				// marker reason) - the DB text did not change here.
				continue;
			}
			row.meta = u"v%1 · %2"_q
				.arg(fresh->version)
				.arg(MonitorFormatBytes(fresh->fileSize));
			// The message may have been edited into a newer version
			// while this download was running: derive the replaced-out
			// state from the DB instead of trusting the stale flag.
			const auto latest = AyuDatabase::Monitor::getLatestFileVersion(
				userId,
				fresh->peerId,
				fresh->messageId);
			if (latest.has_value() && *latest > group.maxRealVersion) {
				group.maxRealVersion = *latest;
			}
			if (latest.has_value()
				&& *latest > fresh->version
				&& fresh->deletedDate == 0) {
				row.superseded = true;
				row.status = u"Replaced by v%1"_q.arg(fresh->version + 1);
				row.statusColor = kStatusPending;
			}
		}
	}
}

void ActivityView::checkLoadMore(int scrollTop, int viewportHeight) {
	if (!_loading
		&& !_endReached
		&& scrollTop + viewportHeight
			> _contentHeight - style::ConvertScale(400)) {
		loadPage();
	}
}

int ActivityView::resizeGetHeight(int newWidth) {
	auto y = TilesHeight() + FiltersHeight();
	for (auto &group : _groups) {
		group.top = y;
		group.captionHeight = group.caption.isEmpty()
			? 0
			: VersionHeight();
		group.height = GroupHeaderHeight()
			+ group.captionHeight
			+ int(group.rows.size()) * VersionHeight()
			+ GroupPad();
		y += group.height;
	}
	_contentHeight = y + BottomPad()
		+ (_endReached ? 0 : GroupHeaderHeight());
	return _contentHeight;
}

void ActivityView::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	const auto w = width();

	// Tiles row.
	const auto tileWidth = w / 5;
	const auto captions = {
		u"Active / Queue"_q,
		u"Today"_q,
		u"Total"_q,
		u"Failed"_q,
		u"Deleted"_q,
	};
	const auto snap = AyuFeatures::Monitor::SnapshotQueue();
	const auto activeTile = u"%1 / %2 · queue %3"_q
		.arg(snap.active)
		.arg(AyuFeatures::Monitor::kMaxConcurrent)
		.arg(snap.queued);
	const auto values = {
		activeTile,
		_todayTile,
		_totalTile,
		_failedTile,
		_deletedTile,
	};
	const auto activePaths = std::set<QString>(
		snap.activePaths.begin(),
		snap.activePaths.end());
	auto captionIt = captions.begin();
	auto valueIt = values.begin();
	const auto valueH = st::semiboldFont->height;
	const auto captionH = st::normalFont->height;
	const auto tileGap = style::ConvertScale(4);
	const auto tileTop = (TilesHeight() - valueH - tileGap - captionH) / 2;
	const auto tileBlock = valueH + tileGap + captionH;
	for (auto i = 0; i != 5; ++i, ++captionIt, ++valueIt) {
		const auto left = i * tileWidth;
		p.setFont(st::semiboldFont);
		if (i == 0 && snap.active > 0) {
			p.setPen(st::windowActiveTextFg);
		} else {
			p.setPen(st::windowFg);
		}
		p.drawText(
			QRect(left, tileTop, tileWidth, valueH),
			style::al_top | style::al_center,
			*valueIt);
		p.setFont(st::normalFont);
		p.setPen(st::windowSubTextFg);
		p.drawText(
			QRect(
				left,
				tileTop + valueH + tileGap,
				tileWidth,
				captionH),
			style::al_top | style::al_center,
			*captionIt);
		if (i > 0) {
			p.fillRect(
				left,
				tileTop + style::ConvertScale(2),
				1,
				tileBlock - 2 * style::ConvertScale(2),
				st::shadowFg);
		}
	}
	p.fillRect(0, TilesHeight() - 1, w, 1, st::shadowFg);

	// Filter chips.
	const auto chips = std::vector<QString>{
		u"Target: "_q + _targetOptions[_targetFilter].second,
		u"Type: "_q + _typeOptions[_typeFilter],
		u"Status: "_q + _statusOptions[_statusFilter],
	};
	const auto metrics = QFontMetrics(st::normalFont);
	const auto chipY = TilesHeight() + (FiltersHeight() - ChipHeight()) / 2;
	auto chipLeft = style::ConvertScale(8);
	for (const auto &chip : chips) {
		const auto chipWidth = metrics.horizontalAdvance(chip)
			+ style::ConvertScale(24);
		{
			const auto hq = PainterHighQualityEnabler(p);
			p.setPen(Qt::NoPen);
			p.setBrush(st::windowBgOver);
			p.drawRoundedRect(
				chipLeft,
				chipY,
				chipWidth,
				ChipHeight(),
				style::ConvertScale(8),
				style::ConvertScale(8));
		}
		p.setPen(st::windowFg);
		p.drawText(
			QRect(chipLeft, chipY, chipWidth, ChipHeight()),
			style::al_center,
			chip);
		chipLeft += chipWidth + style::ConvertScale(10);
	}
	p.fillRect(0, TilesHeight() + FiltersHeight() - 1, w, 1, st::shadowFg);
	// Destructive "Clear history" action: a self-contained pill in the
	// filter row, right-aligned, with a hover highlight (the whole list
	// is painted, so there is no dedicated button widget).
	const auto clearText = u"Clear history"_q;
	const auto clearTextWidth = metrics.horizontalAdvance(clearText);
	const auto clearPad = style::ConvertScale(10);
	_clearRect = QRect(
		w - RightMargin() - clearTextWidth - 2 * clearPad,
		chipY,
		clearTextWidth + 2 * clearPad,
		ChipHeight());
	// Live-cursor hover (same pattern as the remove action): rederived
	// on every repaint, so scroll exposures and full repaints after
	// overlay dismissal always agree with the real cursor position.
	_clearHovered = _clearRect.contains(mapFromGlobal(QCursor::pos()));
	if (_clearHovered) {
		const auto hq = PainterHighQualityEnabler(p);
		p.setPen(Qt::NoPen);
		p.setBrush(st::boxTextFgError);
		p.setOpacity(0.1);
		p.drawRoundedRect(
			_clearRect,
			style::ConvertScale(5),
			style::ConvertScale(5));
		p.setOpacity(1.0);
	}
	p.setFont(st::normalFont);
	p.setPen(st::boxTextFgError);
	p.drawText(_clearRect, style::al_center, clearText);

	// "Refresh" pill, to the left of the destructive one: force-reloads
	// tiles and the feed (neutral color, hover in a soft accent).
	const auto refreshText = u"Refresh"_q;
	const auto refreshTextWidth = metrics.horizontalAdvance(refreshText);
	const auto refreshPad = style::ConvertScale(10);
	_refreshRect = QRect(
		_clearRect.x()
			- style::ConvertScale(10)
			- refreshTextWidth
			- 2 * refreshPad,
		chipY,
		refreshTextWidth + 2 * refreshPad,
		ChipHeight());
	_refreshHovered = _refreshRect.contains(mapFromGlobal(QCursor::pos()));
	if (_refreshHovered) {
		const auto hq = PainterHighQualityEnabler(p);
		p.setPen(Qt::NoPen);
		p.setBrush(st::windowBgOver);
		p.drawRoundedRect(
			_refreshRect,
			style::ConvertScale(5),
			style::ConvertScale(5));
	}
	p.setFont(st::normalFont);
	p.setPen(_refreshHovered ? st::windowFg : st::windowSubTextFg);
	p.drawText(_refreshRect, style::al_center, refreshText);

	// Groups.
	const auto listTop = TilesHeight() + FiltersHeight();
	auto y = listTop;
	if (_groups.empty()) {
		p.setFont(st::normalFont);
		p.setPen(st::windowSubTextFg);
		p.drawText(
			QRect(0, y, w, height() - y),
			style::al_center,
			_loading ? u"Loading..."_q : u"No downloads yet"_q);
		return;
	}
	const auto versionMetrics = QFontMetrics(st::normalFont);
	const auto listLeft = style::ConvertScale(8);
	for (const auto &group : _groups) {
		p.setFont(st::semiboldFont);
		p.setPen(st::windowFg);
		p.drawText(
			listLeft,
			group.top + GroupHeaderHeight() / 2 + st::semiboldFont->height / 2
				- st::semiboldFont->descent,
			group.header);
		if (group.maxRealVersion > 1) {
			// The archive exists because something disappeared: state
			// how many times the media was replaced up front.
			p.setFont(st::normalFont);
			p.setPen(st::windowSubTextFg);
			const auto chain = u"replaced %1×"_q
				.arg(group.maxRealVersion - 1);
			p.drawText(
				w - RightMargin() - versionMetrics.horizontalAdvance(chain),
				group.top + GroupHeaderHeight() / 2 + st::normalFont->height / 2
					- st::normalFont->descent,
				chain);
		}

		auto rowY = group.top + GroupHeaderHeight();
		if (group.captionHeight > 0) {
			// Deletion context kept next to the rows it belongs to.
			p.setFont(st::normalFont);
			p.setPen(st::windowSubTextFg);
			const auto captionWidth = w - listLeft - RightMargin();
			const auto elidedCaption = versionMetrics
				.elidedText(group.caption, Qt::ElideRight, captionWidth);
			p.drawText(
				listLeft,
				rowY + VersionHeight() / 2 + st::normalFont->height / 2
					- st::normalFont->descent,
				elidedCaption);
			rowY += group.captionHeight;
		}
		for (const auto &row : group.rows) {
			const auto downloading = !row.marker
				&& !row.duplicate
				&& activePaths.contains(row.path);
			const auto status = downloading ? u"Downloading"_q : row.status;
			const auto statusColor = downloading
				? int(kStatusPending)
				: row.statusColor;
			const auto dotColor = (statusColor == kStatusDone)
				? st::windowActiveTextFg
				: (statusColor == kStatusFailed || statusColor == kStatusDeleted)
				? st::boxTextFgError
				: st::windowSubTextFg;
			p.setPen(Qt::NoPen);
			p.setBrush(dotColor);
			p.drawEllipse(
				style::ConvertScale(12),
				rowY + (VersionHeight() - style::ConvertScale(3)) / 2,
				style::ConvertScale(3),
				style::ConvertScale(3));

			p.setFont(st::normalFont);
			const auto meta = row.meta + (downloading ? u" ·  +1"_q : QString());
			const auto statusWidth = versionMetrics.horizontalAdvance(status);
			const auto metaWidth = versionMetrics.horizontalAdvance(meta);
			p.setPen(st::windowFg);
			const auto nameLeft = style::ConvertScale(20);
			const auto textGap = style::ConvertScale(6);
			const auto nameWidth = w - nameLeft - RightMargin()
				- statusWidth - textGap - metaWidth - textGap;
			const auto elidedName = (versionMetrics.horizontalAdvance(row.name) > nameWidth)
				? versionMetrics.elidedText(row.name, Qt::ElideMiddle, nameWidth)
				: row.name;
			p.drawText(
				nameLeft,
				rowY + VersionHeight() / 2 + st::normalFont->height / 2
					- st::normalFont->descent,
				elidedName);
			p.setPen(st::windowSubTextFg);
			p.drawText(
				w - RightMargin() - statusWidth - textGap - metaWidth,
				rowY + VersionHeight() / 2 + st::normalFont->height / 2
					- st::normalFont->descent,
				meta);
			p.setPen(downloading
				? st::windowActiveTextFg
				: (statusColor == kStatusDeleted)
				? st::boxTextFgError
				: p.pen());
			p.drawText(
				w - RightMargin() - statusWidth,
				rowY + VersionHeight() / 2 + st::normalFont->height / 2
					- st::normalFont->descent,
				status);
			rowY += VersionHeight();
		}

		p.fillRect(
			listLeft,
			group.top + group.height - GroupPad() / 2 - 1,
			w - listLeft - RightMargin(),
			1,
			st::shadowFg);
		y = group.top + group.height;
	}

	if (!_endReached) {
		p.setFont(st::normalFont);
		p.setPen(st::windowSubTextFg);
		p.drawText(
			QRect(0, y, w, GroupHeaderHeight()),
			style::al_center,
			u"Loading more..."_q);
	}
}

std::optional<std::pair<int, int>> ActivityView::hitVersionRow(QPoint pos) const {
	if (pos.y() < TilesHeight() + FiltersHeight()) {
		return std::nullopt;
	}
	for (auto g = 0; g != int(_groups.size()); ++g) {
		const auto &group = _groups[g];
		if (pos.y() < group.top) {
			continue;
		}
		if (pos.y() >= group.top + group.height) {
			continue;
		}
		const auto inHeader = pos.y() - group.top < GroupHeaderHeight();
		if (inHeader) {
			// The header is the shortcut for the lost version.
			return std::make_pair(g, -1);
		}
		const auto raw = pos.y() - group.top - GroupHeaderHeight()
			- group.captionHeight;
		if (raw < 0) {
			// The click landed on the caption context line.
			return std::nullopt;
		}
		const auto index = raw / VersionHeight();
		if (index < int(group.rows.size())) {
			return std::make_pair(g, index);
		}
		return std::nullopt;
	}
	return std::nullopt;
}

void ActivityView::showFileMenu(
		QPoint globalPos,
		const VersionRow &row,
		const Group &group) {
	_menu = base::make_unique_q<Ui::PopupMenu>(
		this,
		st::popupMenuWithIcons);
	if (row.done && QFileInfo::exists(row.path)) {
		_menu->addAction(u"Open"_q, [=] {
			QDesktopServices::openUrl(QUrl::fromLocalFile(row.path));
		});
		_menu->addAction(
			tr::lng_context_show_in_folder(tr::now),
			[=] {
				File::ShowInFolder(row.path);
			});
	}
	// Jump to the message position in the chat: the id anchor still
	// fetches the surrounding history even after the message itself
	// is gone, which answers "what was the context".
	const auto controller = _controller;
	const auto barePeerId = group.peerId;
	const auto msgId = MsgId(group.messageId);
	_menu->addAction(u"Show in chat"_q, [=] {
		auto &data = controller->session().data();
		// Monitor stores the bare peer id without the chat type shift.
		const auto candidates = {
			peerFromChannel(ChannelId(barePeerId)),
			peerFromChat(ChatId(barePeerId)),
			peerFromUser(UserId(barePeerId)),
		};
		for (const auto &candidate : candidates) {
			if (data.peerLoaded(candidate)) {
				controller->showPeerHistory(
					candidate,
					Window::SectionShow::Way::Forward,
					msgId);
				return;
			}
		}
	}, &st::menuIconShowInChat);
	_menu->popup(globalPos);
}

void ActivityView::showFilterMenu(int chipIndex, QPoint globalPos) {
	_menu = base::make_unique_q<Ui::PopupMenu>(
		this,
		st::popupMenuWithIcons);
	auto &menu = _menu;
	const auto select = [=, this](int index) {
		if (chipIndex == 0) {
			_targetFilter = index;
		} else if (chipIndex == 1) {
			_typeFilter = index;
		} else {
			_statusFilter = index;
		}
		_groups.clear();
		_groupedMessages.clear();
		_oldestFakeId = 0;
		_endReached = false;
		loadPage();
		// Filter changes swap the content in place: return to the top
		// so the tiles and filter row stay visible.
		_scrollToTop();
	};
	if (chipIndex == 0) {
		for (auto i = 0; i != int(_targetOptions.size()); ++i) {
			const auto peerId = _targetOptions[i].first;
			menu->addAction(_targetOptions[i].second, [this, select, peerId] {
				// The options list may have been rebuilt while the
				// menu was open: relocate by peer id, not by index.
				auto index = 0;
				for (auto j = 0; j != int(_targetOptions.size()); ++j) {
					if (_targetOptions[j].first == peerId) {
						index = j;
						break;
					}
				}
				select(index);
			});
		}
	} else {
		const auto &options = (chipIndex == 1) ? _typeOptions : _statusOptions;
		for (auto i = 0; i != int(options.size()); ++i) {
			const auto index = i;
			menu->addAction(options[i], [=] {
				select(index);
			});
		}
	}
	menu->popup(globalPos);
}

void ActivityView::mouseMoveEvent(QMouseEvent *e) {
	const auto overClear = _clearRect.contains(e->pos());
	const auto overRefresh = _refreshRect.contains(e->pos());
	if ((overClear != _clearHovered) || (overRefresh != _refreshHovered)) {
		// Full repaint: a cached-rect partial update can miss the new
		// pill position after a resize.
		_clearHovered = overClear;
		_refreshHovered = overRefresh;
		update();
	}
	setCursor((overClear || overRefresh)
		? style::cur_pointer
		: style::cur_default);
	Ui::RpWidget::mouseMoveEvent(e);
}

bool ActivityView::eventFilter(QObject *obj, QEvent *e) {
	if (obj == this
		&& (e->type() == QEvent::Leave || e->type() == QEvent::Enter)) {
		// Enter fires when a covering overlay (the confirm card) is
		// dismissed with the cursor over the pill; rederive then.
		update();
	}
	return Ui::RpWidget::eventFilter(obj, e);
}

void ActivityView::resetHistory() {
	_groups.clear();
	_groupedMessages.clear();
	_oldestFakeId = 0;
	_endReached = false;
	refreshStats();
	loadPage();
}

void ActivityView::clearHistory() {
	const auto session = &_controller->session();
	const auto userId = session->userId().bare & PeerId::kChatTypeMask;
	// Guard against view destruction before the callback runs.
	const auto guard = QPointer<ActivityView>(this);
	ConfirmOverlay::Show(
		window(),
		u"Clear history?"_q,
		u"All download records will be removed from the list.\n\nFiles on disk and the event log are not affected."_q,
		u"Clear"_q,
		[=] {
			AyuDatabase::Monitor::clearMonitorFiles(userId);
			// Keep MONITOR-REPORT.html in step with the cleared list.
			AyuFeatures::Monitor::ScheduleMonitorReport(userId);
			if (guard) {
				guard->resetHistory();
			}
		});
}

void ActivityView::mousePressEvent(QMouseEvent *e) {
	const auto pos = e->pos();
	const auto globalPos = e->globalPos();
	const auto chipY = TilesHeight() + (FiltersHeight() - ChipHeight()) / 2;
	if (pos.y() < TilesHeight()) {
		// The failed/deleted tiles filter the list to their entries.
		const auto tileWidth = width() / 5;
		const auto applyStatus = [=](int status) {
			_statusFilter = status;
			_groups.clear();
			_groupedMessages.clear();
			_oldestFakeId = 0;
			_endReached = false;
			loadPage();
			_scrollToTop();
		};
		if (_failedCount > 0 && pos.x() >= tileWidth * 3 && pos.x() < tileWidth * 4) {
			applyStatus(3);
		} else if (_deletedCount > 0 && pos.x() >= tileWidth * 4) {
			applyStatus(5);
		}
		return;
	}
	if (pos.y() >= chipY && pos.y() < chipY + ChipHeight()) {
		// Pills are painted above the chips, so hit-test them first
		// (draw order and hit order must agree, even when they overlap
		// at narrow widths).
		if (_clearRect.contains(pos)) {
			clearHistory();
			return;
		}
		if (_refreshRect.contains(pos)) {
			// Manual refresh: reload tiles and the feed from scratch.
			resetHistory();
			_scrollToTop();
			return;
		}
		const auto metrics = QFontMetrics(st::normalFont);
		const auto chips = std::vector<QString>{
			u"Target: "_q + _targetOptions[_targetFilter].second,
			u"Type: "_q + _typeOptions[_typeFilter],
			u"Status: "_q + _statusOptions[_statusFilter],
		};
		auto chipLeft = style::ConvertScale(8);
		for (auto i = 0; i != int(chips.size()); ++i) {
			const auto width = metrics.horizontalAdvance(chips[i])
				+ style::ConvertScale(24);
			if (pos.x() >= chipLeft && pos.x() < chipLeft + width) {
				showFilterMenu(i, globalPos);
				return;
			}
			chipLeft += width + style::ConvertScale(10);
		}
		return;
	}
	const auto hit = hitVersionRow(pos);
	if (!hit.has_value()) {
		return;
	}
	const auto [groupIndex, rowIndex] = *hit;
	const auto &group = _groups[groupIndex];
	if (rowIndex < 0) {
		// Group header (left click only): open the OLDEST archived
		// version - the one that disappeared from the chat is the
		// whole point of the archive. Falls back to the first-seen
		// file via a duplicate row in duplicate-only groups.
		if (e->button() != Qt::LeftButton) {
			return;
		}
		const auto openRow = [](const VersionRow &row) {
			QDesktopServices::openUrl(QUrl::fromLocalFile(row.path));
		};
		for (const auto &row : group.rows) {
			if (!row.marker
				&& !row.duplicate
				&& row.done
				&& QFileInfo::exists(row.path)) {
				openRow(row);
				return;
			}
		}
		for (const auto &row : group.rows) {
			if (row.duplicate
				&& QFileInfo::exists(row.path)) {
				openRow(row);
				return;
			}
		}
		return;
	}
	showFileMenu(globalPos, group.rows[rowIndex], group);
}

} // namespace MonitorCenter
