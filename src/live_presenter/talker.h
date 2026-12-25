#pragma once

#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "live_presenter/acting.h"
#include "live_presenter/gaze.h"
#include "live_presenter/speaker.h"
#include "live_presenter/voice.h"

namespace cloneface {

// หนึ่งประโยคที่พูด
struct Line {
  std::string caption;
  int comment = 0;          // ข้อความลูกค้าที่กำลังตอบ 0 คือไม่ได้ตอบใคร
  std::size_t product = 0;  // สินค้าที่พูดถึง เริ่มที่ 1 และ 0 คือไม่เจาะจง
  bool reading = false;     // กำลังอ่านข้อความของลูกค้า
  bool coaxing = false;     // กำลังอ้อนให้ซื้อ
};

// พูดออกลำโพงพร้อมท่าทางที่ตรงกับเสียง และดูมีชีวิตแม้ไม่ได้พูด: โยกตัวเบาๆ มองกล้อง เหลือบอ่านแชท
class Talker {
 public:
  explicit Talker(Speaker& speaker) : speaker_(speaker) {}

  // หน้านิ่งของท่าที่จะส่งมากับ say
  void set_neutral(const Motion& neutral);
  // ต่อท้ายสิ่งที่พูดอยู่ acts คือท่าละ 1/kSpeechRate วินาที คืนเวลาที่จะเริ่มได้ยิน
  double say(Sound sound, std::vector<Motion> acts, Line line);
  // อ่านแชทไปด้วยระหว่างคิดคำตอบ
  void watch_chat(bool on);

  // ประโยคที่กำลังได้ยิน
  std::optional<Line> line(double now) const;
  // ท่า ณ เวลา when ซึ่งล่วงหน้าได้ เรียกตามลำดับเวลาจาก thread เดียว
  Acting::Pose pose(double when);

 private:
  struct Scene {
    std::vector<Motion> acts;
    Line line;
  };

  Motion speaking(double when, Doing& doing);
  void live(Motion& motion, double when, float dt, Doing doing);

  Speaker& speaker_;
  mutable std::mutex mutex_;
  std::map<int, Scene> scenes_;  // ตามเลขของเสียง
  Motion neutral_;
  bool watching_ = false;

  int clip_ = 0;           // เสียงล่าสุดที่ pose ไปถึง
  double clip_start_ = 0;
  int acting_ = 0;         // เสียงที่ท่ามาจาก 0 คือหน้านิ่ง
  Motion shown_, jump_;    // ท่าล่าสุด และส่วนต่างตอนเปลี่ยนประโยคซึ่งค่อยๆ หายไป
  double jumped_at_ = 0;
  double posed_at_ = 0;
  Gaze gaze_;
};

}  // namespace cloneface
