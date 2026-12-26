#include "live_presenter/game.h"

#include <algorithm>
#include <charconv>
#include <utility>

namespace cloneface {
namespace {

// คำรอบเลขข้อที่ไม่เปลี่ยนความหมาย คำที่มีคำอื่นซ่อนอยู่มาก่อน
constexpr std::string_view kAround[] = {"หมายเลข", "ขอตอบ", "ตอบ", "เลือก", "ข้อ", "เบอร์", "ทีม", "ครับ", "คับ", "ค่ะ", "คะ", "ค่า", "จ้า", "จ้ะ", "น้า", "นะ", " ", ".", "!", "\n"};

std::string without_politeness(std::string_view text) {
  std::string rest(text);
  for (const std::string_view word : kAround) {
    for (std::size_t at = rest.find(word); at != std::string::npos; at = rest.find(word, at)) rest.erase(at, word.size());
  }
  return rest;
}

}  // namespace

std::optional<std::size_t> choice_in(std::string_view text, const std::vector<std::string>& choices) {
  const std::string answer = without_politeness(text);
  if (answer.empty()) return std::nullopt;
  std::size_t number = 0;
  const auto [end, error] = std::from_chars(answer.data(), answer.data() + answer.size(), number);
  if (error == std::errc() && end == answer.data() + answer.size() && number >= 1 && number <= choices.size()) return number;
  for (std::size_t i = 0; i < choices.size(); ++i) {
    if (answer == without_politeness(choices[i])) return i + 1;
  }
  return std::nullopt;
}

void GameBoard::open(Game game, double start, double end) {
  const std::scoped_lock lock(mutex_);
  game_ = std::move(game);
  start_ = start;
  end_ = end;
  revealed_at_ = 0;
  votes_.clear();
}

void GameBoard::reveal(double start, double end) {
  const std::scoped_lock lock(mutex_);
  revealed_at_ = start;
  end_ = end;
}

void GameBoard::close() {
  const std::scoped_lock lock(mutex_);
  game_.reset();
  votes_.clear();
}

bool GameBoard::vote(const std::string& name, std::string_view text, double now) {
  const std::scoped_lock lock(mutex_);
  if (!game_ || now < start_ || now > end_ || (revealed_at_ > 0 && now >= revealed_at_)) return false;
  const std::optional<std::size_t> choice = choice_in(text, game_->choices);
  if (!choice) return false;
  std::erase_if(votes_, [&name](const Vote& vote) { return vote.name == name; });
  votes_.push_back({name, *choice});
  return true;
}

std::vector<GameBoard::Vote> GameBoard::votes() const {
  const std::scoped_lock lock(mutex_);
  return votes_;
}

std::optional<GameBoard::View> GameBoard::view(double now) const {
  const std::scoped_lock lock(mutex_);
  if (!game_ || now < start_ || now > end_) return std::nullopt;
  View view{*game_, std::vector<int>(game_->choices.size(), 0), revealed_at_ > 0 && now >= revealed_at_};
  for (const Vote& vote : votes_) ++view.counts[vote.choice - 1];
  return view;
}

}  // namespace cloneface
