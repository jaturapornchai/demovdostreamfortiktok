#pragma once

#include <filesystem>
#include <string>

namespace cloneface {

// อ่านไฟล์ ONNX แล้วตัดการแปลงทศนิยม 32 -> 16 -> 32 บิตที่ต่อกันโดยไม่มีงานคั่น
// TensorRT คอมไพล์โมเดลที่มีคู่แบบนี้ไม่ผ่าน และค่าที่ไม่ถูกปัดก็ละเอียดกว่า
std::string load_onnx(const std::filesystem::path& path);

}  // namespace cloneface
