#pragma once

#include <atomic>
#include <condition_variable>
#include <deque>
#include <exception>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "live_presenter/brain.h"
#include "live_presenter/game.h"
#include "live_presenter/moves.h"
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
    Brain::Files brain;                                    // ว่างคือไม่ใช้ตัวคิด ตอบจากคำตอบที่เตรียมไว้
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
    int games = 0;  // เกมที่เล่นจนเฉลย
    int sentences = 0;
    double voicing = 0, acting = 0, spoken = 0;  // วินาทีรวมที่ใช้สร้างเสียง สร้างท่า และความยาวเสียงที่ได้
  };

  // ท่าที่เข้ากับเรื่องที่จะพูดเขียนไว้ใน cues ตั้งแต่ก่อนสร้างเสียง ตัวเล่นวิดีโอจึงเดินไปหาท่านั้นทัน
  Host(const Shop& shop, Files files, Speaker& speaker, Talker& talker, CueSheet& cues, GameBoard& board);
  ~Host();

  void hear(Comment comment);
  // คนดูกดหัวใจครบเป้าแล้ว next คือเป้าต่อไป
  void cheer(int hearts, int next);
  // เรียกเมื่อโมเดลอื่นบนการ์ดจอโหลดเสร็จแล้ว TensorRT ล้มถ้าวาดภาพแรกพร้อมกับที่ DirectML เปิดโมเดล
  void allow_gpu();
  // เรียกเมื่อมีภาพพิธีกรแล้ว ก่อนหน้านั้นยังไม่พูด
  void allow_speech();
  // ไม่มีคนดูก็พัก เลิกพูด คิด และเล่นเกมกลางคัน มีคนมาใหม่ก็เริ่มจากทักทาย
  void rest(bool resting);

  bool ready() const;
  bool voicing() const { return voicing_; }  // กำลังสร้างเสียงหรือท่าบนการ์ดจอ
  std::string trouble() const;  // ว่างคือไม่มีปัญหา
  Log log() const;
  void check() const;  // โยนข้อผิดพลาดของ thread

 private:
  class Thought;

  void run(std::stop_token stop);
  std::unique_ptr<Brain> open_brain();
  void forget_audience();  // เรื่องที่ค้างกับคนดูชุดก่อนไม่เกี่ยวกับคนที่จะมาใหม่
  std::optional<Comment> pick(double now);
  bool asked() const;    // มีคนรอคำตอบอยู่
  bool typed() const;    // คนที่รอนั้นพิมพ์เข้ามาจริง ไม่ใช่ลูกค้าจำลอง
  bool resting() const;
  void answer(const Comment& comment);
  void pitch(const Pitch& pitch);
  // เรื่องที่ถึงเวลาแล้วแม้มีคำถามรออยู่: เกมและคำขอบคุณ false คือยังไม่มี
  bool host_event();
  void ask_game();
  void tease();  // ชวนลุ้นระหว่างรอคนทาย
  void reveal_game();
  void thank(int hearts, int next);
  // พูดตามที่เจ้าของร้านเขียนไว้ทุกคำ คืนเวลาที่เริ่มได้ยิน 0 คือมีคนพิมพ์แทรกหรือคนดูออกหมดก่อน
  double recite(const std::string& text, std::optional<std::size_t> move);
  // ให้ตัวคิดพูดต่อจากเหตุการณ์ในไลฟ์ เลขใน request พูดได้ทั้งหมด
  void react(const std::string& request, std::string_view move);
  std::string safe_name(const std::string& name) const;
  // ถามตัวคิดแล้วพูดทีละประโยค question ว่างคือพูดขาย ซึ่งหยุดเมื่อมีคนถาม opening คือท่าของประโยคแรกเมื่อประโยคนั้นไม่บอกท่าเอง
  std::string talk(const std::string& request, const std::string& question, const std::string& prepared, Line line, std::optional<std::size_t> opening, Reply* reply);
  // วางท่าต่อจากเสียงที่อยู่ในคิว หรือตั้งแต่ start เมื่อรู้แล้ว
  void plan(std::optional<std::size_t> move, double seconds, double start = 0);
  // คืนเวลาที่จะเริ่มได้ยิน 0 คือไม่ได้พูด
  double say(const std::string& text, Line line, const Reply* reply);
  bool wait_turn(const Reply* reply);
  // เลิกพูดได้แล้วเมื่อไม่มีคนดู หรือมีเรื่องสำคัญกว่า reply ว่างคือกำลังพูดขาย ซึ่งหยุดเมื่อมีคนถาม ส่วนเกมและคำตอบหยุดเมื่อมีคนพิมพ์เข้ามาจริง
  bool unwanted(const Reply* reply) const;
  std::vector<Message> conversation(const std::string& request) const;

  std::atomic<bool> voicing_ = false;
  const Shop shop_;
  const Censor censor_;
  const Files files_;
  Speaker& speaker_;
  Talker& talker_;
  CueSheet& cues_;
  GameBoard& board_;
  std::unique_ptr<Brain> brain_;
  std::unique_ptr<Voice> voice_;
  std::unique_ptr<SpeechMotion> motion_;
  std::deque<Message> history_;
  std::mt19937 random_{std::random_device{}()};
  std::stop_token stop_;
  // ใช้ใน thread ของตัวเองเท่านั้น
  bool insisting_ = false;     // กำลังพูดเรื่องที่คำถามของคนดูจำลองแทรกไม่ได้
  std::string secret_;         // คำเฉลยที่ยังพูดไม่ได้
  std::size_t pitched_ = 0, games_ = 0;  // พูดขายและเปิดเกมไปแล้วกี่รอบ
  bool guessing_ = false, teased_ = false;
  double game_at_ = 0;         // เวลาเปิดเกมถัดไป หรือเฉลยเกมที่เปิดอยู่

  mutable std::mutex mutex_;
  std::condition_variable_any changed_;
  std::deque<Comment> comments_;
  std::optional<std::pair<int, int>> cheered_;  // หัวใจที่ครบแล้ว และเป้าต่อไป
  bool gpu_allowed_ = false, speech_allowed_ = false, ready_ = false, resting_ = false;
  std::string trouble_;
  Log log_;
  std::exception_ptr failure_;
  std::jthread thread_;  // ท้ายสุด จึงหยุดก่อนของอื่นถูกทำลาย
};

}  // namespace cloneface
