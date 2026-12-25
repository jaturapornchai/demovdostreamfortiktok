#include "live_presenter/live_show.h"

#include <windows.h>

#include <shellapi.h>
#include <timeapi.h>

#include <glad/glad.h>

#include <GLFW/glfw3.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <format>
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>
#include <numbers>
#include <opencv2/imgcodecs.hpp>
#include <optional>
#include <random>
#include <span>
#include <stdexcept>
#include <thread>

#include "build_head/gpu.h"
#include "core/desktop.h"
#include "core/text.h"
#include "live_presenter/host.h"
#include "live_presenter/live_feed.h"
#include "live_presenter/painter.h"
#include "live_presenter/screen.h"
#include "live_presenter/video_encoder.h"
#include "live_presenter/viewers.h"

namespace cloneface {
namespace {

namespace fs = std::filesystem;

constexpr int kPort = 8110;  // เลขเดียวกับใน web/next.config.ts
constexpr int kPublicPort = 8111;  // ตัวส่งต่อของเว็บสาธารณะต่อเข้ามาที่นี่
constexpr std::size_t kLongestTyped = 200, kLongestName = 20, kChatsKept = 12;
const cv::Size kPicture{1080, 1920};
constexpr int kRate = 60;  // ภาพต่อวินาทีที่ส่งไปหน้าเว็บ
constexpr double kFrame = 1.0 / kRate;
constexpr double kBetweenKeys = 0.5;  // วินาที ภาพที่เริ่มถอดรหัสได้ใหญ่กว่าภาพอื่นหลายเท่า คนเข้าพร้อมกันหลายคนใช้ภาพเดียวกัน
constexpr double kEarly = 0.1;       // ส่งภาพก่อนถึงเวลาเห็นเท่านี้ เผื่อบีบอัดและเดินทาง
static_assert(Painter::kAhead < Speaker::kSettled, "วาดปากไปแล้วเสียงต้องไม่เปลี่ยน");
static_assert(kEarly + Painter::kBeat <= Painter::kReady + 1e-9, "ภาพต้องพร้อมก่อนถูกหยิบ");
constexpr double kLeft = 60, kNobody = 600;  // วินาที ปิดเองเมื่อทุกหน้าปิดไปนานเท่านี้ หรือไม่มีใครเปิดเลย
constexpr int kPhotos = 6;  // ภาพที่โหมดตรวจบันทึก

std::wstring address() { return std::format(L"http://localhost:{}/", kPort); }
void open_browser() { ShellExecuteW(nullptr, L"open", address().c_str(), nullptr, nullptr, SW_SHOWNORMAL); }

// จากไฟล์ .env ก่อน แล้ว environment ของเครื่องซึ่งอาจเป็นคีย์ของโปรแกรมอื่น ว่างคือไม่มี
std::string setting(const fs::path& root, const std::string& name) {
  std::ifstream file(root / ".env");
  for (std::string line; std::getline(file, line);) {
    if (!line.starts_with(name + "=")) continue;
    line.erase(0, name.size() + 1);
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
    if (!line.empty()) return line;
  }
  char* value = nullptr;
  std::size_t length = 0;
  if (_dupenv_s(&value, &length, name.c_str()) != 0 || value == nullptr) return "";
  const std::string result = value;
  free(value);
  return result;
}

Host::Files files_of(const fs::path& root) {
  const std::string python = setting(root, "VOICE_PYTHON");
  if (python.empty()) throw std::runtime_error("ยังไม่ได้ตั้ง VOICE_PYTHON ในไฟล์ .env (python.exe ที่ลง OmniVoice ไว้) ดูตัวอย่างใน .env.example");
  fs::create_directories(root / "out");
  return {root / "models/ditto", wide(python), root / "src/live_presenter/voice_worker.py", root / "shop/voice.wav", root / "out/voice.log",
          {wide(setting(root, "QWEN_ENGINE")), wide(setting(root, "QWEN_MODEL")), root / "out"}};
}

// ข้อความจากหน้าเว็บ ตัดอักขระควบคุมและส่วนที่ยาวเกิน ว่างคือไม่มีอะไรให้อ่าน
std::string typed_text(const std::string& bytes, std::size_t longest) {
  std::wstring text = wide(bytes);
  std::replace_if(text.begin(), text.end(), [](wchar_t c) { return c < L' ' || c == 0x7F; }, L' ');
  if (text.size() > longest) text.resize(IS_HIGH_SURROGATE(text[longest - 1]) ? longest - 1 : longest);
  const std::size_t first = text.find_first_not_of(L' ');
  return first == std::wstring::npos ? "" : narrow(text.substr(first, text.find_last_not_of(L' ') - first + 1));
}

// เว็บสาธารณะที่ให้คนอื่นดูได้ ว่างคือดูได้เฉพาะเครื่องนี้
std::optional<LiveFeed::Public> public_site(const fs::path& root) {
  const std::string site = setting(root, "PUBLIC_SITE");
  if (site.empty()) return std::nullopt;
  if (!site.starts_with("https://") || site.find('/', 8) != std::string::npos) throw std::runtime_error("PUBLIC_SITE ใน .env ต้องเป็นแบบ https://live.example.com ไม่มีอะไรต่อท้าย");
  return LiveFeed::Public{kPublicPort, site};
}

// หน้าเว็บกับข้อมูลร้านที่หน้าเว็บใช้
LiveFeed::Files site_of(const fs::path& root, const Shop& shop) {
  LiveFeed::Files files = read_site(root / "web/out");
  files["/live/host"] = read_file(shop.host_picture);
  nlohmann::json products = nlohmann::json::array();
  for (const Product& product : shop.products) {
    products.push_back({{"name", product.name}, {"short", product.short_name}, {"price", product.price}});
    files[std::format("/live/product-{}", products.size())] = read_file(product.picture);
  }
  files["/live/shop"] = {"application/json", nlohmann::json{{"name", shop.name}, {"filmed", !shop.films.empty()}, {"products", products}}.dump()};
  return files;
}

std::vector<fs::path> files_of(const std::vector<Film>& films) {
  std::vector<fs::path> files;
  for (const Film& film : films) files.push_back(film.file);
  return files;
}

// นาฬิกาของ sleep ละเอียดพอให้ภาพออกตรงจังหวะ
struct FineClock {
  FineClock() { timeBeginPeriod(1); }
  ~FineClock() { timeEndPeriod(1); }
  FineClock& operator=(const FineClock&) = delete;
};

class LiveShow {
 public:
  LiveShow(const fs::path& root, const LiveOptions& options)
      : options_(options),
        shop_(load_shop(root / "shop")),
        customer_(typed_text(setting(root, "CUSTOMER_NAME"), kLongestName)),
        public_(public_site(root)),
        crowd_(root / "shop/viewers.json"),
        feed_(kPort, site_of(root, shop_), public_),
        canvas_(GL_RGBA8, kPicture, 1),
        target_({&canvas_}),
        speaker_([this](double when, std::span<const std::int16_t> samples) { send_sound(when, samples); }),
        talker_(speaker_),
        host_(shop_, files_of(root), speaker_, talker_),
        painter_(root / "models", {shop_.host_picture}, [this](double when) { return talker_.pose(when); }, files_of(shop_.films)),
        encoder_({kPicture, kRate}, [this](VideoEncoder::Picture picture) { send_picture(std::move(picture)); }) {
    screen_.set_picture(cv::imread(shop_.host_picture.string()));
    painter_.choose(0);
  }

  int run() {
    if (options_.open) open_browser();
    for (double next = now_seconds(); !closed_ && !abandoned(now_seconds());) {
      glfwPollEvents();  // หน้าต่างที่ซ่อนอยู่ก็ต้องตอบ Windows
      painter_.check();
      host_.check();
      encoder_.check();
      const double now = now_seconds();
      follow_orders();
      follow_show(now);
      take_face(next + kEarly);
      if (feed_.viewers() > 0 || checking()) show(next + kEarly);
      if (checking() && checked(now)) return 0;
      next = std::max(next + kFrame, now_seconds() - kFrame);
      std::this_thread::sleep_for(std::chrono::duration<double>(next - now_seconds()));
    }
    return checking() ? 1 : 0;
  }

 private:
  bool checking() const { return !options_.check.empty(); }

  // ---------- หน้าเว็บ ----------

  void follow_orders() {
    if (feed_.viewers() == 0) entered_ = false;
    for (const LiveFeed::Order& order : feed_.take_orders()) {
      if (order.name == "say") say(order);
      if (order.name == "crowd") crowded_ = order.text == "1";
      if (order.name == "enter") entered_ = true;
      if (order.name == "close") closed_ = true;
    }
  }

  // เปิดเบราว์เซอร์ให้แล้วไม่มีใครดูอยู่
  bool abandoned(double now) {
    if (feed_.viewers() > 0) seen_at_ = now;
    return options_.open && !public_ && now - (seen_at_ > 0 ? seen_at_ : started_) > (seen_at_ > 0 ? kLeft : kNobody);
  }

  void send_sound(double when, std::span<const std::int16_t> samples) {
    std::vector<std::uint8_t> bytes(samples.size_bytes());
    std::memcpy(bytes.data(), samples.data(), bytes.size());
    feed_.send(LiveFeed::Kind::kSound, when, std::move(bytes));
  }

  void send_picture(VideoEncoder::Picture picture) {
    sent_bytes_ += picture.bytes.size();
    feed_.send(picture.key ? LiveFeed::Kind::kKeyPicture : LiveFeed::Kind::kPicture, picture.when, std::move(picture.bytes));
  }

  // ส่งเมื่อมีอะไรเปลี่ยน หรือมีหน้าเว็บเปิดเข้ามาใหม่
  void send_news(double now, nlohmann::json news) {
    const int arrivals = feed_.arrivals();
    if (arrivals == told_arrivals_ && news == told_) return;
    const std::string text = news.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
    feed_.send(LiveFeed::Kind::kNews, now, {text.begin(), text.end()});
    told_arrivals_ = arrivals;
    told_ = std::move(news);
  }

  // ---------- แชท ----------

  void receive(Comment comment) {
    comment.id = ++last_id_;
    chats_.push_back({{"id", comment.id}, {"name", comment.name}, {"text", comment.text}, {"mine", comment.kind == Comment::Kind::kTyped}});
    if (chats_.size() > kChatsKept) chats_.erase(chats_.begin());
    host_.hear(std::move(comment));
  }

  // บรรทัดแรกคือชื่อ ที่เหลือคือข้อความ
  void say(const LiveFeed::Order& order) {
    const std::size_t line = order.text.find('\n');
    const std::string name = line == std::string::npos ? "" : typed_text(order.text.substr(0, line), kLongestName);
    send(name.empty() && order.owner ? customer_ : name, typed_text(line == std::string::npos ? order.text : order.text.substr(line + 1), kLongestTyped));
  }

  void send(const std::string& name, const std::string& text) {
    if (!text.empty()) receive({0, name.empty() ? "ลูกค้า" : name, text, Comment::Kind::kTyped, now_seconds()});
  }

  // ---------- สิ่งที่เห็น ----------

  void follow_show(double now) {
    const bool drawing = painter_.state() == Painter::State::kActing;
    if (drawing) host_.allow_gpu();
    const bool ready = drawing && host_.ready(), watched = entered_ || checking();
    if (ready && ready_at_ == 0) ready_at_ = now;
    host_.rest(!watched);
    painter_.rest(feed_.viewers() == 0 && !checking());
    painter_.yield(host_.voicing());
    if (ready && watched && crowded_) {
      if (std::optional<Comment> comment = crowd_.next(now)) receive(std::move(*comment));
      if (now > next_heart_) {
        next_heart_ = now + between(0.3f, 3.5f);
        ++hearts_;
      }
    }
    const std::optional<Line> line = talker_.line(now);
    if (line && line->product > 0) product_ = line->product;
    send_news(now, {{"ready", ready},
                    {"notice", notice(ready)},
                    {"watching", crowded_ && ready ? crowd_.watching(now) : feed_.viewers()},
                    {"hearts", hearts_},
                    {"crowd", crowded_},
                    {"product", product_},
                    {"answering", line ? line->comment : 0},
                    {"caption", line ? line->caption : ""},
                    {"chats", chats_}});
  }

  std::string notice(bool ready) const {
    if (!painter_.trouble().empty()) return painter_.trouble();
    return ready ? host_.trouble() : "กำลังเตรียมไลฟ์ ราวครึ่งนาที…";
  }

  // หยิบภาพถัดไปมาก่อน แล้วค่อยๆ เปลี่ยนจากภาพก่อนไปหา หน้าเว็บที่เร็วกว่าการวาดจึงยังเห็นลื่น
  void take_face(double when) {
    const std::optional<Painter::Frame> painted = painter_.take(when + Painter::kBeat);
    if (!painted) return;
    screen_.set_face(painted->face);
    if (painted->film) host_.see(shop_.films[*painted->film].name);
    face_at_ = painted->seconds;
    ++painted_;
    painting_ += painted->paint_ms;
    gaps_.push_back(when - taken_at_);
    delays_.push_back(when + Painter::kBeat - face_at_);
    taken_at_ = when;
  }

  void show(double when) {
    screen_.begin(canvas_.size(), target_.id());
    screen_.draw_person({0, 0, static_cast<float>(canvas_.size().width), static_cast<float>(canvas_.size().height)}, 1.03f, liveliness(when),
                        static_cast<float>(std::clamp(1 - (face_at_ - when) / Painter::kBeat, 0.0, 1.0)));
    picture_ = screen_.snapshot();
    const bool key = feed_.needs_key() && when > key_at_ + kBetweenKeys;
    if (key) key_at_ = when;
    encoder_.encode(picture_, when, key);
  }

  // กล้องกับร่างกายไม่เคยนิ่งสนิท
  Liveliness liveliness(double now) {
    const auto wave = [now](double seconds, double phase) { return static_cast<float>(std::sin(2 * std::numbers::pi * now / seconds + phase)); };
    Liveliness result;
    result.seated = true;
    result.sway = {1.6f * wave(8.3, 0) + 0.7f * wave(3.1, 1), 1.2f * wave(6.7, 2) + 0.5f * wave(2.3, 0)};
    result.breath = shop_.films.empty() ? 1.2f * (1 + wave(3.6, 0) + 0.25f * wave(11, 1)) : 0;  // คนในวิดีโอหายใจเอง
    result.grain = 0.016f;
    result.seed = between(0, 1);
    return result;
  }

  float between(float low, float high) { return std::uniform_real_distribution<float>(low, high)(random_); }

  // ---------- โหมดตรวจ ----------

  // true เมื่อครบเวลาและรายงานแล้ว
  bool checked(double now) {
    if (ready_at_ == 0) {
      if (now - started_ > 180) throw std::runtime_error("เตรียมไลฟ์นานเกิน 3 นาที");
      painted_ = 0;
      painting_ = 0;
      sent_bytes_ = 0;
      gaps_.clear();
      delays_.clear();
      return false;
    }
    ++shown_;
    const Host::Log log = host_.log();
    const std::size_t answered = static_cast<std::size_t>(std::count_if(log.replies.begin(), log.replies.end(), [](const Host::Reply& r) { return r.comment.kind == Comment::Kind::kTyped; }));
    if (asked_ < options_.asks.size() && answered == asked_ && now > ready_at_ + 5) send(customer_, options_.asks[asked_++]);
    if (now - ready_at_ < options_.seconds * (photos_ + 1) / kPhotos) return false;
    fs::path file = options_.check;
    if (!cv::imwrite((file.parent_path() / std::format("{}_{}{}", file.stem().string(), ++photos_, file.extension().string())).string(), picture_)) {
      throw std::runtime_error("บันทึกภาพไม่ได้: " + options_.check);
    }
    if (photos_ < kPhotos) return false;
    report(log, now - ready_at_);
    return true;
  }

  void report(const Host::Log& log, double seconds) const {
    std::cout << std::format("พร้อมใน {:.0f} วินาที, ส่ง {:.1f} ภาพ/วินาที {:.1f} MB/วินาที, พิธีกร {:.1f} ภาพ/วินาที วาดภาพละ {:.0f} ms\n", ready_at_ - started_, shown_ / seconds,
                             static_cast<double>(sent_bytes_) / 1e6 / seconds, painted_ / seconds, painting_ / std::max(1, painted_));
    const auto common = [](std::vector<double> values) {  // 19 ใน 20 ไม่เกินค่านี้
      std::sort(values.begin(), values.end());
      return values.empty() ? 0 : 1000 * values[values.size() * 19 / 20];
    };
    std::cout << std::format("ภาพห่างกันไม่เกิน {:.0f} ms ช้ากว่ากำหนดไม่เกิน {:.0f} ms\n", common(gaps_), common(delays_));
    const double count = std::max(1, log.sentences);
    std::cout << std::format("พูด {} ประโยค ยาวเฉลี่ย {:.1f} วิ สร้างเสียง {:.2f} วิ สร้างท่า {:.2f} วิ\n", log.sentences, log.spoken / count, log.voicing / count, log.acting / count);
    for (const Host::Reply& reply : log.replies) {
      std::cout << std::format("{}: {}\n  เริ่มอ่านใน {:.1f} วิ เริ่มตอบใน {:.1f} วิ: {}\n", reply.comment.name, reply.comment.text,
                               reply.reading > 0 ? reply.reading - reply.comment.seconds : 0, reply.answering - reply.comment.seconds, reply.answer);
    }
    std::cout << std::format("ถามตัวคิด {} ครั้ง token: จำไว้แล้ว {} ใหม่ {} เขียน {}\n", log.asked, log.usage.cached, log.usage.fresh, log.usage.written);
    for (const std::string& sentence : log.refused) std::cout << "ไม่ให้พูด: " << sentence << "\n";
    if (!host_.trouble().empty()) std::cout << "ปัญหา: " << host_.trouble() << "\n";
  }

  const LiveOptions options_;
  const Shop shop_;
  const std::string customer_;  // ชื่อเจ้าของไลฟ์ตอนพิมพ์ถามเอง
  const std::optional<LiveFeed::Public> public_;
  const FineClock clock_;
  Viewers crowd_;
  LiveFeed feed_;
  Gpu gpu_;  // ต้องอยู่ก่อนของทุกอย่างบนการ์ดจอ
  GpuTexture canvas_;
  GpuTarget target_;
  Screen screen_;
  Speaker speaker_;
  Talker talker_;
  Host host_;
  Painter painter_;

  bool closed_ = false, entered_ = false, crowded_ = true;  // กดเข้าดูไลฟ์แล้ว และเปิดคนดูจำลองอยู่
  double seen_at_ = 0;  // มีหน้าเว็บเปิดอยู่ครั้งล่าสุด
  nlohmann::json told_, chats_ = nlohmann::json::array();
  int told_arrivals_ = 0, last_id_ = 0, hearts_ = 0;
  std::size_t product_ = 1;
  double face_at_ = 0;  // หน้าล่าสุดควรเห็นเต็มที่เมื่อไร
  double key_at_ = 0;   // ขอภาพที่เริ่มถอดรหัสได้ครั้งล่าสุด
  double next_heart_ = 0;
  std::mt19937 random_{std::random_device{}()};

  const double started_ = now_seconds();
  double ready_at_ = 0;
  int shown_ = 0, painted_ = 0, photos_ = 0;
  double painting_ = 0, taken_at_ = 0;
  std::vector<double> gaps_, delays_;  // วินาที ของภาพพิธีกรแต่ละภาพ
  std::size_t asked_ = 0;
  cv::Mat picture_;
  std::atomic<std::size_t> sent_bytes_ = 0;
  VideoEncoder encoder_;  // ท้ายสุด จึงหยุดก่อนของอื่นถูกทำลาย
};

}  // namespace

int run_live(const fs::path& root, const LiveOptions& options) {
  try {
    return LiveShow(root, options).run();
  } catch (const LiveFeed::AlreadyOpen&) {
    if (!options.open) throw;
    open_browser();  // เปิดซ้ำคืออยากเห็นไลฟ์ที่เปิดอยู่แล้ว
    return 0;
  }
}

}  // namespace cloneface
