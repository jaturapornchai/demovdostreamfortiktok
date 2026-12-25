#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace cloneface {

struct LiveOptions {
  std::string check;      // ไฟล์ภาพของโหมดตรวจ ว่างคือใช้งานปกติ
  double seconds = 60;    // โหมดตรวจทำงานนานเท่านี้หลังพร้อม
  std::vector<std::string> asks;  // โหมดตรวจพิมพ์ให้เองทีละข้อความ
  bool open = true;       // เปิดเบราว์เซอร์ให้ และปิดเองเมื่อไม่มีใครดูแล้ว
};

// ไลฟ์ขายของที่ดูผ่านเบราว์เซอร์ในเครื่องนี้ อยู่จนปิด คืน exit code
int run_live(const std::filesystem::path& root, const LiveOptions& options);

}  // namespace cloneface
