#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace cloneface {

// แผ่นหัวข้อหนึ่งแผ่น
struct Slide {
  std::string title;
  std::vector<std::string> points;
  std::vector<std::string> captions;  // คำบรรยายทีละช่วง
};

// เนื้อหาทั้งหมดที่ขึ้นจอ ข้อความเป็น UTF-8
struct Script {
  std::string badge;                // ตัวใหญ่ข้างพิธีกร
  std::string series;               // บรรทัดเล็กใต้ภาพ
  std::vector<std::string> invite;  // กล่องชวนติดตาม
  std::vector<Slide> slides;
};

// จุดที่พูดถึงอยู่: แผ่นไหน คำบรรยายช่วงไหน
struct Step {
  std::size_t slide = 0, caption = 0;
};

// แต่ละบรรทัดของไฟล์คือ
//   ป้าย: ...  รายการ: ...  ชวนติดตาม: ...
//   # หัวข้อของแผ่นใหม่   - ข้อย่อย   > คำบรรยาย   // ข้อความที่ไม่ขึ้นจอ
Script parse_script(const std::string& text);
Script load_script(const std::filesystem::path& path);

// ลำดับทั้งหมดตั้งแต่ต้นจนจบ แผ่นที่ไม่มีคำบรรยายนับเป็นหนึ่งจุด
std::vector<Step> steps_of(const Script& script);

}  // namespace cloneface
