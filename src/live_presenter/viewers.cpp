#include "live_presenter/viewers.h"

#include <algorithm>
#include <format>
#include <fstream>
#include <iterator>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace cloneface {
namespace {

constexpr double kFewest = 4, kMost = 13;  // วินาทีระหว่างข้อความ
constexpr double kQuestions = 0.45;        // ที่เหลือเป็นคำทักทาย

}  // namespace

Viewers::Viewers(const std::filesystem::path& file) {
  std::ifstream stream(file);
  if (!stream) throw std::runtime_error("เปิดไฟล์ shop/viewers.json ไม่ได้");
  try {
    const nlohmann::json json = nlohmann::json::parse(stream);
    names_ = json.at("names");
    questions_ = json.at("questions");
    chatter_ = json.at("chatter");
  } catch (const nlohmann::json::exception& error) {
    throw std::runtime_error(std::string("ข้อมูลใน shop/viewers.json ไม่ถูกต้อง: ") + error.what());
  }
  if (names_.empty() || questions_.empty() || chatter_.empty()) throw std::runtime_error("shop/viewers.json ต้องมี names, questions และ chatter");
}

// ไม่ซ้ำกับครึ่งหนึ่งล่าสุด
const std::string& Viewers::pick(const std::vector<std::string>& choices, std::vector<std::size_t>& recent) {
  std::size_t choice = 0;
  do {
    choice = std::uniform_int_distribution<std::size_t>(0, choices.size() - 1)(random_);
  } while (std::find(recent.begin(), recent.end(), choice) != recent.end());
  recent.push_back(choice);
  if (recent.size() > choices.size() / 2) recent.erase(recent.begin());
  return choices[choice];
}

std::optional<Comment> Viewers::next(double now) {
  const double wait = std::uniform_real_distribution<>(kFewest, kMost)(random_);
  if (next_at_ == 0) next_at_ = now + wait / 2;
  if (now < next_at_) return std::nullopt;
  next_at_ = now + wait;
  const bool question = std::bernoulli_distribution(kQuestions)(random_);
  Comment comment;
  comment.name = pick(names_, recent_names_);
  comment.text = question ? pick(questions_, recent_questions_) : pick(chatter_, recent_chatter_);
  comment.kind = question ? Comment::Kind::kQuestion : Comment::Kind::kChatter;
  comment.seconds = now;
  return comment;
}

Comment Viewers::vote(double now, std::size_t choices) {
  constexpr const char* kWays[] = {"{}", "ข้อ {}", "{} ค่ะ", "ตอบ {}", "{} ครับ"};
  const std::size_t choice = std::uniform_int_distribution<std::size_t>(1, choices)(random_);
  const char* way = kWays[std::uniform_int_distribution<std::size_t>(0, std::size(kWays) - 1)(random_)];
  return {0, pick(names_, recent_names_), std::vformat(way, std::make_format_args(choice)), Comment::Kind::kChatter, now};
}

int Viewers::watching(double now) {
  if (now - counted_at_ > 3) {
    counted_at_ = now;
    watching_ = std::clamp(watching_ + std::uniform_int_distribution<>(-2, 3)(random_), 12, 60);
  }
  return watching_;
}

}  // namespace cloneface
