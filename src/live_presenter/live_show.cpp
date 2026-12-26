#include "live_presenter/live_show.h"

#include <windows.h>

#include <shellapi.h>
#include <timeapi.h>

#include <glad/glad.h>

#include <GLFW/glfw3.h>

#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <format>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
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
#include "live_presenter/audience.h"
#include "live_presenter/framing.h"
#include "live_presenter/game.h"
#include "live_presenter/host.h"
#include "live_presenter/live_feed.h"
#include "live_presenter/moves.h"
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
constexpr double kReopen = 15;  // วินาที รอก่อนลองเปิดโมเดลใหม่หลังล้ม
constexpr int kPhotos = 6;  // ภาพที่โหมดตรวจบันทึก
constexpr int kFirstGoal = 50, kGoalStep = 100;  // หัวใจที่ครบแล้วพิธีกรขอบคุณ
constexpr int kMostHearts = 20;                  // ที่คนดูทุกคนรวมกันกดได้ใน 1 วินาที
constexpr double kNoteShown = 4;                 // วินาที
constexpr std::size_t kMostSimulatedVotes = 9;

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

// นาฬิกาของ sleep ละเอียดพอให้ภาพออกตรงจังหวะ
struct FineClock {
  FineClock() { timeBeginPeriod(1); }
  ~FineClock() { timeEndPeriod(1); }
  FineClock& operator=(const FineClock&) = delete;
};

// โมเดลทั้งหมด ใช้ RAM ราว 25 GB และการ์ดจอเกือบเต็ม จึงมีเฉพาะตอนมีคนดู
struct Models {
  Host host;
  Painter painter;
};

class LiveShow {
 public:
  LiveShow(const fs::path& root, const LiveOptions& options)
      : options_(options),
        root_(root),
        shop_(load_shop(root / "shop")),
        customer_(typed_text(setting(root, "CUSTOMER_NAME"), kLongestName)),
        public_(public_site(root)),
        crowd_(root / "shop/viewers.json"),
        feed_(kPort, site_of(root, shop_), public_),
        canvas_(GL_RGBA8, kPicture, 1),
        target_({&canvas_}),
        speaker_([this](double when, std::span<const std::int16_t> samples) { send_sound(when, samples); }),
        talker_(speaker_),
        encoder_({kPicture, kRate}, [this](VideoEncoder::Picture picture) { send_picture(std::move(picture)); }) {
    screen_.set_picture(cv::imread(shop_.host_picture.string()));
    files_of(root_);  // ตั้งค่าไม่ครบให้รู้ตั้งแต่เปิด ไม่ใช่ตอนมีคนดู
  }

  int run() {
    if (options_.open) open_browser();
    for (double next = now_seconds(); !closed_ && !abandoned(now_seconds());) {
      glfwPollEvents();  // หน้าต่างที่ซ่อนอยู่ก็ต้องตอบ Windows
      encoder_.check();
      const double now = now_seconds();
      follow_audience(now);
      follow_orders();
      follow_show(now);
      take_face(next + kEarly);
      if (audience_.looking() || checking()) show(next + kEarly);
      if (checking() && checked(now)) return 0;
      next = std::max(next + kFrame, now_seconds() - kFrame);
      std::this_thread::sleep_for(std::chrono::duration<double>(next - now_seconds()));
    }
    return checking() ? 1 : 0;
  }

 private:
  bool checking() const { return !options_.check.empty(); }

  // ---------- หน้าเว็บ ----------

  void follow_audience(double now) {
    audience_.follow(feed_.viewers(), feed_.arrivals(), now);
    const bool needed = audience_.needed() || checking();
    if (!needed) {
      models_.reset();
      reopen_at_ = 0;
      return;
    }
    try {
      if (!models_ && now >= reopen_at_) open_models(now);
      if (!models_) return;
      models_->painter.check();
      models_->host.check();
      write_down(models_->host.trouble());
    } catch (const std::exception& error) {  // เช่น โปรแกรมอื่นใช้การ์ดจอจนเต็ม คนดูยังรออยู่จึงลองใหม่เอง
      if (checking()) throw;
      write_down(error.what());
      drop_models();
    }
  }

  void drop_models() {
    models_.reset();
    speaker_.drop_waiting();
    cues_.clear();
    board_.close();
    reopen_at_ = now_seconds() + kReopen;
  }

  // ปัญหาในเครื่องบอกเจ้าของในไฟล์ ไม่ใช่บนหน้าเว็บที่คนดูเห็น
  void write_down(const std::string& trouble) {
    if (trouble != trouble_ && !trouble.empty()) {
      std::ofstream(root_ / "out/live.log", std::ios::app) << std::format("{:%F %T} {}\n", std::chrono::zoned_time(std::chrono::current_zone(), std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now())), trouble);
    }
    trouble_ = trouble;
  }

  void open_models(double now) {
    models_ = std::unique_ptr<Models>(new Models{
        .host = {shop_, files_of(root_), speaker_, talker_, cues_, board_},
        .painter = {root_ / "models", {shop_.host_picture}, [this](double when) { return talker_.pose(when); }, {shop_.films, shop_.moves, &cues_}}});
    models_->painter.choose(0);
    opened_at_ = now;
    ready_at_ = reopen_at_ = 0;
  }

  void follow_orders() {
    for (const LiveFeed::Order& order : feed_.take_orders()) {
      if (order.name == "say") say(order);
      if (order.name == "crowd") crowded_ = order.text == "1";
      if (order.name == "enter") audience_.enter();
      if (order.name == "heart") take_hearts(order.text);
      if (order.name == "close") closed_ = true;
    }
  }

  // จำนวนที่กดตั้งแต่ส่งครั้งก่อน
  void take_hearts(const std::string& text) {
    int count = 0;
    if (std::from_chars(text.data(), text.data() + text.size(), count).ec != std::errc()) return;
    const double now = now_seconds();
    if (now - hearts_since_ > 1) {
      hearts_since_ = now;
      hearts_now_ = 0;
    }
    count = std::clamp(count, 0, kMostHearts - hearts_now_);
    hearts_now_ += count;
    hearts_ += count;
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
    if (!board_.vote(comment.name, comment.text, now_seconds()) && models_) models_->host.hear(std::move(comment));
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
    const bool ready = models_ && follow_models(now), watched = audience_.watching() || checking();
    if (ready && watched && crowded_) {
      follow_crowd(now);
      if (now > next_heart_) {
        next_heart_ = now + between(0.3f, 3.5f);
        ++hearts_;
      }
    }
    if (hearts_ >= goal_) {
      const int reached = goal_;
      while (goal_ <= hearts_) goal_ += goal_ < kGoalStep ? kGoalStep - goal_ : kGoalStep;
      if (models_) models_->host.cheer(reached, goal_);
    }
    const std::optional<Line> line = talker_.line(now);
    if (line && line->product > 0) product_ = line->product;
    follow_line(line, now);
    send_news(now, {{"ready", ready},
                    {"notice", notice(ready)},
                    {"watching", crowded_ && ready ? crowd_.watching(now) : feed_.viewers()},
                    {"hearts", hearts_},
                    {"goal", goal_},
                    {"crowd", crowded_},
                    {"product", product_},
                    {"answering", line ? line->comment : 0},
                    {"caption", line ? line->caption : ""},
                    {"game", game(now)},
                    {"note", now < note_until_ ? note_ : nlohmann::json()},
                    {"chats", chats_}});
  }

  // true คือพร้อมพูดแล้ว
  bool follow_models(double now) {
    auto& [host, painter] = *models_;
    const bool drawing = painter.state() == Painter::State::kActing;
    if (painter.settled()) host.allow_gpu();  // ตัวคิดโหลดไปพร้อมกับที่ตัววาดอ่านวิดีโอ
    if (drawing) host.allow_speech();
    host.rest(!audience_.watching() && !checking());
    painter.rest(!audience_.looking() && !checking());
    painter.yield(host.voicing());
    const bool ready = drawing && host.ready();
    if (ready && ready_at_ == 0) ready_at_ = now;
    return ready;
  }

  // ระหว่างเล่นเกม คนดูจำลองช่วยกันทายแทนที่จะถามเรื่องอื่น
  void follow_crowd(double now) {
    const std::optional<GameBoard::View> view = board_.view(now);
    if (!view || view->revealed) {
      next_vote_ = 0;
      if (std::optional<Comment> comment = crowd_.next(now)) receive(std::move(*comment));
      return;
    }
    if (now < next_vote_ || board_.votes().size() >= kMostSimulatedVotes) return;
    if (next_vote_ > 0) receive(crowd_.vote(now, view->counts.size()));
    next_vote_ = now + between(0.8f, 2.6f);
  }

  // ข้อที่ถูกส่งไปหลังเฉลยเท่านั้น เปิดดูจากเบราว์เซอร์ก่อนไม่ได้
  nlohmann::json game(double now) const {
    const std::optional<GameBoard::View> view = board_.view(now);
    if (!view) return nullptr;
    return {{"question", view->game.question}, {"choices", view->game.choices}, {"counts", view->counts}, {"guess", view->game.right > 0}, {"revealed", view->revealed}, {"right", view->revealed ? view->game.right : 0}};
  }

  // ป้ายข้อมูลเด้งครั้งเดียวต่อประโยค
  void follow_line(const std::optional<Line>& line, double now) {
    const std::string caption = line && !line->reading ? line->caption : "";
    if (caption == noted_) return;
    noted_ = caption;
    const Note* note = caption.empty() ? nullptr : note_for(shop_, caption);
    if (note == nullptr) return;
    note_ = {{"id", ++notes_}, {"label", note->label}, {"value", note->value}};
    note_until_ = now + kNoteShown;
  }

  std::string notice(bool ready) const {
    if (!models_ && reopen_at_ > 0) return "ขอเตรียมไลฟ์อีกสักครู่นะคะ";
    if (!models_) return "พิธีกรพักอยู่ กดเข้าดูไลฟ์แล้วรอราวครึ่งนาที";
    if (const std::string trouble = models_->painter.trouble(); !trouble.empty()) return trouble;
    return ready ? "" : "กำลังเตรียมไลฟ์ ราวครึ่งนาที…";
  }

  // หยิบภาพถัดไปมาก่อน แล้วค่อยๆ เปลี่ยนจากภาพก่อนไปหา หน้าเว็บที่เร็วกว่าการวาดจึงยังเห็นลื่น
  void take_face(double when) {
    const std::optional<Painter::Frame> painted = models_ ? models_->painter.take(when + Painter::kBeat) : std::nullopt;
    if (!painted) return;
    screen_.set_face(painted->face);
    if (painted->filmed) follow_move(*painted->filmed, painted->seconds);
    face_at_ = painted->seconds;
    ++painted_;
    painting_ += painted->paint_ms;
    gaps_.push_back(when - taken_at_);
    delays_.push_back(when + Painter::kBeat - face_at_);
    taken_at_ = when;
  }

  // นับว่าภาพอยู่ในท่าที่วางไว้ไหม
  void follow_move(const MovePlanner::Place& at, double when) {
    const std::vector<Cue> cues = cues_.ahead(when);
    if (cues.empty() || cues.front().start > when) return;
    const Move& move = shop_.moves[cues.front().move];
    Kept& kept = kept_[move.name];
    ++kept.wanted;
    kept.seen += shows(move, at.film, at.frame);
  }

  void show(double when) {
    const Framing::Shot shot = framing_.follow(wanted_shot(when), when);
    screen_.begin(canvas_.size(), target_.id());
    screen_.draw_person({0, 0, static_cast<float>(canvas_.size().width), static_cast<float>(canvas_.size().height)}, shot.closeup, liveliness(when, shot.low),
                        static_cast<float>(std::clamp(1 - (face_at_ - when) / Painter::kBeat, 0.0, 1.0)));
    picture_ = screen_.snapshot();
    const bool key = feed_.needs_key() && when > key_at_ + kBetweenKeys;
    if (key) key_at_ = when;
    encoder_.encode(picture_, when, key);
  }

  // อ้อนแล้วเข้าหาหน้า โชว์รายละเอียดแล้วเข้าหาแก้ว
  Framing::Shot wanted_shot(double when) {
    const std::vector<Cue> cues = cues_.ahead(when);
    const std::optional<Line> line = talker_.line(when);
    if (!line || cues.empty() || cues.front().start > when) return Framing::kWide;
    if (shop_.moves[cues.front().move].closeup) return Framing::kHands;
    return line->coaxing ? Framing::kFace : Framing::kWide;
  }

  // กล้องกับร่างกายไม่เคยนิ่งสนิท
  Liveliness liveliness(double now, float low) {
    const auto wave = [now](double seconds, double phase) { return static_cast<float>(std::sin(2 * std::numbers::pi * now / seconds + phase)); };
    Liveliness result;
    result.seated = true;
    result.low = low;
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
    const Host::Log log = models_->host.log();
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
    std::cout << std::format("พร้อมใน {:.0f} วินาที, ส่ง {:.1f} ภาพ/วินาที {:.1f} MB/วินาที, พิธีกร {:.1f} ภาพ/วินาที วาดภาพละ {:.0f} ms\n", ready_at_ - opened_at_, shown_ / seconds,
                             static_cast<double>(sent_bytes_) / 1e6 / seconds, painted_ / seconds, painting_ / std::max(1, painted_));
    const auto common = [](std::vector<double> values) {  // 19 ใน 20 ไม่เกินค่านี้
      std::sort(values.begin(), values.end());
      return values.empty() ? 0 : 1000 * values[values.size() * 19 / 20];
    };
    std::cout << std::format("ภาพห่างกันไม่เกิน {:.0f} ms ช้ากว่ากำหนดไม่เกิน {:.0f} ms\n", common(gaps_), common(delays_));
    Kept all;
    std::string each;
    for (const auto& [name, kept] : kept_) {
      all.wanted += kept.wanted;
      all.seen += kept.seen;
      each += std::format(" {} {}/{}", name, kept.seen, kept.wanted);
    }
    std::cout << std::format("ท่าตรงกับเรื่องที่พูด {:.0f}% ของภาพ:{}\n", 100.0 * all.seen / std::max(1, all.wanted), each);
    const double count = std::max(1, log.sentences);
    std::cout << std::format("เล่นเกม {} รอบ พูด {} ประโยค ยาวเฉลี่ย {:.1f} วิ สร้างเสียง {:.2f} วิ สร้างท่า {:.2f} วิ\n", log.games, log.sentences, log.spoken / count, log.voicing / count, log.acting / count);
    for (const Host::Reply& reply : log.replies) {
      std::cout << std::format("{}: {}\n  เริ่มอ่านใน {:.1f} วิ เริ่มตอบใน {:.1f} วิ: {}\n", reply.comment.name, reply.comment.text,
                               reply.reading > 0 ? reply.reading - reply.comment.seconds : 0, reply.answering - reply.comment.seconds, reply.answer);
    }
    std::cout << std::format("ถามตัวคิด {} ครั้ง token: จำไว้แล้ว {} ใหม่ {} เขียน {}\n", log.asked, log.usage.cached, log.usage.fresh, log.usage.written);
    for (const std::string& sentence : log.refused) std::cout << "ไม่ให้พูด: " << sentence << "\n";
    if (const std::string trouble = models_->host.trouble(); !trouble.empty()) std::cout << "ปัญหา: " << trouble << "\n";
  }

  const LiveOptions options_;
  const fs::path root_;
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
  CueSheet cues_;
  GameBoard board_;
  Audience audience_;
  Framing framing_;
  std::unique_ptr<Models> models_;  // ว่างคือไม่มีคนดู

  bool closed_ = false, crowded_ = true;  // เปิดคนดูจำลองอยู่
  double seen_at_ = 0;  // มีหน้าเว็บเปิดอยู่ครั้งล่าสุด
  nlohmann::json told_, chats_ = nlohmann::json::array();
  int told_arrivals_ = 0, last_id_ = 0, hearts_ = 0, goal_ = kFirstGoal;
  double hearts_since_ = 0;  // เริ่มนับวินาทีนี้เมื่อไร
  int hearts_now_ = 0;       // คนดูกดไปแล้วในวินาทีนี้
  double next_vote_ = 0;
  std::string noted_;        // ประโยคที่ดูป้ายไปแล้ว
  nlohmann::json note_;
  int notes_ = 0;
  double note_until_ = 0;
  std::size_t product_ = 1;
  double face_at_ = 0;  // หน้าล่าสุดควรเห็นเต็มที่เมื่อไร
  double key_at_ = 0;   // ขอภาพที่เริ่มถอดรหัสได้ครั้งล่าสุด
  double next_heart_ = 0;
  std::mt19937 random_{std::random_device{}()};

  const double started_ = now_seconds();
  double opened_at_ = 0, ready_at_ = 0;  // เริ่มโหลดโมเดล และพร้อมพูด
  double reopen_at_ = 0;                 // หลังโมเดลล้ม 0 คือไม่ได้ล้ม
  std::string trouble_;                  // ที่จดลงไฟล์ล่าสุด
  int shown_ = 0, painted_ = 0, photos_ = 0;
  double painting_ = 0, taken_at_ = 0;
  struct Kept {
    int wanted = 0, seen = 0;  // ภาพ
  };
  std::map<std::string, Kept> kept_;  // ท่าที่วางไว้กับท่าที่เห็นจริง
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
