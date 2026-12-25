#include "live_presenter/helper_process.h"

#include <format>
#include <stdexcept>

#include "core/text.h"

namespace cloneface {
namespace {

void require(BOOL passed, const std::string& what) {
  if (!passed) throw std::runtime_error(std::format("เปิดโปรแกรมผู้ช่วยไม่ได้: {} ({})", what, GetLastError()));
}

}  // namespace

HelperProcess::HelperProcess(std::wstring command, const Ends& ends) : job_(CreateJobObjectW(nullptr, nullptr)) {
  JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
  limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
  require(SetInformationJobObject(job_.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits)), "กลุ่มโปรแกรม");
  STARTUPINFOW startup{sizeof(startup)};
  startup.dwFlags = STARTF_USESTDHANDLES;
  startup.hStdInput = ends.input;
  startup.hStdOutput = ends.output;
  startup.hStdError = ends.errors;
  PROCESS_INFORMATION process{};
  require(CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, nullptr, &startup, &process), narrow(command));
  process_.reset(process.hProcess);
  const OwnedHandle thread(process.hThread);
  if (!AssignProcessToJobObject(job_.get(), process.hProcess)) {
    TerminateProcess(process.hProcess, 1);
    require(FALSE, "กลุ่มโปรแกรม");
  }
  ResumeThread(process.hThread);
}

OwnedHandle helper_log(const std::wstring& file) {
  SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
  const HANDLE log = CreateFileW(file.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &inherit, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  require(log != INVALID_HANDLE_VALUE, "ไฟล์บันทึก " + narrow(file));
  return OwnedHandle(log);
}

}  // namespace cloneface
