#pragma once

#include <windows.h>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace cloneface {

constexpr int kSpeakerRate = 24000, kEarRate = 16000;

// เสียงหนึ่งประโยค ช่องเดียว
struct Sound {
  std::vector<std::int16_t> speaker;  // kSpeakerRate สำหรับลำโพง
  std::vector<float> ear;             // kEarRate สำหรับโมเดลที่ฟังเสียงแล้วขยับปาก
  double seconds() const { return static_cast<double>(speaker.size()) / kSpeakerRate; }
};

// ตัวสร้างเสียงพูด ทำงานในโปรแกรม Python แยก (voice_worker.py) ซึ่งปิดเองเมื่อโปรแกรมนี้จบไม่ว่าด้วยเหตุใด
class Voice {
 public:
  // รอจนพร้อมพูด ราว 10-30 วินาที reference คือเสียงต้นแบบ log เก็บข้อความของโปรแกรม Python
  Voice(const std::filesystem::path& python, const std::filesystem::path& worker, const std::filesystem::path& reference, const std::filesystem::path& log);

  // text มาจาก speakable ผลว่างเมื่อประโยคนั้นทำไม่ได้
  Sound say(const std::string& text);

 private:
  struct Close {
    void operator()(HANDLE handle) const { CloseHandle(handle); }
  };
  using Handle = std::unique_ptr<void, Close>;

  void start(const std::filesystem::path& python, const std::filesystem::path& worker, const std::filesystem::path& reference, const std::filesystem::path& log);
  void read(void* data, std::size_t bytes);

  std::filesystem::path log_;
  Handle job_, process_, input_, output_;
};

}  // namespace cloneface
