#pragma once

#include <windows.h>

#include <winhttp.h>

#include <filesystem>
#include <functional>
#include <memory>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "live_presenter/helper_process.h"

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

// ตัวคิดคำตอบ โมเดลภาษา Qwen4 ในเครื่องนี้ เปิดผ่านโปรแกรม Basalt ซึ่งปิดไปพร้อมโปรแกรมนี้ ไม่มีข้อความใดออกอินเทอร์เน็ต
class Brain {
 public:
  struct Files {
    std::filesystem::path engine, model;  // basalt.exe กับไฟล์ .basalt
    std::filesystem::path folder;         // ที่เก็บค่าที่ตั้งกับบันทึกของ Basalt
  };
  // รอจนโมเดลพร้อมตอบ ต้องเรียกหลังโมเดลอื่นบนการ์ดจอโหลดครบ เพราะ Basalt ใช้ความจำการ์ดจอเท่าที่เหลือตอนเปิด
  Brain(const Files& files, const std::stop_token& stop);

  // เรียก on_text ทุกครั้งที่ข้อความมาเพิ่ม เลิกฟังเมื่อมันคืน false
  Usage ask(const std::vector<Message>& messages, const std::function<bool(std::string_view)>& on_text) const;

 private:
  struct Close {
    using pointer = HINTERNET;
    void operator()(HINTERNET handle) const { WinHttpCloseHandle(handle); }
  };
  using Handle = std::unique_ptr<HINTERNET, Close>;

  Handle request(const wchar_t* method, const wchar_t* path) const;
  enum class Stage { kIdle, kLoading, kReady };
  Stage stage() const;

  Handle internet_, server_;  // เปิดค้างไว้ คำถามถัดไปไม่ต้องต่อใหม่
  std::unique_ptr<HelperProcess> engine_;
};

}  // namespace cloneface
