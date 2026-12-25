#pragma once

#include <windows.h>

#include <winhttp.h>

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace cloneface {

struct Message {
  std::string role, content;  // role คือ system, user หรือ assistant
};

// จำนวน token ที่ใช้
struct Usage {
  int cached = 0, fresh = 0, written = 0;
};

// อ่านคำตอบแบบทยอยส่ง (Server-Sent Events) ที่มาถึงเป็นท่อนไม่ตรงบรรทัด
class StreamReader {
 public:
  // คืนข้อความใหม่ในท่อนนี้
  std::string add(std::string_view bytes);
  bool finished() const { return finished_; }
  const Usage& usage() const { return usage_; }

 private:
  std::string line_;
  bool finished_ = false;
  Usage usage_;
};

// ตัวคิดคำตอบ ถามโมเดลภาษาของ DeepSeek ผ่านอินเทอร์เน็ต
class Brain {
 public:
  explicit Brain(std::string key);

  // เรียก on_text ทุกครั้งที่ข้อความมาเพิ่ม เลิกฟังเมื่อมันคืน false
  Usage ask(const std::vector<Message>& messages, const std::function<bool(std::string_view)>& on_text) const;

 private:
  struct Close {
    using pointer = HINTERNET;
    void operator()(HINTERNET handle) const { WinHttpCloseHandle(handle); }
  };
  using Handle = std::unique_ptr<HINTERNET, Close>;

  std::string key_;
  Handle internet_, server_;  // เปิดค้างไว้ คำถามถัดไปไม่ต้องต่อใหม่
};

}  // namespace cloneface
