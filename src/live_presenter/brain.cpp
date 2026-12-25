#include "live_presenter/brain.h"

#include <array>
#include <format>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <utility>

#include "core/text.h"

#pragma comment(lib, "winhttp.lib")

namespace cloneface {
namespace {

using Json = nlohmann::json;

constexpr wchar_t kServer[] = L"api.deepseek.com", kPath[] = L"/chat/completions";
constexpr char kModel[] = "deepseek-flash";
constexpr int kLongestAnswer = 400;                  // token
constexpr int kConnectTime = 4000, kWaitTime = 8000;  // มิลลิวินาที

void require(bool passed, const char* what) {
  if (!passed) throw std::runtime_error(std::format("ติดต่อตัวคิดไม่ได้: {} ({})", what, GetLastError()));
}

std::string reason(DWORD status) {
  if (status == 401) return "คีย์ใน .env ไม่ถูกต้อง";
  if (status == 402) return "เครดิตของคีย์หมด";
  if (status == 429) return "ถามถี่เกินไป";
  return "ผู้ให้บริการตอบรหัส " + std::to_string(status);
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
      usage_ = {usage.value("prompt_cache_hit_tokens", 0), usage.value("prompt_cache_miss_tokens", 0), usage.value("completion_tokens", 0)};
    }
    if (json.contains("choices") && !json["choices"].empty()) {
      const Json delta = json["choices"][0].value("delta", Json::object());
      if (delta.contains("content") && delta["content"].is_string()) text += delta["content"].get<std::string>();
    }
  }
  return text;
}

Brain::Brain(std::string key)
    : key_(std::move(key)),
      internet_(WinHttpOpen(L"cloneface/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0)) {
  require(internet_ != nullptr, "เปิดอินเทอร์เน็ต");
  WinHttpSetTimeouts(internet_.get(), kConnectTime, kConnectTime, kWaitTime, kWaitTime);
  server_.reset(WinHttpConnect(internet_.get(), kServer, INTERNET_DEFAULT_HTTPS_PORT, 0));
  require(server_ != nullptr, "ต่อเซิร์ฟเวอร์");
}

Usage Brain::ask(const std::vector<Message>& messages, const std::function<bool(std::string_view)>& on_text) const {
  Json body = {{"model", kModel},           {"stream", true},      {"stream_options", {{"include_usage", true}}}, {"thinking", {{"type", "disabled"}}},
               {"max_tokens", kLongestAnswer}, {"temperature", 1.0}, {"messages", Json::array()}};
  for (const Message& message : messages) body["messages"].push_back({{"role", message.role}, {"content", message.content}});
  // ข้อความของลูกค้าอาจมีไบต์เสีย แทนที่แล้วส่งต่อ
  std::string payload = body.dump(-1, ' ', false, Json::error_handler_t::replace);

  const Handle request(WinHttpOpenRequest(server_.get(), L"POST", kPath, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE));
  require(request != nullptr, "เตรียมคำถาม");
  const std::wstring headers = L"Content-Type: application/json\r\nAuthorization: Bearer " + wide(key_);
  const DWORD size = static_cast<DWORD>(payload.size());
  require(WinHttpSendRequest(request.get(), headers.c_str(), static_cast<DWORD>(headers.size()), payload.data(), size, size, 0) == TRUE, "ส่งคำถาม");
  require(WinHttpReceiveResponse(request.get(), nullptr) == TRUE, "รอคำตอบ");
  DWORD status = 0, length = sizeof(status);
  require(WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &length, WINHTTP_NO_HEADER_INDEX) == TRUE, "อ่านผล");
  if (status != HTTP_STATUS_OK) throw std::runtime_error("ติดต่อตัวคิดไม่ได้: " + reason(status));

  StreamReader reader;
  std::array<char, 4096> buffer;
  while (!reader.finished()) {
    DWORD received = 0;
    require(WinHttpReadData(request.get(), buffer.data(), static_cast<DWORD>(buffer.size()), &received) == TRUE, "อ่านคำตอบ");
    if (received == 0) break;
    const std::string text = reader.add({buffer.data(), received});
    if (!text.empty() && !on_text(text)) break;
  }
  return reader.usage();
}

}  // namespace cloneface
