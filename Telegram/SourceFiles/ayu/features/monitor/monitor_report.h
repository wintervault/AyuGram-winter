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
// minute; the report lives in the save root and mirrors the recent
// archive state - deletion badges, replaced versions, duplicates -
// so the folder itself tells the story without opening the UI).
void ScheduleMonitorReport(ID userId);

} // namespace AyuFeatures::Monitor
