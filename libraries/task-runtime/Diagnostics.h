#pragma once

class QObject;

namespace cybertasks {
// Off by default. CYBER_TASK_REPORT_DIR enables one bounded snapshot after
// CYBER_TASK_REPORT_DELAY_MS (default 60 seconds). Never starts a sampling thread.
void scheduleDiagnosticReport(QObject& owner);
}  // namespace cybertasks
