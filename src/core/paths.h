#pragma once

#include <windows.h>

#include <filesystem>
#include <stdexcept>

namespace cloneface {

// โฟลเดอร์ที่โปรแกรมอยู่
inline std::filesystem::path program_folder() {
  wchar_t executable[MAX_PATH];
  const DWORD length = GetModuleFileNameW(nullptr, executable, MAX_PATH);
  if (length == 0 || length == MAX_PATH) throw std::runtime_error("หาที่อยู่ของโปรแกรมไม่ได้");
  return std::filesystem::path(executable).parent_path();
}

// โฟลเดอร์โปรเจกต์ หาจากที่อยู่ของโปรแกรมขึ้นไปจนเจอโมเดล จึงรันจากโฟลเดอร์ไหนก็ได้
inline std::filesystem::path project_root() {
  for (std::filesystem::path folder = program_folder(); folder.has_relative_path(); folder = folder.parent_path()) {
    if (std::filesystem::exists(folder / "models" / "glr_metadata.json")) return folder;
  }
  throw std::runtime_error("ไม่พบโฟลเดอร์ models ให้รัน .\\build.ps1 ก่อน");
}

}  // namespace cloneface
