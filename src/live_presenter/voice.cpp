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
  const OwnedHandle child_reads(child_input);
  input_.reset(our_input);
  const auto [our_output, child_output] = pipe(false);
  const OwnedHandle child_writes(child_output);
  output_.reset(our_output);
  const OwnedHandle child_errors = helper_log(log.wstring());
  worker_ = std::make_unique<HelperProcess>(std::format(L"\"{}\" -X utf8 \"{}\" \"{}\"", python.wstring(), worker.wstring(), reference.wstring()),
                                            HelperProcess::Ends{child_reads.get(), child_writes.get(), child_errors.get()});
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
