#include "live_presenter/speaker.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>

#include "core/desktop.h"
#include "live_presenter/voice.h"

namespace cloneface {
namespace {

constexpr std::int64_t kBlock = kSpeakerRate / 20;  // ตัวอย่างเสียงต่อช่วง
constexpr double kLead = 0.3;  // วินาที ส่งก่อนได้ยินเท่านี้ ผู้รับสะดุดไปบ้างเสียงก็ไม่ขาด
static_assert(kLead + static_cast<double>(kBlock) / kSpeakerRate < Speaker::kSettled, "ส่งไปแล้วต้องไม่เปลี่ยน");

}  // namespace

Speaker::Speaker(Outlet outlet) : outlet_(std::move(outlet)), origin_(now_seconds()), thread_([this](std::stop_token stop) { run(stop); }) {}

double Speaker::heard_at(std::int64_t sample) const { return origin_ + static_cast<double>(sample) / kSpeakerRate; }
std::int64_t Speaker::sample_at(double when) const { return std::llround((when - origin_) * kSpeakerRate); }

Speaker::Turn Speaker::play(std::vector<std::int16_t> samples) {
  const std::scoped_lock lock(mutex_);
  const std::int64_t start = std::max({sample_at(now_seconds() + kSettled), sent_, clips_.empty() ? 0 : clips_.back().end()});
  clips_.push_back({++last_, start, std::move(samples)});
  return {last_, heard_at(start)};
}

void Speaker::drop_waiting() {
  const std::scoped_lock lock(mutex_);
  const std::int64_t settled = std::max(sent_, sample_at(now_seconds() + kSettled));
  std::erase_if(clips_, [settled](const Clip& clip) { return clip.start > settled; });
}

std::optional<Speaker::Playing> Speaker::playing(double when) const {
  const std::scoped_lock lock(mutex_);
  const std::int64_t sample = sample_at(when);
  for (const Clip& clip : clips_) {
    if (sample >= clip.start && sample < clip.end()) return Playing{clip.id, when - heard_at(clip.start)};
  }
  return std::nullopt;
}

double Speaker::remaining() const {
  const std::scoped_lock lock(mutex_);
  return clips_.empty() ? 0 : std::max(0.0, heard_at(clips_.back().end()) - now_seconds());
}

std::size_t Speaker::waiting() const {
  const std::scoped_lock lock(mutex_);
  const std::int64_t now = sample_at(now_seconds());
  return static_cast<std::size_t>(std::count_if(clips_.begin(), clips_.end(), [now](const Clip& clip) { return clip.start > now; }));
}

void Speaker::run(std::stop_token stop) {
  while (!stop.stop_requested()) {
    {
      const std::scoped_lock lock(mutex_);
      while (sent_ < sample_at(now_seconds() + kLead)) send_block();
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
}

void Speaker::send_block() {
  const std::int64_t begin = sent_;
  sent_ += kBlock;
  std::array<std::int16_t, kBlock> block{};
  bool speaking = false;
  for (const Clip& clip : clips_) {
    const std::int64_t first = std::max(clip.start, begin), last = std::min(clip.end(), sent_);
    if (first >= last) continue;
    std::copy(clip.samples.begin() + (first - clip.start), clip.samples.begin() + (last - clip.start), block.begin() + (first - begin));
    speaking = true;
  }
  while (!clips_.empty() && clips_.front().end() < begin - kSpeakerRate) clips_.pop_front();  // ที่ส่งแล้วยังไม่ได้ยินทันที
  if (speaking && outlet_) outlet_(heard_at(begin), block);
}

}  // namespace cloneface
