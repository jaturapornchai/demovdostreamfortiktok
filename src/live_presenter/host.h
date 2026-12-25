#pragma once

#include <condition_variable>
#include <deque>
#include <exception>
#include <filesystem>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "live_presenter/brain.h"
#include "live_presenter/shop.h"
#include "live_presenter/speaker.h"
#include "live_presenter/talker.h"

namespace cloneface {

class SpeechMotion;

// ข้อความในแชท
struct Comment {
  enum class Kind { kTyped, kQuestion, kChatter };  // ผู้ทดลองพิมพ์เอง, คำถามของคนดูจำลอง, ทักทาย

  int id = 0;  // เริ่มที่ 1
  std::string name, text;
  Kind kind = Kind::kChatter;
  double seconds = 0;
};

// ประโยคที่พิธีกรใช้อ่านข้อความของลูกค้าก่อนตอบ aloud false คือบอกแค่ว่ามีคนถาม
std::string reading_of(const Comment& comment, bool aloud);
// ประโยคที่ชวนหรืออ้อนให้ซื้อ ซึ่งควรสบตาคนดู
bool is_coaxing(std::string_view sentence);

// พิธีกรขายของ: อ่านแชทแล้วตอบ ไม่มีใครถามก็ขายไปเรื่อยๆ ทำงานบน thread ของตัวเอง
class Host {
 public:
  struct Files {
    std::filesystem::path models;  // speech_motion
    std::filesystem::path python, worker, reference, log;  // voice
  };
  // ตอบหนึ่งข้อความใช้เวลาเท่าไร วินาทีจาก now_seconds
  struct Reply {
    Comment comment;
    double reading = 0, answering = 0;  // เริ่มได้ยินเสียงอ่านคำถาม และเริ่มได้ยินคำตอบ
    std::string answer;
  };
  struct Log {
    std::vector<Reply> replies;
    std::vector<std::string> refused;  // ประโยคที่ตัวตรวจไม่ให้พูด
    Usage usage;
    int asked = 0;  // จำนวนครั้งที่ถามตัวคิด
    int sentences = 0;
    double voicing = 0, acting = 0, spoken = 0;  // วินาทีรวมที่ใช้สร้างเสียง สร้างท่า และความยาวเสียงที่ได้
  };

  // key ว่างคือไม่ใช้ตัวคิด ตอบจากคำตอบที่เตรียมไว้
  Host(const Shop& shop, std::string key, Files files, Speaker& speaker, Talker& talker);
  ~Host();

  void hear(Comment comment);
  // เรียกเมื่อโมเดลอื่นบนการ์ดจอโหลดเสร็จแล้ว TensorRT ล้มถ้าวาดภาพแรกพร้อมกับที่ DirectML เปิดโมเดล
  void allow_gpu();
  // ไม่มีคนดูก็พัก ไม่พูดขาย
  void rest(bool resting);

  // ตอนของวิดีโอที่คนดูเห็นอยู่ เรื่องที่พูดขายจะได้เข้ากับภาพ
  void see(const std::string& film);

  bool ready() const;
  std::string trouble() const;  // ว่างคือไม่มีปัญหา
  Log log() const;
  void check() const;  // โยนข้อผิดพลาดของ thread

 private:
  class Thought;

  void run(std::stop_token stop);
  std::optional<Comment> pick(double now);
  bool asked() const;    // มีคนรอคำตอบอยู่
  bool resting() const;
  std::string seen_film() const;
  void answer(const Comment& comment);
  void pitch(const Pitch& pitch);
  // ถามตัวคิดแล้วพูดทีละประโยค question ว่างคือพูดขาย ซึ่งหยุดเมื่อมีคนถาม
  std::string talk(const std::string& request, const std::string& question, const std::string& prepared, Line line, Reply* reply);
  // คืนเวลาที่จะเริ่มได้ยิน 0 คือไม่ได้พูด
  double say(const std::string& text, Line line, bool answering);
  bool wait_turn(bool answering);
  bool unwanted(bool answering) const;  // เลิกพูดได้แล้ว
  std::vector<Message> conversation(const std::string& request) const;

  const Shop shop_;
  const Censor censor_;
  const Files files_;
  Speaker& speaker_;
  Talker& talker_;
  std::unique_ptr<Brain> brain_;
  std::unique_ptr<Voice> voice_;
  std::unique_ptr<SpeechMotion> motion_;
  std::deque<Message> history_;
  std::mt19937 random_{std::random_device{}()};
  std::stop_token stop_;

  mutable std::mutex mutex_;
  std::condition_variable_any changed_;
  std::deque<Comment> comments_;
  bool gpu_allowed_ = false, ready_ = false, resting_ = false;
  std::string film_;
  std::string trouble_;
  Log log_;
  std::exception_ptr failure_;
  std::jthread thread_;  // ท้ายสุด จึงหยุดก่อนของอื่นถูกทำลาย
};

}  // namespace cloneface
