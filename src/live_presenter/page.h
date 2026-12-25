#pragma once

#include <memory>
#include <opencv2/core.hpp>
#include <string>

#include "live_presenter/canvas.h"
#include "live_presenter/script.h"

namespace cloneface {

const cv::Rect2f kPresenterArea(0, 0, 1080, 640);  // ช่องพิธีกร

// วาดทุกอย่างบนจอนอกจากภาพพิธีกร ช่องพิธีกรโปร่งใส
class Page {
 public:
  Page();
  ~Page();

  // notice คือข้อความสถานะทับมุมล่างของช่องพิธีกร ว่างคือไม่มี ผลเป็น BGRA ที่คูณ alpha แล้ว
  cv::Mat draw(const Script& script, const Step& step, float progress, const std::string& notice, cv::Size pixels);
  // มีแต่ข้อความสถานะที่มุมซ้ายล่าง สำหรับตอนที่พิธีกรเต็มหน้าต่าง
  cv::Mat draw_notice(const std::string& notice, cv::Size pixels);

 private:
  struct Board;
  std::unique_ptr<Board> canvas_;
};

}  // namespace cloneface
