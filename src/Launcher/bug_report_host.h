#pragma once
#include <functional>
#include <string>
#include "src/bug_report.h"
#include "ui/report_screen.h"

// What the Report a Bug screen (ui/report_screen.h) needs from band3: its logs
// folder, what to say about the setup, the details to take out, and the GitHub
// form in the browser with the zip in its folder.

namespace band3::launcher {

// `where`: what it's reported from, as the issue says it ("launcher")
ui::ReportHost MakeReportHost(bug_report::Opened from, std::string where, std::function<void()> back,
                              std::function<std::string()> back_label);

}
