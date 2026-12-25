#include "live_presenter/brain.h"

#include <array>
#include <chrono>
#include <format>
#include <fstream>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <thread>
#include <utility>

#include "core/text.h"

#pragma comment(lib, "winhttp.lib")

namespace cloneface {
namespace {

using Json = nlohmann::json;
using namespace nlohmann::literals;

constexpr INTERNET_PORT kPort = 8114;
constexpr int kLongestAnswer = 400;                  // token
constexpr int kConnectTime = 4000, kWaitTime = 8000;  // มิลลิวินาที
constexpr int kContext = 8192;                        // token คำสั่ง ข้อมูลร้าน และบทสนทนาล่าสุดใช้ไม่ถึงครึ่ง
constexpr int kSpareMemory = 4096;                    // MB
constexpr std::chrono::seconds kLoading{120}, kIdle{3};  // โหลดนานสุด และว่างได้นานสุดโดยไม่เริ่มโหลด

void require(bool passed, const char* what) {
  if (!passed) throw std::runtime_error(std::format("ติดต่อตัวคิดไม่ได้: {} ({})", what, GetLastError()));
}

std::string path_text(const std::filesystem::path& path) { return narrow(path.generic_wstring()); }

// ปิดตัวเดาคำล่วงหน้า (spec) เพราะกินการ์ดจออีกราว 0.5 GB ทั้งที่ความเร็วเดิมก็เร็วกว่าเสียงพูดแล้ว
// ส่วนที่กันไว้ให้ตัววาดหน้าปล่อยให้ Basalt เลือกเอง เพราะมันลดให้เองเมื่อการ์ดเหลือน้อย
void write_settings(const Brain::Files& files, const std::filesystem::path& file) {
  const Json settings = {{"server", {{"host", "127.0.0.1"}, {"port", kPort}, {"health-loading", "503"}, {"totals-file", path_text(files.folder / "brain-totals.json")}}},
                         {"engine",
                          {{"max-context", kContext}, {"kv", "nvfp4"}, {"ple-io", "direct"}, {"max-running", 1}, {"reasoning-effort", "none"},
                           {"spec", 0}, {"ram-reserve-mib", kSpareMemory}}},
                         {"models", {{{"model", path_text(files.model)}}}}};
  std::ofstream(file, std::ios::binary) << settings.dump(2);
}

DWORD status_of(HINTERNET request) {
  DWORD status = 0, length = sizeof(status);
  require(WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &length, WINHTTP_NO_HEADER_INDEX) == TRUE, "อ่านผล");
  return status;
}

}  // namespace

std::string StreamReader::add(std::string_view bytes) {
  std::string text;
  for (const char c : bytes) {
    if (c != '\n') {
      if (c != '\r') line_ += c;
      continue;
    }
    const std::string line = std::exchange(line_, {});
    if (!line.starts_with("data:")) continue;
    if (line.find("[DONE]") != std::string::npos) {
      finished_ = true;
      continue;
    }
    const Json json = Json::parse(line.substr(5));
    if (json.contains("usage") && json["usage"].is_object()) {
      const Json& usage = json["usage"];
      const int cached = usage.value("/prompt_tokens_details/cached_tokens"_json_pointer, 0);
      usage_ = {cached, usage.value("prompt_tokens", 0) - cached, usage.value("completion_tokens", 0)};
    }
    if (json.contains("choices") && !json["choices"].empty()) {
      const Json delta = json["choices"][0].value("delta", Json::object());
      if (delta.contains("content") && delta["content"].is_string()) text += delta["content"].get<std::string>();
    }
  }
  return text;
}

Brain::Brain(const Files& files, const std::stop_token& stop)
    : internet_(WinHttpOpen(L"cloneface/1.0", WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0)) {
  for (const std::filesystem::path& file : {files.engine, files.model}) {
    if (!std::filesystem::exists(file)) throw std::runtime_error("ไม่พบ " + narrow(file.wstring()) + " ตั้ง QWEN_ENGINE และ QWEN_MODEL ใน .env");
  }
  require(internet_ != nullptr, "เปิดการเชื่อมต่อ");
  WinHttpSetTimeouts(internet_.get(), kConnectTime, kConnectTime, kWaitTime, kWaitTime);
  server_.reset(WinHttpConnect(internet_.get(), L"127.0.0.1", kPort, 0));
  require(server_ != nullptr, "ต่อโมเดล");

  std::filesystem::create_directories(files.folder);
  const std::filesystem::path settings = files.folder / "brain.json", log = files.folder / "brain.log";
  write_settings(files, settings);
  const OwnedHandle output = helper_log(log.wstring());
  engine_ = std::make_unique<HelperProcess>(std::format(L"\"{}\" serve --config \"{}\"", files.engine.wstring(), settings.wstring()), HelperProcess::Ends{nullptr, output.get(), output.get()});
  try {
    // โหลดไม่ขึ้นกับยังไม่เริ่มโหลด โมเดลตอบเหมือนกันว่าว่างอยู่ ต่างกันที่ว่างนาน
    auto busy = std::chrono::steady_clock::now();
    for (const auto late = busy + kLoading;; std::this_thread::sleep_for(std::chrono::milliseconds(100))) {
      const Stage now = stage();
      if (now == Stage::kReady || stop.stop_requested()) return;
      if (now == Stage::kLoading) busy = std::chrono::steady_clock::now();
      if (std::chrono::steady_clock::now() - busy > kIdle) throw std::runtime_error("โหลดโมเดลภาษาไม่ขึ้น");
      if (!engine_->running()) throw std::runtime_error("โมเดลภาษาปิดตัวไปเอง");
      if (std::chrono::steady_clock::now() > late) throw std::runtime_error("โมเดลภาษาโหลดนานเกินไป");
    }
  } catch (const std::exception& problem) {
    throw std::runtime_error(std::format("{} ดูสาเหตุที่ {}", problem.what(), narrow(log.wstring())));
  }
}

Brain::Handle Brain::request(const wchar_t* method, const wchar_t* path) const {
  Handle request(WinHttpOpenRequest(server_.get(), method, path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, 0));
  require(request != nullptr, "เตรียมคำถาม");
  return request;
}

Brain::Stage Brain::stage() const {
  const Handle question = request(L"GET", L"/health");
  if (WinHttpSendRequest(question.get(), WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) != TRUE || WinHttpReceiveResponse(question.get(), nullptr) != TRUE) {
    return Stage::kLoading;  // เซิร์ฟเวอร์ยังไม่เปิด หรือตอบไม่ทันเพราะกำลังโหลด
  }
  if (status_of(question.get()) != HTTP_STATUS_OK) return Stage::kLoading;
  std::array<char, 4096> buffer;
  DWORD received = 0;
  require(WinHttpReadData(question.get(), buffer.data(), static_cast<DWORD>(buffer.size()), &received) == TRUE, "อ่านสถานะโมเดล");
  return Json::parse(buffer.data(), buffer.data() + received).value("loaded", false) ? Stage::kReady : Stage::kIdle;
}

Usage Brain::ask(const std::vector<Message>& messages, const std::function<bool(std::string_view)>& on_text) const {
  Json body = {{"model", "qwen"}, {"stream", true}, {"stream_options", {{"include_usage", true}}}, {"reasoning_effort", "none"},
               {"max_tokens", kLongestAnswer}, {"temperature", 0.8}, {"messages", Json::array()}};
  for (const Message& message : messages) body["messages"].push_back({{"role", message.role}, {"content", message.content}});
  // ข้อความของลูกค้าอาจมีไบต์เสีย แทนที่แล้วส่งต่อ
  std::string payload = body.dump(-1, ' ', false, Json::error_handler_t::replace);

  const Handle question = request(L"POST", L"/v1/chat/completions");
  const DWORD size = static_cast<DWORD>(payload.size());
  require(WinHttpSendRequest(question.get(), L"Content-Type: application/json", static_cast<DWORD>(-1), payload.data(), size, size, 0) == TRUE, "ส่งคำถาม");
  require(WinHttpReceiveResponse(question.get(), nullptr) == TRUE, "รอคำตอบ");
  if (const DWORD status = status_of(question.get()); status != HTTP_STATUS_OK) throw std::runtime_error(std::format("ติดต่อตัวคิดไม่ได้: โมเดลตอบรหัส {}", status));

  StreamReader reader;
  std::array<char, 4096> buffer;
  while (!reader.finished()) {
    DWORD received = 0;
    require(WinHttpReadData(question.get(), buffer.data(), static_cast<DWORD>(buffer.size()), &received) == TRUE, "อ่านคำตอบ");
    if (received == 0) break;
    const std::string text = reader.add({buffer.data(), received});
    if (!text.empty() && !on_text(text)) break;
  }
  return reader.usage();
}

}  // namespace cloneface
