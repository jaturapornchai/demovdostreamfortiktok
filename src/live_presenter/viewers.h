#pragma once

#include <filesystem>
#include <optional>
#include <random>
#include <string>
#include <vector>

#include "live_presenter/host.h"

namespace cloneface {

// คนดูจำลองสำหรับทดลอง ทักทายและถามเป็นระยะแบบไม่สม่ำเสมอ
class Viewers {
 public:
  explicit Viewers(const std::filesystem::path& file);

  // ข้อความใหม่ถ้าถึงเวลา id ยังเป็น 0
  std::optional<Comment> next(double now);
  // คำตอบของเกมที่มี choices ข้อ
  Comment vote(double now, std::size_t choices);
  // จำนวนคนดูที่ค่อยๆ เปลี่ยน
  int watching(double now);

 private:
  const std::string& pick(const std::vector<std::string>& choices, std::vector<std::size_t>& recent);

  std::vector<std::string> names_, questions_, chatter_;
  std::vector<std::size_t> recent_names_, recent_questions_, recent_chatter_;
  std::mt19937 random_{std::random_device{}()};
  double next_at_ = 0, counted_at_ = 0;
  int watching_ = 24;
};

}  // namespace cloneface
