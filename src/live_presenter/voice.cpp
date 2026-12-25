#include "live_presenter/voice.h"

#include <format>
#include <nlohmann/json.hpp>
#include <stdexcept>

#include "core/text.h"

namespace cloneface {
namespace {

void require(BOOL passed, const char* what) {
  if (!passed) throw std::runtime_error(std::format("เปิดตัวสร้างเสียงไม่ได้: {} ({})", what, GetLastError()));
}

// ปลายที่ส่งให้โปรแกรมลูกต้องสืบทอดได้ ปลายของเราต้องไม่
std::pair<HANDLE, HANDLE> pipe(bool child_reads) {
  SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
  HANDLE reader = nullptr, writer = nullptr;
  require(CreatePipe(&reader, &writer, &inherit, 1 << 20), "ท่อส่งข้อมูล");
  require(SetHandleInformation(child_reads ? writer : reader, HANDLE_FLAG_INHERIT, 0), "ท่อส่งข้อมูล");
  return {reader, writer};
}

}  // namespace

Voice::Voice(const std::filesystem::path& python, const std::filesystem::path& worker, const std::filesystem::path& reference, const std::filesystem::path& log) : log_(log) {
  if (!std::filesystem::exists(python)) throw std::runtime_error("ไม่พบ Python ของตัวสร้างเสียงที่ " + narrow(python.wstring()) + " ตั้ง VOICE_PYTHON ใน .env");
  start(python, worker, reference, log);
  std::int32_t header[2];
  read(header, sizeof(header));
}

void Voice::start(const std::filesystem::path& python, const std::filesystem::path& worker, const std::filesystem::path& reference, const std::filesystem::path& log) {
  std::filesystem::create_directories(log.parent_path());
  const auto [child_input, our_input] = pipe(true);
  const Handle child_reads(child_input);
  input_.reset(our_input);
  const auto [our_output, child_output] = pipe(false);
  const Handle child_writes(child_output);
  output_.reset(our_output);
  SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
  const HANDLE log_file = CreateFileW(log.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &inherit, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  require(log_file != INVALID_HANDLE_VALUE, "ไฟล์บันทึก");
  const Handle child_errors(log_file);

  job_.reset(CreateJobObjectW(nullptr, nullptr));
  JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
  limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
  require(SetInformationJobObject(job_.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits)), "กลุ่มโปรแกรม");

  STARTUPINFOW startup{sizeof(startup)};
  startup.dwFlags = STARTF_USESTDHANDLES;
  startup.hStdInput = child_reads.get();
  startup.hStdOutput = child_writes.get();
  startup.hStdError = child_errors.get();
  std::wstring command = std::format(L"\"{}\" -X utf8 \"{}\" \"{}\"", python.wstring(), worker.wstring(), reference.wstring());
  PROCESS_INFORMATION process{};
  require(CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, nullptr, &startup, &process), "โปรแกรม Python");
  process_.reset(process.hProcess);
  const Handle thread(process.hThread);
  require(AssignProcessToJobObject(job_.get(), process.hProcess), "กลุ่มโปรแกรม");
  ResumeThread(process.hThread);
}

void Voice::read(void* data, std::size_t bytes) {
  char* at = static_cast<char*>(data);
  while (bytes > 0) {
    DWORD received = 0;
    if (!ReadFile(output_.get(), at, static_cast<DWORD>(bytes), &received, nullptr) || received == 0) throw std::runtime_error("ตัวสร้างเสียงหยุดทำงาน ดูสาเหตุที่ " + narrow(log_.wstring()));
    at += received;
    bytes -= received;
  }
}

Sound Voice::say(const std::string& text) {
  const std::string line = nlohmann::json{{"text", text}}.dump() + "\n";
  DWORD written = 0;
  if (!WriteFile(input_.get(), line.data(), static_cast<DWORD>(line.size()), &written, nullptr)) throw std::runtime_error("ตัวสร้างเสียงหยุดทำงาน ดูสาเหตุที่ " + narrow(log_.wstring()));
  std::int32_t header[2];
  read(header, sizeof(header));
  Sound sound;
  if (header[0] <= 0) return sound;
  sound.speaker.resize(static_cast<std::size_t>(header[0]));
  sound.ear.resize(static_cast<std::size_t>(header[1]));
  read(sound.speaker.data(), sound.speaker.size() * sizeof(std::int16_t));
  read(sound.ear.data(), sound.ear.size() * sizeof(float));
  return sound;
}

}  // namespace cloneface
