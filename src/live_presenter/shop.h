#pragma once

#include <filesystem>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "live_presenter/wording.h"

namespace cloneface {

struct Product {
  std::string name, short_name;
  int price;  // บาทเต็ม
  std::filesystem::path picture;
  std::vector<std::string> facts;
};

struct Faq {
  std::vector<std::string> words;  // คำถามที่มีคำใดคำหนึ่ง
  std::string answer;
};

struct Pitch {
  std::size_t product;  // เริ่มที่ 1 และ 0 คือทั้งร้าน
  std::string angle;
  std::string film = {};  // ชื่อตอนของวิดีโอที่เข้ากับเรื่องนี้ ว่างคือพูดตอนไหนก็ได้
};

// วิดีโอของพิธีกรหนึ่งตอน เริ่มและจบที่ท่าเดียวกับ host_picture
struct Film {
  std::string name;
  std::filesystem::path file;
};

// ข้อมูลร้านที่เจ้าของอนุมัติให้พูด อ่านจาก shop/shop.json
struct Shop {
  std::string name, host;
  std::filesystem::path host_picture;
  std::string ai_answer, unknown_answer;
  int shipping, free_shipping_from;  // บาทเต็ม
  std::vector<std::string> policies;
  std::vector<Product> products;
  std::vector<Faq> faq;
  std::vector<Pitch> pitches;
  std::vector<Film> films;  // เฉพาะที่มีไฟล์อยู่ ว่างคือใช้ภาพนิ่ง
  SpokenWords spoken;
  std::vector<std::string> never_read;  // ข้อความที่มีคำเหล่านี้ไม่อ่านออกเสียง
};

Shop load_shop(const std::filesystem::path& folder);

// คำสั่งและข้อมูลทั้งหมดที่ตัวคิดต้องรู้ คงที่ตลอดไลฟ์ ผู้ให้บริการจึงจำไว้คิดราคาถูกลงได้
std::string instructions(const Shop& shop);

// ตัวคิดขึ้นต้นด้วยเลขสินค้าที่พูดถึง เช่น "[2]" ตัดออกจาก text แล้วคืนเลขนั้น ไม่มีหรือไม่ใช่สินค้าคืน 0
std::size_t take_product(std::string& text, std::size_t products);

// ตรวจคำพูดก่อนออกเสียง
class Censor {
 public:
  explicit Censor(const Shop& shop);
  // พูดได้เมื่อเลขทุกตัวมีที่มาจากข้อมูลร้าน คำถาม หรือยอดรวมของสินค้า และไม่อ้างว่าเป็นคนจริง
  bool allows(std::string_view sentence, std::string_view question) const;
  // อ่านข้อความของลูกค้าออกเสียงได้: ไม่ยาว ไม่มีคำต้องห้าม ลิงก์ หรือเบอร์โทร
  bool may_read(std::string_view comment) const;

 private:
  std::set<std::string> numbers_;
  std::vector<std::string> never_read_;
};

// ประโยคนี้บอกว่าส่งฟรีโดยไม่มีเงื่อนไข หรือบอกกับยอดที่ยังไม่ถึง
bool overpromises_shipping(const Shop& shop, std::string_view sentence);
std::string shipping_terms(const Shop& shop);

// คำตอบที่เตรียมไว้ ใช้เมื่อติดต่อตัวคิดไม่ได้
std::string prepared_answer(const Shop& shop, std::string_view question);
std::string prepared_pitch(const Shop& shop, std::size_t product);

// แนวการขายถัดไป เลือกที่เข้ากับตอนของวิดีโอที่เห็นอยู่ก่อน แต่ไม่พูดเรื่องเดิมบ่อยกว่าเรื่องอื่นมาก used คือจำนวนครั้งที่พูดไปแล้ว
std::size_t next_pitch(const Shop& shop, const std::vector<int>& used, std::string_view film);

}  // namespace cloneface
