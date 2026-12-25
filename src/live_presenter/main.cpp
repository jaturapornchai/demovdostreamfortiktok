// พิธีกรเหมือนคนจริง ขยับหัวและสีหน้าตามคนหน้ากล้อง สลับเป็นจอแนวตั้งที่มีแผ่นหัวข้อและคำบรรยายได้
// หรือไลฟ์ขายของ: อ่านแชท คิดคำตอบ แล้วพูดเอง
// ใช้: live_presenter --live [--no-open] [--check ภาพ.png [วินาที] [--ask ข้อความ]...]
//      live_presenter [--still | --video ไฟล์หรือโฟลเดอร์รูป] [--person เลข] [--slides] [--check ภาพ.png [วินาที]]
//   --live     ไลฟ์ขายของในโฟลเดอร์ shop ดูที่ http://localhost:8110 (โหมดทดลอง ยังไม่ต่อแพลตฟอร์มไลฟ์)
//   --no-open  ไม่เปิดเบราว์เซอร์ให้ และไม่ปิดเองเมื่อไม่มีใครดู
//   --ask      โหมดตรวจของไลฟ์พิมพ์ข้อความนี้ให้เอง ใส่ซ้ำได้
//   --still    ไม่ใช้กล้อง
//   --video    ใช้วิดีโอหรือโฟลเดอร์รูปแทนกล้อง
//   --person   เริ่มที่พิธีกรคนนี้ (1 คือคนแรก)
//   --slides   เริ่มที่จอแนวตั้งที่มีแผ่นหัวข้อ
//   --check    ทำงานจริง วัดความเร็ว บันทึกภาพที่แสดง (ไม่มีภาพจากกล้อง) แล้วปิด
// ภาพจากกล้องอยู่ในหน่วยความจำเท่านั้น ไม่บันทึกลงดิสก์และไม่ส่งออกไปไหน
#include <windows.h>

#include <shellapi.h>

#include <glad/glad.h>

#include <GLFW/glfw3.h>

#include <algorithm>
#include <cstring>
#include <deque>
#include <exception>
#include <filesystem>
#include <format>
#include <future>
#include <iostream>
#include <memory>
#include <mutex>
#include <numeric>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

#include "capture/camera_source.h"
#include "core/desktop.h"
#include "core/paths.h"
#include "core/text.h"
#include "live_presenter/acting.h"
#include "live_presenter/live_show.h"
#include "live_presenter/page.h"
#include "live_presenter/painter.h"
#include "live_presenter/screen.h"
#include "live_presenter/script.h"

// โปรแกรมแบบหน้าต่าง ดับเบิลคลิกแล้วไม่มีจอดำ
#pragma comment(linker, "/SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup")

namespace cloneface {
namespace {

namespace fs = std::filesystem;

constexpr char kTitle[] = "พิธีกร AI";
constexpr char kFaceHint[] = "พิธีกร AI   |   P เปลี่ยนคน   C ตั้งหน้านิ่งใหม่   M แผ่นหัวข้อ   F11 เต็มจอ";
constexpr char kSlidesHint[] = "พิธีกร AI   |   คลิก/เว้นวรรค ถัดไป   ← ย้อนกลับ   P เปลี่ยนคน   C ตั้งหน้านิ่งใหม่   M เฉพาะหน้า   F11 เต็มจอ";
constexpr float kCloseup = 1.19f;  // หน้าเต็มหน้าต่าง เห็นถึงปกเสื้อ

struct Arguments {
  bool live = false, open = true;
  std::vector<std::string> asks;
  std::string video;
  bool still = false, slides = false;
  std::size_t person = 0;
  std::string check;  // ไฟล์ภาพของโหมดตรวจ ว่างคือใช้งานปกติ
  std::optional<double> seconds;
};

// argv เก็บภาษาไทยไม่ได้ เพราะเป็นรหัสตัวอักษรของเครื่อง
std::string thai_argument(int index) {
  int count = 0;
  const std::unique_ptr<LPWSTR[], decltype(&LocalFree)> all(CommandLineToArgvW(GetCommandLineW(), &count), &LocalFree);
  return all && index < count ? narrow(all[static_cast<std::size_t>(index)]) : "";
}

Arguments parse(int argc, char** argv) {
  Arguments result;
  for (int i = 1; i < argc; ++i) {
    const std::string name = argv[i];
    if (name == "--live") {
      result.live = true;
    } else if (name == "--no-open") {
      result.open = false;
    } else if (name == "--ask" && i + 1 < argc) {
      result.asks.push_back(thai_argument(++i));
    } else if (name == "--still") {
      result.still = true;
    } else if (name == "--slides") {
      result.slides = true;
    } else if (name == "--video" && i + 1 < argc) {
      result.video = argv[++i];
    } else if (name == "--person" && i + 1 < argc) {
      result.person = static_cast<std::size_t>(std::max(1, std::stoi(argv[++i])) - 1);
    } else if (name == "--check" && i + 1 < argc) {
      result.check = argv[++i];
      if (i + 1 < argc && argv[i + 1][0] != '-') result.seconds = std::stod(argv[++i]);
    } else {
      throw std::invalid_argument("ใช้: live_presenter [--live [--no-open]] [--still | --video ไฟล์] [--person เลข] [--slides] [--check ภาพ.png [วินาที]]");
    }
  }
  return result;
}

// ---------- กล้อง ----------

// ผลจากภาพหนึ่งภาพ
struct Sighting {
  bool received = false;  // กล้องส่งภาพมา
  std::optional<FaceObservation> face;
  cv::Mat close_up;  // หน้าในภาพ กลับซ้ายขวาเหมือนมองกระจก ขนาด kFacePixels
  Eigen::Array2f eyes = Eigen::Array2f::Ones();  // ใน close_up
  bool calm = false;
  double seconds = 0;  // เวลาที่ได้ภาพ
};

// เปิดกล้องและจับหน้าบน thread แยก หน้าต่างจึงไม่ต้องรอกล้อง
class CameraFeed {
 public:
  CameraFeed(fs::path tracker, std::string video) : thread_([this, tracker = std::move(tracker), video = std::move(video)](std::stop_token stop) { run(stop, tracker, video); }) {}

  std::vector<Sighting> take() {
    const std::scoped_lock lock(mutex_);
    if (failure_) std::rethrow_exception(failure_);
    std::vector<Sighting> result(std::make_move_iterator(queue_.begin()), std::make_move_iterator(queue_.end()));
    queue_.clear();
    return result;
  }

 private:
  void run(std::stop_token stop, const fs::path& model, const std::string& video) try {
    FaceTracker tracker(model.string());
    FaceFollower follower;
    CameraSource source(video);
    cv::Mat frame;
    while (!stop.stop_requested()) {
      Sighting sighting;
      try {
        sighting.received = source.read(frame);
      } catch (const std::exception&) {  // กล้องหลุดกลางคัน รอบหน้าเปิดใหม่
      }
      sighting.seconds = now_seconds();
      if (sighting.received) {
        sighting.face = tracker.track(frame);
      } else {
        tracker.reset();
      }
      if (sighting.face) {
        cv::flip(follower.follow(sighting.face->points, sighting.seconds).cut(frame, kFacePixels), sighting.close_up, 1);
        sighting.eyes = eye_openness(sighting.face->points).reverse();  // close_up กลับซ้ายขวาแล้ว
        sighting.calm = is_calm(*sighting.face);
      }
      const bool received = sighting.received;
      push(std::move(sighting));
      for (int i = 0; !received && i < 10 && !stop.stop_requested(); ++i) Sleep(100);
    }
  } catch (...) {
    const std::scoped_lock lock(mutex_);
    failure_ = std::current_exception();
  }

  void push(Sighting sighting) {
    constexpr std::size_t kLongest = 30;  // หน้าต่างถูกย่ออยู่ ไม่ต้องเก็บของเก่า
    const std::scoped_lock lock(mutex_);
    queue_.push_back(std::move(sighting));
    if (queue_.size() > kLongest) queue_.pop_front();
  }

  std::mutex mutex_;
  std::deque<Sighting> queue_;
  std::exception_ptr failure_;
  std::jthread thread_;  // ท้ายสุด จึงหยุดก่อนของอื่นถูกทำลาย
};

// ---------- ความเร็ว ----------

struct Report {
  std::vector<double> frame_ms, paint_ms, latency_ms;
};

double mean(const std::vector<double>& values) {
  return values.empty() ? 0 : std::accumulate(values.begin(), values.end(), 0.0) / static_cast<double>(values.size());
}

void print(const Report& report) {
  const double seconds = mean(report.frame_ms) * static_cast<double>(report.frame_ms.size()) / 1000;
  if (seconds <= 0) return;
  std::cout << std::format("หน้าต่าง {:.1f} ภาพ/วินาที (ช้าสุด {:.0f} ms)\n", 1000 / mean(report.frame_ms), *std::max_element(report.frame_ms.begin(), report.frame_ms.end()));
  if (report.paint_ms.empty()) {
    std::cout << "พิธีกร: ภาพนิ่ง ไม่มีหน้าให้ทำตาม\n";
    return;
  }
  std::cout << std::format("พิธีกร {:.1f} ภาพ/วินาที, วาดภาพละ {:.1f} ms, เห็นหน้าถึงขึ้นจอ {:.0f} ms\n", static_cast<double>(report.paint_ms.size()) / seconds, mean(report.paint_ms),
                           mean(report.latency_ms));
}

// ---------- หน้าต่าง ----------

// จอแนวตั้ง 9:16 หรือเฉพาะหน้า
cv::Rect place_of(bool slides) { return slides ? tall_window_place() : window_place({1000, 872}); }

std::vector<fs::path> find_people(const fs::path& folder) {
  std::vector<fs::path> people;
  for (const fs::directory_entry& entry : fs::directory_iterator(folder)) {
    const std::string extension = entry.path().extension().string();
    if (extension == ".png" || extension == ".jpg") people.push_back(entry.path());
  }
  std::sort(people.begin(), people.end());
  if (people.empty()) throw std::runtime_error("ไม่มีภาพพิธีกรในโฟลเดอร์ presenters");
  return people;
}

// บทที่แก้ได้ระหว่างเปิดโปรแกรม
class LiveScript {
 public:
  explicit LiveScript(fs::path file) : file_(std::move(file)), script_(load_script(file_)), steps_(steps_of(script_)), changed_(fs::last_write_time(file_)) {}

  // true เมื่อเนื้อหาเปลี่ยน
  bool refresh(double now) {
    if (now - checked_ < 1) return false;
    checked_ = now;
    std::error_code missing;  // บางโปรแกรมลบแล้วเขียนใหม่ตอนบันทึก รอบหน้าก็เจอ
    const fs::file_time_type changed = fs::last_write_time(file_, missing);
    if (missing || changed == changed_) return false;
    changed_ = changed;
    try {
      script_ = load_script(file_);
      steps_ = steps_of(script_);
      trouble_.clear();
    } catch (const std::exception& error) {  // พิมพ์ค้างอยู่ ใช้บทเดิมไปก่อน
      trouble_ = error.what();
    }
    return true;
  }

  const Script& script() const { return script_; }
  const std::vector<Step>& steps() const { return steps_; }
  const std::string& trouble() const { return trouble_; }

 private:
  fs::path file_;
  Script script_;
  std::vector<Step> steps_;
  std::string trouble_;
  fs::file_time_type changed_;
  double checked_ = 0;
};

class App {
 public:
  App(const Arguments& arguments, const fs::path& root, const cv::Rect& place)
      : arguments_(arguments),
        gpu_(kTitle, place.size(), place.tl()),
        script_(root / "presenters" / "script.txt"),
        people_(find_people(root / "presenters")),
        painter_(root / "models", people_) {
    GLFWwindow* window = gpu_.window();
    glfwSwapInterval(1);
    glfwSetWindowSizeLimits(window, 270, 270, GLFW_DONT_CARE, GLFW_DONT_CARE);
    listen_to(window);
    show_slides(arguments.slides);
    choose(arguments.person % people_.size());
    if (!arguments.still) camera_ = std::make_unique<CameraFeed>(root / "models/mediapipe/face_landmarker.task", arguments.video);
  }

  int run() {
    started_ = now_seconds();
    const bool checking = !arguments_.check.empty();
    GLFWwindow* window = gpu_.window();
    while (!glfwWindowShouldClose(window)) {
      glfwPollEvents();
      painter_.check();
      cv::Size size;
      glfwGetFramebufferSize(window, &size.width, &size.height);
      const double now = now_seconds();
      hear();
      if (size.empty()) {  // ย่อหน้าต่างอยู่
        glfwWaitEventsTimeout(0.05);
        continue;
      }
      frame(size, now);
      if (measured_from_ > 0 && now - measured_from_ >= arguments_.seconds.value_or(6)) {
        save();
        glfwHideWindow(window);
        std::cout << std::format("{} หน้าต่าง {}x{}\n", gpu_.name(), size.width, size.height);
        print(report_);
        return 0;
      }
      glfwSwapBuffers(window);
      if (checking) measure();
    }
    glfwHideWindow(window);  // ปิดให้เห็นทันที ระหว่างรอ thread อื่นจบ
    return checking ? 1 : 0;
  }

 private:
  // ---------- พิธีกรและท่าทาง ----------

  void choose(std::size_t person) {
    person_ = person;
    const cv::Mat picture = cv::imread(people_[person].string());
    if (!picture.empty()) screen_.set_picture(picture);
    painter_.choose(person);
  }

  // สลับระหว่างจอแนวตั้งที่มีแผ่นหัวข้อ กับหน้าเต็มหน้าต่าง
  void show_slides(bool on) {
    slides_ = on;
    GLFWwindow* window = gpu_.window();
    const cv::Rect place = place_of(on);
    glfwSetWindowTitle(window, on ? kSlidesHint : kFaceHint);
    glfwSetWindowAspectRatio(window, on ? static_cast<int>(kPageWidth) : GLFW_DONT_CARE, on ? static_cast<int>(kPageHeight) : GLFW_DONT_CARE);
    if (glfwGetWindowMonitor(window) != nullptr) {
      windowed_ = place;  // ใช้ตอนออกจากเต็มจอ
    } else {
      glfwSetWindowMonitor(window, nullptr, place.x, place.y, place.width, place.height, 0);
    }
  }

  // รับผลจากกล้องทั้งหมดที่มาใหม่
  void hear() {
    if (!camera_) return;
    std::vector<Sighting> sightings = camera_->take();
    for (const Sighting& sighting : sightings) {
      heard_at_ = sighting.seconds;
      has_image_ = sighting.received;
      if (sighting.face) face_at_ = sighting.seconds;
    }
    if (!sightings.empty()) painter_.cue({sightings.back().close_up, sightings.back().eyes, sightings.back().calm, sightings.back().seconds});
  }

  void frame(cv::Size window, double now) {
    cv::Point2f corner(0, 0);
    cv::Size page = window;
    cv::Rect2f person(corner, cv::Size2f(window));
    if (slides_) {
      const cv::Rect2f area = page_area(window);
      const float scale = area.width / kPageWidth;
      corner = area.tl();
      page = {cvRound(area.width), cvRound(area.height)};
      person = {corner + scale * kPresenterArea.tl(), kPresenterArea.size() * scale};
    }

    const std::optional<Painter::Frame> painted = painter_.take(now_seconds());
    if (painted && painted->person == person_) {
      screen_.set_face(painted->face);
      if (!painted->face.image.empty()) report(*painted);
    }
    refresh_page(page, now);
    screen_.begin(window);
    screen_.draw_person(person, slides_ ? 1 : kCloseup);
    screen_.draw_page({corner, cv::Size2f(page)});
  }

  // ---------- แผ่นหัวข้อ ----------

  std::string notice(double now) const {
    if (!painter_.trouble().empty()) return painter_.trouble();
    if (!script_.trouble().empty() && slides_) return script_.trouble();
    if (painter_.state() == Painter::State::kLoading) return "กำลังเตรียมพิธีกร…";
    if (!camera_) return "";
    if (heard_at_ == 0) return "กำลังเปิดกล้อง…";
    if (!has_image_ || now - heard_at_ > 1.5) return "ไม่มีภาพจากกล้อง กำลังลองใหม่";
    if (now - face_at_ > 1) return "ไม่เห็นหน้า ขยับเข้ามาในกล้อง";
    if (painter_.state() == Painter::State::kCalibrating) return "มองกล้อง ทำหน้าเฉยๆ สักครู่";
    return "";
  }

  // แผ่นวาดใหม่เฉพาะเมื่อเนื้อหาหรือขนาดเปลี่ยน บน thread อื่นเพื่อไม่ให้พิธีกรสะดุด
  void refresh_page(cv::Size size, double now) {
    if (script_.refresh(now)) {
      step_ = std::min(step_, script_.steps().size() - 1);
      wanted_edition_ = {};
      ++revision_;
    }
    if (page_work_.valid() && page_work_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) screen_.set_page(page_work_.get());
    const Edition wanted{slides_, step_, revision_, notice(now), size.width, size.height};
    if (wanted == wanted_edition_ || page_work_.valid()) return;
    wanted_edition_ = wanted;
    page_work_ = std::async(std::launch::async, [this, script = script_.script(), step = script_.steps()[step_], text = notice(now), size, slides = slides_,
                                                progress = static_cast<float>(step_ + 1) / static_cast<float>(script_.steps().size())] {
      return slides ? page_.draw(script, step, progress, text, size) : page_.draw_notice(text, size);
    });
  }

  void turn_page(int direction) {
    if (!slides_) return;
    const std::size_t count = script_.steps().size();
    step_ = (step_ + count + static_cast<std::size_t>(direction)) % count;
  }

  // ---------- โหมดตรวจ ----------

  void report(const Painter::Frame& painted) {
    if (measured_from_ == 0) return;
    report_.paint_ms.push_back(painted.paint_ms);
    report_.latency_ms.push_back(1000 * (now_seconds() - painted.seconds));
  }

  // เริ่มจับเวลาเมื่อพิธีกรทำตามแล้ว (หรือไม่มีกล้องและทุกอย่างพร้อม)
  void measure() {
    const double now = now_seconds();
    if (measured_from_ == 0) {
      const bool ready = painter_.state() == Painter::State::kActing || (!camera_ && painter_.state() != Painter::State::kLoading);
      if (ready || now - started_ > 40) measured_from_ = swapped_at_ = now;
      return;
    }
    report_.frame_ms.push_back(1000 * (now - swapped_at_));
    swapped_at_ = now;
  }

  void save() const {
    if (!cv::imwrite(arguments_.check, screen_.snapshot())) throw std::runtime_error("บันทึกภาพไม่ได้: " + arguments_.check);
  }

  // ---------- เมาส์และปุ่ม ----------

  void key(int code) {
    if (code == GLFW_KEY_SPACE || code == GLFW_KEY_RIGHT || code == GLFW_KEY_ENTER || code == GLFW_KEY_PAGE_DOWN) turn_page(1);
    if (code == GLFW_KEY_LEFT || code == GLFW_KEY_BACKSPACE || code == GLFW_KEY_PAGE_UP) turn_page(-1);
    if (code == GLFW_KEY_P) choose((person_ + 1) % people_.size());
    if (code == GLFW_KEY_M) show_slides(!slides_);
    if (code == GLFW_KEY_C) painter_.calibrate();
    if (code == GLFW_KEY_F11) toggle_fullscreen(gpu_.window(), windowed_);
    if (code == GLFW_KEY_ESCAPE) glfwSetWindowShouldClose(gpu_.window(), GLFW_TRUE);
  }

  static App& of(GLFWwindow* window) { return *static_cast<App*>(glfwGetWindowUserPointer(window)); }

  void listen_to(GLFWwindow* window) {
    glfwSetWindowUserPointer(window, this);
    glfwSetMouseButtonCallback(window, [](GLFWwindow* from, int button, int action, int) {
      if (action == GLFW_PRESS && button == GLFW_MOUSE_BUTTON_LEFT) of(from).turn_page(1);
      if (action == GLFW_PRESS && button == GLFW_MOUSE_BUTTON_RIGHT) of(from).turn_page(-1);
    });
    glfwSetKeyCallback(window, [](GLFWwindow* from, int code, int, int action, int) {
      if (action == GLFW_PRESS) of(from).key(code);
    });
  }

  using Edition = std::tuple<bool, std::size_t, int, std::string, int, int>;

  const Arguments arguments_;
  Gpu gpu_;  // ต้องอยู่ก่อนของทุกอย่างบนการ์ดจอ
  Screen screen_;
  LiveScript script_;
  const std::vector<fs::path> people_;
  std::size_t person_ = 0, step_ = 0;
  Painter painter_;
  std::unique_ptr<CameraFeed> camera_;  // ว่างเมื่อ --still

  bool slides_ = false;
  Page page_;
  int revision_ = 0;
  Edition wanted_edition_;
  std::future<cv::Mat> page_work_;

  double heard_at_ = 0, face_at_ = 0;
  bool has_image_ = false;
  cv::Rect windowed_;

  double started_ = 0, measured_from_ = 0, swapped_at_ = 0;
  Report report_;
};

}  // namespace
}  // namespace cloneface

int main(int argc, char** argv) {
  const bool checking = std::any_of(argv + 1, argv + argc, [](const char* a) { return std::strcmp(a, "--check") == 0; });
  if (checking) cloneface::attach_console();
  try {
    const cloneface::Arguments arguments = cloneface::parse(argc, argv);
    const std::filesystem::path root = cloneface::project_root();
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    if (arguments.live) {
      cloneface::LiveOptions options{arguments.check, 60, arguments.asks, arguments.open && !checking};
      if (arguments.seconds) options.seconds = *arguments.seconds;
      return cloneface::run_live(root, options);
    }
    cloneface::App app(arguments, root, cloneface::place_of(arguments.slides));
    return app.run();
  } catch (const std::exception& error) {
    cloneface::show_error(cloneface::kTitle, error.what(), checking);
    return 1;
  }
}
