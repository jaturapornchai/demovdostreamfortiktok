#include "live_presenter/moves.h"

#include <algorithm>
#include <functional>
#include <iterator>
#include <limits>
#include <queue>
#include <stdexcept>
#include <utility>

namespace cloneface {
namespace {

constexpr int kSpan = MovePlanner::kJoin / MovePlanner::kGrid;  // จุดที่ผ่านระหว่างข้าม
constexpr float kUnlike = 29;    // เงาซ้อนเกินนี้ (ระดับสี) มองเห็น
constexpr float kPenalty = 0.3f; // ภาพ ต่อเงาซ้อน 1 ระดับสี ทางที่เนียนกว่าจึงชนะทางที่เร็วกว่าเล็กน้อย
constexpr float kClash = 200;    // ภาพ โทษของรอยต่อที่เห็นว่าภาพซ้อน ใช้เมื่อไม่มีทางอื่นเท่านั้น
constexpr int kNear = 12;        // จุด ข้ามไปที่ใกล้กว่านี้ในทิศเดิมเหมือนภาพสะดุด
constexpr int kFresh = 200;      // ช่วง ที่เพิ่งเล่นไปไม่นานถือว่าซ้ำ
constexpr float kRepeated = 12;  // ภาพ โทษของการเล่นซ้ำทันที
constexpr double kWorth = 0.8;   // วินาที เหลือน้อยกว่านี้ไม่ต้องไปแล้ว
constexpr double kSame = 0.3;    // วินาที เวลาที่กะไว้กับเวลาจริงคลาดกันได้
constexpr float kNever = std::numeric_limits<float>::infinity();

}  // namespace

bool shows(const Move& move, std::size_t film, int frame) {
  return std::any_of(move.spans.begin(), move.spans.end(), [=](const Move::Span& span) { return span.film == film && span.first <= frame && frame <= span.last; });
}

void CueSheet::plan(Cue cue) {
  const std::scoped_lock lock(mutex_);
  if (!cues_.empty() && cues_.back().move == cue.move && cue.start <= cues_.back().end + 1) {
    cues_.back().start = std::min(cues_.back().start, cue.start);
    cues_.back().end = cue.end;
    return;
  }
  std::erase_if(cues_, [&cue](const Cue& old) { return old.start >= cue.start - kSame; });
  if (!cues_.empty()) cues_.back().end = std::min(cues_.back().end, cue.start);
  cues_.push_back(cue);
}

void CueSheet::clear() {
  const std::scoped_lock lock(mutex_);
  cues_.clear();
}

std::vector<Cue> CueSheet::ahead(double when) {
  const std::scoped_lock lock(mutex_);
  std::vector<Cue> result;
  std::copy_if(cues_.begin(), cues_.end(), std::back_inserter(result), [when](const Cue& cue) { return cue.end > when; });
  return result;
}

MovePlanner::MovePlanner(const std::vector<Reel>& reels, const cv::Mat& clashes, const std::vector<Move>& moves) {
  int before = 0;
  for (std::size_t film = 0; film < reels.size(); before += reels[film++].spots) add_takes(film, reels[film], before);
  if (take_of_.empty()) throw std::invalid_argument("ไม่มีวิดีโอที่ยาวพอให้เล่น");
  edges_.resize(2 * take_of_.size());
  visited_.assign(edges_.size(), -kFresh);
  find_joins(clashes);

  std::vector<std::vector<Edge>> sources(edges_.size());
  for (std::size_t from = 0; from < edges_.size(); ++from) {
    for (const Edge& edge : edges_[from]) sources[static_cast<std::size_t>(edge.to)].push_back({static_cast<int>(from), edge.join, edge.cost});
  }
  Move rest;
  for (const Move& move : moves) {
    routes_.push_back(route_to(move, sources));
    if (move.rest) rest.spans.insert(rest.spans.end(), move.spans.begin(), move.spans.end());
  }
  if (rest.spans.empty()) {  // ไม่ได้บอกว่าท่าไหนคือท่าพัก จึงเล่นไปได้ทุกที่
    for (std::size_t film = 0; film < reels.size(); ++film) rest.spans.push_back({film, 0, reels[film].spots * kGrid});
  }
  routes_.push_back(route_to(rest, sources));
}

void MovePlanner::add_takes(std::size_t film, const Reel& reel, int before) {
  const auto flawed = [&reel](int spot) {  // ระหว่างจุดนี้กับจุดถัดไป
    return std::any_of(reel.flaws.begin(), reel.flaws.end(), [spot](const Flaw& flaw) { return flaw.first <= (spot + 1) * kGrid && flaw.last >= spot * kGrid; });
  };
  for (int first = 0; first < reel.spots;) {
    int last = first;
    while (last + 1 < reel.spots && !flawed(last)) ++last;
    if (const int spots = last - first + 1; spots > 2 * kSpan) {
      takes_.push_back({film, first, static_cast<int>(take_of_.size()), spots, before + first});
      take_of_.insert(take_of_.end(), static_cast<std::size_t>(spots), takes_.size() - 1);
    }
    first = last + 1;
  }
}

MovePlanner::Place MovePlanner::place(int node) const {
  const Take& take = takes_[take_of_[static_cast<std::size_t>(node / 2)]];
  return {take.film, (take.first + node / 2 - take.row) * kGrid, node % 2 == 0 ? 1 : -1};
}

// ยังเหลือภาพพอให้ข้ามไปที่อื่นได้ จึงไม่มีทางตัน
bool MovePlanner::open(int node) const {
  if (node < 0 || node >= 2 * static_cast<int>(take_of_.size())) return false;
  const Take& take = takes_[take_of_[static_cast<std::size_t>(node / 2)]];
  const int spot = node / 2 - take.row;
  return node % 2 == 0 ? spot + kSpan < take.spots : spot >= kSpan;
}

// รอยต่อคือคู่ที่กลางทางผสมกันแล้วไม่เห็นเงาซ้อน จุดสุดทางของแต่ละท่อนได้รอยต่อที่ดีที่สุดเสมอแม้ไม่เหมือนนัก
void MovePlanner::find_joins(const cv::Mat& clashes) {
  const int nodes = static_cast<int>(edges_.size());
  const auto way = [](int node) { return node % 2 == 0 ? 1 : -1; };
  const auto middle = [&](int node) {  // จุดที่เห็นสองทางเท่ากัน
    const Take& take = takes_[take_of_[static_cast<std::size_t>(node / 2)]];
    return take.source + node / 2 - take.row + kSpan / 2 * way(node);
  };
  std::vector<int> entries;  // จุดที่ทางใหม่เริ่มผสมเข้ามาได้
  for (int node = 0; node < nodes; ++node) {
    if (open(node) && open(node + 2 * kSpan * way(node))) entries.push_back(node);
  }
  for (int from = 0; from < nodes; ++from) {
    if (!open(from)) continue;
    std::vector<Edge>& edges = edges_[static_cast<std::size_t>(from)];
    if (const int ahead = from + 2 * way(from); open(ahead) && take_of_[static_cast<std::size_t>(ahead / 2)] == take_of_[static_cast<std::size_t>(from / 2)]) {
      edges.push_back({ahead, false, static_cast<float>(kHurry)});
    }
    Edge best{-1, true, kNever};
    for (const int entry : entries) {
      const bool same_way = way(from) == way(entry) && take_of_[static_cast<std::size_t>(from / 2)] == take_of_[static_cast<std::size_t>(entry / 2)];
      if (same_way && std::abs(from - entry) < 2 * kNear) continue;
      const float unlike = clashes.at<float>(middle(from), middle(entry));
      const Edge edge{entry + 2 * kSpan * way(entry), true, kJoin + kPenalty * unlike};
      if (unlike < kUnlike) edges.push_back(edge);
      if (edge.cost < best.cost) best = edge;
    }
    if (!edges.empty() || best.to < 0) continue;
    best.cost += kClash;
    edges.push_back(best);
  }
}

MovePlanner::Route MovePlanner::route_to(const Move& move, const std::vector<std::vector<Edge>>& sources) const {
  Route route{std::vector<float>(edges_.size(), kNever), std::vector<int>(edges_.size(), 0)};
  using Item = std::pair<float, int>;
  std::priority_queue<Item, std::vector<Item>, std::greater<>> waiting;
  for (int node = 0; node < static_cast<int>(edges_.size()); ++node) {
    const Place at = place(node);
    if (!shows(move, at.film, at.frame) || !open(node)) continue;
    route.cost[static_cast<std::size_t>(node)] = 0;
    waiting.push({0.0f, node});
  }
  while (!waiting.empty()) {
    const auto [cost, to] = waiting.top();
    waiting.pop();
    if (cost > route.cost[static_cast<std::size_t>(to)]) continue;
    for (const Edge& source : sources[static_cast<std::size_t>(to)]) {
      const std::size_t at = static_cast<std::size_t>(source.to);
      if (cost + source.cost >= route.cost[at]) continue;
      route.cost[at] = cost + source.cost;
      route.beats[at] = route.beats[static_cast<std::size_t>(to)] + (source.join ? kJoin : kHurry);
      waiting.push({route.cost[at], source.to});
    }
  }
  return route;
}

double MovePlanner::away(std::size_t move) const {
  const Route& route = routes_.at(move);
  const std::size_t at = static_cast<std::size_t>(at_);
  return route.cost[at] == kNever ? static_cast<double>(kNever) : route.beats[at] * kFilmBeat;
}

// ท่าที่ต้องไปแล้วตอนนี้ ไปทันไม่ครบทุกท่าจึงเลือกท่าที่จะเห็นตรงกับเรื่องนานที่สุด
std::size_t MovePlanner::goal(double when, const std::vector<Cue>& cues) const {
  std::size_t result = routes_.size() - 1;
  double best = 0;
  for (const Cue& cue : cues) {
    const double walk = away(cue.move);
    const bool there = walk == 0 && cue.start <= when;
    if (cue.start > when + walk + kGrid * kFilmBeat) continue;  // ยังไม่ต้องออกเดิน
    const double seen = cue.end - std::max(cue.start, when + walk);
    if (!there && seen < kWorth) continue;
    if (seen <= (best > 0 ? best + kSame : 0)) continue;  // เท่าๆ กันให้เรื่องก่อนชนะ จะได้ไม่ลังเลกลับไปกลับมา
    best = seen;
    result = cue.move;
  }
  return result;
}

MovePlanner::Leg MovePlanner::next(double when, const std::vector<Cue>& cues) {
  const std::size_t aim = goal(when, cues);
  const Route& route = routes_[aim];
  const bool staying = route.cost[static_cast<std::size_t>(at_)] == 0;
  const Edge* best = nullptr;
  float least = kNever;
  for (const Edge& edge : edges_[static_cast<std::size_t>(at_)]) {
    const std::size_t to = static_cast<std::size_t>(edge.to);
    float cost = edge.cost + route.cost[to];
    if (staying) {  // อยู่ในท่านั้นแล้วจึงเลือกภาพที่ไม่ได้เห็นมานานกว่า โดยไม่ออกจากท่า
      const float fresh = std::min(1.0f, static_cast<float>(legs_ - visited_[to]) / kFresh);
      cost += route.cost[to] > 0 ? kRepeated : edge.join ? kRepeated * (1 - fresh) : 0;
    }
    if (best != nullptr && cost >= least) continue;
    best = &edge;
    least = cost;
  }
  if (best == nullptr) throw std::logic_error("วิดีโอไม่มีทางไปต่อ");
  const Leg leg{place(at_), place(best->to), best->join, !staying && aim + 1 < routes_.size()};
  at_ = best->to;
  visited_[static_cast<std::size_t>(at_)] = legs_++;
  return leg;
}

}  // namespace cloneface
