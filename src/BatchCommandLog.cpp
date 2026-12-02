////////////////////////////////////////////////////////////////////////////////////////////////////
// BatchCommandLog.cpp
// Copyright (c) 2026 Pdfix. All Rights Reserved.
////////////////////////////////////////////////////////////////////////////////////////////////////

// Example how to log the progress of a batch command (PsCommand).
//
// While PsCommand::Run() executes the actions of a batch, the SDK updates the document's
// progress control: it sets the text to the title of the running action (and to details of
// long running steps) and emits kEventProgressDidChange. PDFix Desktop shows the same text in its
// status bar. This example writes it to a log instead:
//
//   [00:00.000] [  0%] Delete Annotations (TrapNet, PrinterMark)
//   [00:00.000] [  3%] Fix Parent Tree (Initial repair)
//   [00:00.000] [  5%] AutoTag (Preflight, Preserve Existing Tags)
//   ...
//
// After the run, PsCommand::SaveOutputToStream() returns a JSON with the result (status and
// report of changes) of every action, which is appended to the log as a summary:
//
//   Summary:
//     [OK]     Artifact Untagged Content (page_objects: 71)
//     [OK]     Fix Fonts (fonts: 4)
//     ...
//
// Note: the live log writes a line when the progress text changes, so consecutive actions with
// the same title show as one line there. The summary lists every action.

#include "pdfixsdksamples/BatchCommandLog.h"

#include <boost/property_tree/json_parser.hpp>
#include <boost/property_tree/ptree.hpp>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include "Pdfix.h"
#include "pdfixsdksamples/PdfixEngine.h"

using namespace PDFixSDK;

extern std::string ToUtf8(const std::wstring& wstr);

namespace BatchCommandLog {

// Writes every line to the console and to the log file.
class Log {
 public:
  explicit Log(const std::wstring& path) : m_file(ToUtf8(path)) {
    if (!m_file) {
      throw std::runtime_error("Unable to create log file: " + ToUtf8(path));
    }
  }
  void Write(const std::string& line) {
    std::cout << line << std::endl;
    m_file << line << std::endl;
  }

 private:
  std::ofstream m_file;
};

// Listens to kEventProgressDidChange of one document while a batch command runs.
// Register it before PsCommand::Run() and destroy it after the run.
class CommandProgressLogger {
 public:
  CommandProgressLogger(PdfDoc* doc, Log& log)
      : m_log(log), m_start(std::chrono::steady_clock::now()) {
    m_progress = doc->GetProgressControl();
    if (!m_progress) {
      throw PdfixException();
    }
    if (!GetPdfix()->RegisterEvent(kEventProgressDidChange, OnProgressDidChange, this)) {
      throw PdfixException();
    }
    // Start the root process. The command runs its actions as sub-processes of it, so the
    // progress value goes from 0 to 1 over the whole batch (PDFix CLI and Desktop do the same).
    m_process_id = m_progress->StartProcess(1);
  }

  ~CommandProgressLogger() {
    m_progress->EndProcess(m_process_id);
    GetPdfix()->UnregisterEvent(kEventProgressDidChange, OnProgressDidChange, this);
  }

  CommandProgressLogger(const CommandProgressLogger&) = delete;
  CommandProgressLogger& operator=(const CommandProgressLogger&) = delete;

 private:
  static void OnProgressDidChange(void* data) {
    auto event = GetPdfix()->GetEvent();
    if (!event || (event->GetType() != kEventProgressDidChange)) {
      return;
    }
    auto self = static_cast<CommandProgressLogger*>(data);
    // ignore progress of other documents
    if (event->GetProgressControl() != self->m_progress) {
      return;
    }
    self->LogProgress();
  }

  void LogProgress() {
    auto text = m_progress->GetText();
    while (!text.empty() && (text.back() == L'\0')) {
      text.pop_back();
    }
    // The event is emitted also when only the progress value moves. Log a line only when the
    // text changes, i.e. when a new action or step starts.
    if (text.empty() || (text == m_last_text)) {
      return;
    }
    m_last_text = text;

    auto percent = static_cast<int>(std::lround(m_progress->GetState() * 100));
    std::ostringstream line;
    line << "[" << Elapsed() << "] [" << std::setw(3) << percent << "%] " << ToUtf8(text);
    m_log.Write(line.str());
  }

  // elapsed time as mm:ss.mmm
  std::string Elapsed() const {
    using namespace std::chrono;
    auto ms = duration_cast<milliseconds>(steady_clock::now() - m_start).count();
    std::ostringstream ss;
    ss << std::setfill('0') << std::setw(2) << (ms / 60000) << ":" << std::setw(2)
       << ((ms / 1000) % 60) << "." << std::setw(3) << (ms % 1000);
    return ss.str();
  }

  Log& m_log;
  PsProgressControl* m_progress = nullptr;
  int m_process_id = -1;
  std::wstring m_last_text;
  std::chrono::steady_clock::time_point m_start;
};

// Reads the command output JSON (PsCommand::SaveOutputToStream).
static boost::property_tree::ptree ReadOutput(PsCommand* command) {
  boost::property_tree::ptree output;
  std::unique_ptr<PsStream, void (*)(PsStream*)> stm(GetPdfix()->CreateMemStream(),
                                                      [](PsStream* s) { s->Destroy(); });
  if (!stm || !command->SaveOutputToStream(stm.get(), kDataFormatJson, kSaveUncompressed)) {
    return output;
  }
  std::string json(stm->GetSize(), '\0');
  stm->Read(0, reinterpret_cast<uint8_t*>(json.data()), static_cast<int>(json.size()));
  try {
    std::istringstream ss(json);
    boost::property_tree::read_json(ss, output);
  } catch (std::exception&) {
    // no or invalid output, nothing to summarize
  }
  return output;
}

// "tags: 12, page_objects: 3" from a report object, empty when nothing changed
static std::string FormatReport(const boost::property_tree::ptree& report) {
  std::string text;
  for (const auto& item : report) {
    if (!text.empty()) {
      text += ", ";
    }
    text += item.first + ": " + item.second.data();
  }
  return text;
}

// Writes the result of every action of the batch.
static void LogSummary(PsCommand* command, Log& log) {
  auto output = ReadOutput(command);
  auto commands = output.get_child_optional("commands");
  if (!commands) {
    return;
  }
  log.Write("Summary:");
  for (const auto& item : *commands) {
    const auto& cmd = item.second;
    auto title = cmd.get<std::string>("title", "");
    if (title.empty()) {
      title = cmd.get<std::string>("name", "action");
    }
    auto exit_code = cmd.get<int>("status.exit_code", 0);
    std::string line = (exit_code == 0 ? "  [OK]     " : "  [FAILED] ") + title;
    if (exit_code != 0) {
      line += " - " + cmd.get<std::string>("status.message", "");
    } else if (auto report = cmd.get_child_optional("report")) {
      auto changes = FormatReport(*report);
      if (!changes.empty()) {
        line += " (" + changes + ")";
      }
    }
    log.Write(line);
  }
}

void Run(const std::wstring& open_path,
         const std::wstring& save_path,
         const std::wstring& command_path,
         const std::wstring& log_path) {
  auto pdfix = PdfixEngine::Get();

  Log log(log_path);
  log.Write("Batch command: " + ToUtf8(command_path));
  log.Write("Document: " + ToUtf8(open_path));

  PdfDoc* doc = pdfix->OpenDoc(open_path.c_str(), L"");
  if (!doc) {
    throw PdfixException();
  }

  auto command = doc->GetCommand();
  if (!command) {
    throw PdfixException();
  }

  std::unique_ptr<PsStream, void (*)(PsStream*)> cmd_stm(
      pdfix->CreateFileStream(command_path.c_str(), kPsReadOnly),
      [](PsStream* s) { s->Destroy(); });
  if (!cmd_stm || !command->LoadParamsFromStream(cmd_stm.get(), kDataFormatJson)) {
    throw PdfixException();
  }

  bool ok = false;
  std::unique_ptr<PdfixException> error;
  {
    // log progress only while the command runs
    CommandProgressLogger logger(doc, log);
    ok = command->Run();
    if (!ok) {
      // capture the SDK error before other calls reset it
      error = std::make_unique<PdfixException>();
    }
  }

  // the output is available also when an action failed
  LogSummary(command, log);

  if (!ok) {
    log.Write(std::string("Batch command failed: ") + error->what());
    doc->Close();
    throw *error;
  }

  if (!doc->Save(save_path.c_str(), kSaveFull)) {
    throw PdfixException();
  }
  log.Write("Saved: " + ToUtf8(save_path));

  doc->Close();
}

}  // namespace BatchCommandLog
