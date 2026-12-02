#pragma once

#include <string>

namespace BatchCommandLog {

// Run a batch command (JSON with "actions") on a PDF and write a readable log of its progress:
// one line per action / step the SDK reports, followed by a per-action summary.
// The log is written to the console and to log_path.
void Run(const std::wstring& open_path,     // source PDF document
         const std::wstring& save_path,     // output PDF document
         const std::wstring& command_path,  // batch command JSON (e.g. make-accessible.json)
         const std::wstring& log_path       // output log file
);

}  // namespace BatchCommandLog
