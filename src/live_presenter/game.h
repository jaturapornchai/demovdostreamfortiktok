#pragma once

#include <cstddef>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cloneface {

// เกมทายหรือโพลที่ชวนคนดูพิมพ์เลขข้อในแชท ทุกข้อความเจ้าของร้านเขียนไว้เอง
struct Game {
  std::string question;              // บนจอ
  std::vector<std::string> choices;
  std::size_t right = 0;             // ข้อที่ถูก เริ่มที่ 1 และ 0 คือโพลที่ไม่มีถูกผิด
  std::string ask, reveal;           // พูดตอนเปิดเกมและตอนเฉลย ขึ้นบรรทัดใหม่ทุกประโยค
};

// ข้อที่ข้อความนี้เลือก เริ่มที่ 1 ข้อความที่มีเรื่องอื่นปนอยู่ไม่นับ เช่น "เอา 2 ใบ"
std::optional<std::size_t> choice_in(std::string_view text, const std::vector<std::string>& choices);

// เกมที่เล่นอยู่กับคะแนนจากแชท คนพูดเปิดและเฉลย หน้าจออ่าน
class GameBoard {
 public:
  struct Vote {
    std::string name;
    std::size_t choice;
  };
  struct View {
    Game game;
    std::vector<int> counts;  // ข้อละกี่คน
    bool revealed;
  };

  // เห็นตั้งแต่ start ถ้าไม่มีการเฉลยก็หายไปเองที่ end
  void open(Game game, double start, double end);
  // หยุดรับคำตอบแล้วแสดงผลถึง end
  void reveal(double start, double end);
  // เลิกกลางคัน
  void close();
  // true คือข้อความนี้เป็นคำตอบของเกม คนเดิมตอบใหม่คือเปลี่ยนใจ
  bool vote(const std::string& name, std::string_view text, double now);
  std::vector<Vote> votes() const;  // ตามลำดับที่ตอบ
  std::optional<View> view(double now) const;

 private:
  mutable std::mutex mutex_;
  std::optional<Game> game_;
  double start_ = 0, end_ = 0, revealed_at_ = 0;  // revealed_at_ 0 คือยังไม่เฉลย
  std::vector<Vote> votes_;
};

}  // namespace cloneface
