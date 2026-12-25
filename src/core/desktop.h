#pragma once

#include <opencv2/core.hpp>
#include <string>

struct GLFWwindow;

namespace cloneface {

// วินาทีจากนาฬิกาที่ไม่ย้อนกลับ
double now_seconds();

// พื้นที่วาดของหน้าต่างใหม่ wanted คือขนาดที่จอ 100% ย่อเมื่อจอไม่พอ อยู่กลางจอ
cv::Rect window_place(cv::Size wanted);
// พื้นที่ของหน้าต่างแนวตั้ง 9:16 สูงเกือบเต็มจอ
cv::Rect tall_window_place();
// windowed เก็บตำแหน่งเดิมไว้ใช้ตอนกลับจากเต็มจอ
void toggle_fullscreen(GLFWwindow* window, cv::Rect& windowed);

// โปรแกรมแบบหน้าต่างไม่มีคอนโซลเอง โหมดตรวจจึงใช้ของผู้เรียก เว้นแต่ถูกส่งต่อเข้าไฟล์หรือ pipe อยู่แล้ว
void attach_console();
// กล่องข้อความ หรือคอนโซลเมื่อเป็นโหมดตรวจ
void show_error(const std::string& title, const std::string& message, bool checking);

}  // namespace cloneface
