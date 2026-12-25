#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace cloneface {

// เว็บของไลฟ์ รับการต่อจากเครื่องนี้เท่านั้น ส่งไฟล์ของหน้าเว็บ แล้วส่งภาพ เสียง และเหตุการณ์ให้ทุกหน้าที่เปิดอยู่
class LiveFeed {
 public:
  // เลขต้องตรงกับ web/lib/feed.ts
  enum class Kind : std::uint32_t { kPicture = 1, kSound = 2, kNews = 3, kKeyPicture = 4 };  // H.264, PCM 16 บิต, JSON, H.264 ที่เริ่มถอดรหัสได้
  struct File {
    std::string type, bytes;
  };
  using Files = std::map<std::string, File>;  // path เช่น /index.html
  // ที่หน้าเว็บส่งมาทาง POST /live/<name>
  struct Order {
    std::string name, text;
    bool owner = true;  // false คือมาจากคนดูทั่วไป
  };
  // ทางเข้าของคนดูทั่วไป ตัวส่งต่อของเว็บสาธารณะต่อเข้ามาที่ port นี้บนเครื่องเดียวกัน
  struct Public {
    int port;
    std::string site;  // เช่น https://live.example.com
  };
  // มีไลฟ์เปิดอยู่แล้วที่พอร์ตเดียวกัน
  struct AlreadyOpen : std::runtime_error {
    using runtime_error::runtime_error;
  };

  LiveFeed(int port, Files files, std::optional<Public> open_to = {});
  ~LiveFeed();

  // when คือเวลาของ now_seconds ที่ควรเห็นหรือได้ยิน
  void send(Kind kind, double when, std::vector<std::uint8_t> bytes);
  std::vector<Order> take_orders();
  int viewers() const;
  int arrivals() const;  // เปิดเข้ามากี่ครั้งแล้ว
  bool needs_key() const;  // มีหน้าที่เพิ่งเปิดหรือรับไม่ทัน รอ kKeyPicture อยู่

 private:
  class Server;
  std::unique_ptr<Server> server_;
};

LiveFeed::File read_file(const std::filesystem::path& path);
// ไฟล์ทั้งหมดในโฟลเดอร์ที่ Next.js สร้าง index.html อยู่ที่ / ด้วย
LiveFeed::Files read_site(const std::filesystem::path& folder);

}  // namespace cloneface
