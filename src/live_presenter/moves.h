#pragma once

#include <cstddef>
#include <filesystem>
#include <mutex>
#include <opencv2/core.hpp>
#include <string>
#include <vector>

namespace cloneface {

// ภาพของวิดีโอห่างกันเท่านี้ วินาที เป็นจังหวะที่ยังวาดหน้าทันระหว่างสร้างเสียงบนการ์ดจอเดียวกัน
inline constexpr double kFilmBeat = 1.0 / 20;

// ท่าหนึ่งของพิธีกร เช่น แตะฝาแก้ว อาจถ่ายไว้หลายครั้ง
struct Move {
  struct Span {
    std::size_t film;
    int first, last;  // เลขภาพ
  };
  std::string name;
  std::vector<std::string> words;  // ประโยคที่มีคำใดคำหนึ่งควรเห็นท่านี้
  std::vector<Span> spans;         // ว่างคือไม่ได้ถ่ายไว้
  bool rest = false;               // อยู่ท่านี้ได้นานๆ ตอนไม่มีท่าเฉพาะ
  bool hold = false;               // ประโยคถัดไปที่ไม่มีท่าเฉพาะถือท่านี้ต่อได้
  bool closeup = false;            // กล้องเข้าใกล้ของที่ถืออยู่
};

// ภาพนี้ของวิดีโออยู่ในท่านั้น
bool shows(const Move& move, std::size_t film, int frame);

// ภาพในวิดีโอที่เพี้ยน เช่นแก้วลอยขึ้นมาเอง ห้ามเล่นผ่าน
struct Flaw {
  int first, last;  // เลขภาพ
};

// วิดีโอของพิธีกรหนึ่งตอน มุมกล้องเดียวกันทุกตอน
struct Film {
  std::string name;
  std::filesystem::path file;
  std::vector<Flaw> flaws;
};

// ท่าที่ควรเห็นในช่วงเวลาหนึ่งของ now_seconds
struct Cue {
  std::size_t move;
  double start, end;
};

// ท่าที่วางแผนไว้ คนพูดเขียน ตัวเล่นวิดีโออ่าน
class CueSheet {
 public:
  // แทนสิ่งที่วางไว้ตั้งแต่เวลานั้นเป็นต้นไป ท่าเดิมต่อกันถือเป็นท่าเดียวที่ยาวขึ้น
  void plan(Cue cue);
  void clear();
  // ที่ยังไม่จบ ณ เวลา when เรียงตามเวลา
  std::vector<Cue> ahead(double when);

 private:
  std::mutex mutex_;
  std::vector<Cue> cues_;
};

// เลือกทางเดินในวิดีโอให้ไปถึงท่าที่วางแผนไว้พอดีเวลา เล่นได้ทั้งไปข้างหน้าและถอยหลัง และข้ามไปภาพอื่นที่ท่าเกือบเหมือนกันได้
class MovePlanner {
 public:
  static constexpr int kGrid = 4;  // ตัดสินใจได้ทุกกี่ภาพ
  static constexpr int kJoin = 8;  // ภาพที่ใช้เปลี่ยนจากทางเดิมไปทางใหม่ตอนข้าม
  static constexpr int kHurry = 3;  // จังหวะที่ใช้เล่น kGrid ภาพตอนรีบไปหาท่า ยังใกล้ความเร็วที่ถ่ายมา

  struct Place {
    std::size_t film;
    int frame;
    int way;  // 1 หรือ -1 คือถอยหลัง
  };
  // เล่นต่อจาก from ไปถึง to ถ้า join คือค่อยๆ เปลี่ยนไปหาทางใหม่ซึ่งไปถึง to ในภาพสุดท้าย
  struct Leg {
    Place from, to;
    bool join, hurry;
    int beats() const { return join ? kJoin : hurry ? kHurry : kGrid; }
  };

  // วิดีโอหนึ่งตอน
  struct Reel {
    int spots;  // จุดที่ห่างกัน kGrid ภาพ จุดแรกคือภาพแรก
    std::vector<Flaw> flaws;
  };

  // clashes คือเงาซ้อนเมื่อผสมแต่ละคู่จุด นับจุดต่อกันทุกตอน (จาก clashes ใน blend.h)
  MovePlanner(const std::vector<Reel>& reels, const cv::Mat& clashes, const std::vector<Move>& moves);

  // ช่วงถัดไป ภาพแรกของมันจะเห็นตอน when
  Leg next(double when, const std::vector<Cue>& cues);
  // วินาทีที่ต้องใช้จากตำแหน่งนี้ไปถึงท่านั้น
  double away(std::size_t move) const;

 private:
  // ท่อนที่เล่นต่อเนื่องได้โดยไม่ผ่านภาพเพี้ยน จุดในท่อนห่างกัน kGrid ภาพ
  struct Take {
    std::size_t film;
    int first;       // จุดแรก นับจากต้นตอน
    int row, spots;  // แถวแรกเมื่อนับต่อกันทุกท่อน และจำนวนจุด
    int source;      // จุดแรกเมื่อนับต่อกันทุกตอน
  };
  struct Edge {
    int to;
    bool join;
    float cost;  // จำนวนจังหวะ บวกโทษของรอยต่อที่ไม่เหมือนกัน
  };
  struct Route {  // จากทุกจุดไปหาท่าหนึ่ง
    std::vector<float> cost;
    std::vector<int> beats;
  };

  void add_takes(std::size_t film, const Reel& reel, int before);
  // เลขของจุดคือ 2 * แถว บวก 1 ถ้ากำลังเล่นถอยหลัง
  Place place(int node) const;
  bool open(int node) const;
  void find_joins(const cv::Mat& clashes);
  // sources คือทางที่เข้ามาหาแต่ละจุด ในนั้น to คือจุดต้นทาง
  Route route_to(const Move& move, const std::vector<std::vector<Edge>>& sources) const;
  std::size_t goal(double when, const std::vector<Cue>& cues) const;

  std::vector<Take> takes_;
  std::vector<std::size_t> take_of_;  // ท่อนของแต่ละแถว
  std::vector<std::vector<Edge>> edges_;
  std::vector<Route> routes_;  // ท่าละหนึ่ง แล้วปิดด้วยท่าพัก
  std::vector<int> visited_;   // ผ่านจุดนี้ครั้งล่าสุดในช่วงที่เท่าไร
  int at_ = 0, legs_ = 0;
};

}  // namespace cloneface
