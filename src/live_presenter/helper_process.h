#pragma once

#include <windows.h>

#include <memory>
#include <string>

namespace cloneface {

struct CloseHandleLater {
  void operator()(HANDLE handle) const { CloseHandle(handle); }
};
using OwnedHandle = std::unique_ptr<void, CloseHandleLater>;

// โปรแกรมผู้ช่วยไม่มีหน้าต่าง ปิดเองพร้อมลูกหลานเมื่อโปรแกรมนี้จบไม่ว่าด้วยเหตุใด
class HelperProcess {
 public:
  // ปลายทั้งสามต้องสืบทอดได้ ว่างคือไม่ใช้
  struct Ends {
    HANDLE input = nullptr, output = nullptr, errors = nullptr;
  };
  HelperProcess(std::wstring command, const Ends& ends);

  bool running() const { return WaitForSingleObject(process_.get(), 0) == WAIT_TIMEOUT; }

 private:
  OwnedHandle job_, process_;
};

// ไฟล์บันทึกใหม่ที่โปรแกรมผู้ช่วยเขียนได้
OwnedHandle helper_log(const std::wstring& file);

}  // namespace cloneface
