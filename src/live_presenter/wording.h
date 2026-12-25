#pragma once

#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace cloneface {

// คำที่ตัวสร้างเสียงอ่านไม่ออก กับคำอ่านภาษาไทย
using SpokenWords = std::map<std::string, std::string>;

// เลขไม่ติดลบเป็นคำอ่านไทย รับจุดทศนิยมและเครื่องหมายคั่นหลักพัน เช่น "1,021.5"
// เลขยาวหรือขึ้นต้นด้วย 0 หลายหลัก (เบอร์โทร รหัส) อ่านทีละตัว
std::string thai_number(std::string_view digits);

// ข้อความที่พร้อมส่งให้ตัวสร้างเสียง: เลขและคำย่อเป็นคำอ่าน ไม่มีอีโมจิและสัญลักษณ์
std::string speakable(std::string_view text, const SpokenWords& spoken);
// อ่านเป็นไทยได้ทั้งหมด ตัวคิดบางครั้งหลุดคำอังกฤษหรืออักษรจีนออกมาทั้งที่สั่งห้าม
bool is_readable(std::string_view text, const SpokenWords& spoken);

// เลขทุกตัวในข้อความ ไม่มีเครื่องหมายคั่นหลักพัน เลขไทยเป็นเลขอารบิก
std::vector<std::string> numbers_in(std::string_view text);

// จำนวนตัวอักษรที่ไม่ใช่สระบนล่างและวรรณยุกต์
std::size_t letters_in(std::string_view text);

// ตัดข้อความที่ค่อยๆ มาถึงเป็นประโยคสำหรับพูด โดยไม่ต้องรอให้จบทั้งหมด
class SentenceSplitter {
 public:
  // คืนประโยคที่จบแล้ว
  std::vector<std::string> add(std::string_view text);
  // ส่วนที่เหลือเมื่อข้อความจบ อาจว่าง
  std::string rest();

 private:
  std::string waiting_;
};

}  // namespace cloneface
