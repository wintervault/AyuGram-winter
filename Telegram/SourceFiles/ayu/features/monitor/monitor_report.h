// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ayu/data/entities.h"

namespace AyuFeatures::Monitor {

// Ask for a MONITOR-REPORT.html rewrite (throttled to one write per
// minute; the report lives in the save root and mirrors the full
// archive state - deletion badges, replaced versions, duplicates,
// senders - in 2500-message data chunks so older rows stay searchable
// instead of disappearing behind a fixed query window).
void ScheduleMonitorReport(ID userId);

} // namespace AyuFeatures::Monitor
