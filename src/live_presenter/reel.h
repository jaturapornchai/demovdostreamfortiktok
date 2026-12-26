#pragma once

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <opencv2/core.hpp>
#include <stop_token>
#include <vector>

namespace cloneface {

// ภาพทุกภาพของวิดีโอหนึ่งตอน หยิบภาพไหนก็ได้ทันที
// แกะวิดีโอครั้งเดียวแล้วเก็บเป็นไฟล์ .reel ไว้ข้างกัน ครั้งต่อไปจึงเปิดได้เลยและภาพไม่ต้องค้างในหน่วยความจำ
class Reel {
 public:
  // แกะใหม่เองเมื่อวิดีโอเปลี่ยน ถูกสั่งหยุดระหว่างแกะจะได้ Reel ว่าง
  Reel(const std::filesystem::path& film, std::stop_token stop);

  int pictures() const { return pictures_; }
  cv::Mat picture(int index);  // BGR
  // ภาพย่อของทุกจุดที่ห่างกัน MovePlanner::kGrid ภาพ
  std::vector<cv::Mat> spots();

 private:
  bool open(const std::filesystem::path& file, const std::filesystem::path& film);
  cv::Mat image(int index);

  std::ifstream stream_;
  int pictures_ = 0;
  std::vector<std::uint64_t> starts_;  // ของภาพทุกภาพ แล้วภาพย่อ แล้วจุดจบไฟล์
};

}  // namespace cloneface
