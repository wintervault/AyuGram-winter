// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include <QString>

namespace AyuFeatures::Monitor {

// Static report chrome (CSS, shell markup, and the data-driven viewer JS).
// The changing report data lives in MONITOR-REPORT-data next to the HTML.
[[nodiscard]] const QString &ReportShellHtml();

} // namespace AyuFeatures::Monitor
