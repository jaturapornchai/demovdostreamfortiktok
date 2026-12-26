#include "live_presenter/live_feed.h"

#include <winsock2.h>
#include <windows.h>
#include <ws2tcpip.h>
#include <http.h>

#include <algorithm>
#include <array>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <list>
#include <mutex>
#include <optional>
#include <string_view>
#include <thread>

#include "core/desktop.h"
#include "core/text.h"

namespace cloneface {
namespace {

namespace fs = std::filesystem;

constexpr char kStream[] = "/live/stream", kOrders[] = "/live/";
constexpr int kDevPort = 3210;  // npm run dev ใน web/ ส่งต่อมาที่นี่
constexpr std::size_t kLongestOrder = 4096, kLongestQueue = 400;
constexpr std::ptrdiff_t kPicturesKept = 60;  // หน้าที่รับไม่ทันข้ามไปภาพใหม่ ส่วนเสียงกับเหตุการณ์ต้องครบ
constexpr int kListeners = 4;                 // คนที่เน็ตช้าคนเดียวจะได้ไม่ทำให้คนอื่นรอ

// คนดูทั่วไปเป็นใครก็ได้ จึงจำกัดไว้ให้เหลือที่กับเวลาให้เจ้าของไลฟ์เสมอ
constexpr std::ptrdiff_t kMostViewers = 12, kMostPublic = 8, kMostFromOnePlace = 3;
constexpr double kBetweenSayings = 3, kSayingWindow = 60;  // วินาที
constexpr std::size_t kSayingsInWindow = 20;
constexpr std::array<std::string_view, 3> kPublicOrders{"say", "enter", "heart"};

void require(ULONG result, const char* what) {
  if (result != NO_ERROR) throw std::runtime_error(std::format("เปิดเว็บของไลฟ์ไม่ได้: {} ({})", what, result));
}

struct Packet {
  LiveFeed::Kind kind;
  double when;
  std::shared_ptr<const std::vector<std::uint8_t>> bytes;
};

// นำหน้าทุกชิ้นในสตรีม ลำดับและขนาดต้องตรงกับ web/lib/feed.ts
struct PacketHead {
  std::uint32_t kind, size;
  double when, sent;
};
static_assert(sizeof(PacketHead) == 24);

bool is_picture(const Packet& packet) { return packet.kind == LiveFeed::Kind::kPicture || packet.kind == LiveFeed::Kind::kKeyPicture; }

struct Viewer {
  HTTP_REQUEST_ID request;
  std::string from;  // ที่มาของคนดูทั่วไป ว่างคือเจ้าของไลฟ์
  std::deque<Packet> waiting = {};
  bool lost = true;  // ถอดรหัสภาพถัดไปไม่ได้จนกว่าจะได้ kKeyPicture
  bool gone = false;

  void add(const Packet& packet) {
    if (packet.kind == LiveFeed::Kind::kKeyPicture) lost = false;
    if (is_picture(packet) && lost) return;
    waiting.push_back(packet);
    if (std::count_if(waiting.begin(), waiting.end(), is_picture) > kPicturesKept) {  // ทิ้งบางภาพไม่ได้ ภาพหลังๆ อาศัยภาพก่อน
      std::erase_if(waiting, is_picture);
      lost = true;
    }
    if (waiting.size() > kLongestQueue) gone = true;
  }
};

bool from_here(const HTTP_REQUEST& request) {
  const SOCKADDR* from = request.Address.pRemoteAddress;
  if (from == nullptr) return false;
  if (from->sa_family == AF_INET) return (ntohl(reinterpret_cast<const sockaddr_in*>(from)->sin_addr.s_addr) >> 24) == 127;
  return from->sa_family == AF_INET6 && IN6_IS_ADDR_LOOPBACK(&reinterpret_cast<const sockaddr_in6*>(from)->sin6_addr);
}

// ว่างคือไม่ได้บอก
std::string header_of(const HTTP_REQUEST& request, const char* name) {
  for (USHORT i = 0; i < request.Headers.UnknownHeaderCount; ++i) {
    const HTTP_UNKNOWN_HEADER& header = request.Headers.pUnknownHeaders[i];
    if (_stricmp(std::string(header.pName, header.NameLength).c_str(), name) == 0) return {header.pRawValue, header.RawValueLength};
  }
  return "";
}

// ที่อยู่ของคนดูทั่วไปตามที่ตัวส่งต่อบอก ตัวสุดท้ายคือที่ตัวส่งต่อเห็นเอง ก่อนหน้านั้นคนดูแต่งมาได้
std::string place_of(const HTTP_REQUEST& request) {
  const std::string through = header_of(request, "X-Forwarded-For");
  const std::size_t last = through.find_last_not_of(", ");
  if (last == std::string::npos) return "ไม่บอก";
  const std::size_t before = through.find_last_of(", ", last);
  return through.substr(before == std::string::npos ? 0 : before + 1, last - (before == std::string::npos ? 0 : before + 1) + 1);
}

void set_header(HTTP_RESPONSE& response, HTTP_HEADER_ID id, std::string_view value) {
  response.Headers.KnownHeaders[id].pRawValue = value.data();
  response.Headers.KnownHeaders[id].RawValueLength = static_cast<USHORT>(value.size());
}

HTTP_DATA_CHUNK chunk_of(const void* data, std::size_t bytes) {
  HTTP_DATA_CHUNK chunk{};
  chunk.DataChunkType = HttpDataChunkFromMemory;
  chunk.FromMemory.pBuffer = const_cast<void*>(data);
  chunk.FromMemory.BufferLength = static_cast<ULONG>(bytes);
  return chunk;
}

}  // namespace

class LiveFeed::Server {
 public:
  Server(int port, Files files, std::optional<Public> open_to) : files_(std::move(files)), home_(std::format("http://localhost:{}", port)), public_(std::move(open_to)) {
    require(HttpInitialize(HTTPAPI_VERSION_2, HTTP_INITIALIZE_SERVER, nullptr), "HTTP Server API");
    try {
      open();
    } catch (...) {
      close();
      throw;
    }
    for (int i = 0; i < kListeners; ++i) listeners_.emplace_back([this](std::stop_token stop) { listen(stop); });
  }

  ~Server() {
    for (std::jthread& listener : listeners_) listener.request_stop();
    for (Line& line : lines_) line.thread.request_stop();
    HttpShutdownRequestQueue(queue_);  // ปลุกทุกคำสั่งที่ค้างอยู่
    listeners_.clear();
    lines_.clear();
    close();
  }

  void send(Packet packet) {
    {
      const std::scoped_lock lock(mutex_);
      for (Line& line : lines_) line.viewer->add(packet);
    }
    changed_.notify_all();
  }

  std::vector<Order> take_orders() {
    const std::scoped_lock lock(mutex_);
    return std::exchange(orders_, {});
  }

  int viewers() const {
    const std::scoped_lock lock(mutex_);
    return static_cast<int>(std::count_if(lines_.begin(), lines_.end(), [](const Line& line) { return !line.viewer->gone; }));
  }

  int arrivals() const {
    const std::scoped_lock lock(mutex_);
    return arrivals_;
  }

  bool needs_key() const {
    const std::scoped_lock lock(mutex_);
    return std::any_of(lines_.begin(), lines_.end(), [](const Line& line) { return line.viewer->lost && !line.viewer->gone; });
  }

 private:
  static constexpr HTTP_URL_CONTEXT kOwner = 0, kPublic = 1;

  // สายที่ต่อค้างไว้ของหน้าเว็บหนึ่งหน้า
  struct Line {
    std::shared_ptr<Viewer> viewer;
    std::jthread thread;
  };
  struct Saying {
    std::string place;
    double at;
  };

  void open() {
    require(HttpCreateServerSession(HTTPAPI_VERSION_2, &session_, 0), "session");
    require(HttpCreateUrlGroup(session_, &group_, 0), "กลุ่มที่อยู่");
    require(HttpCreateRequestQueue(HTTPAPI_VERSION_2, nullptr, nullptr, 0, &queue_), "คิว");
    HTTP_BINDING_INFO binding{};
    binding.Flags.Present = 1;
    binding.RequestQueueHandle = queue_;
    require(HttpSetUrlGroupProperty(group_, HttpServerBindingProperty, &binding, sizeof(binding)), "ผูกคิว");
    answer_at(home_, kOwner);
    if (public_) answer_at(std::format("http://localhost:{}", public_->port), kPublic);
  }

  void answer_at(const std::string& address, HTTP_URL_CONTEXT door) {
    const ULONG added = HttpAddUrlToUrlGroup(group_, wide(address + "/").c_str(), door, 0);
    if (added == ERROR_ALREADY_EXISTS) throw AlreadyOpen("ไลฟ์เปิดอยู่แล้วที่ " + address);
    if (added == ERROR_SHARING_VIOLATION) throw std::runtime_error("มีโปรแกรมอื่นใช้ " + address + " อยู่");
    require(added, address.c_str());
  }

  void close() {
    if (group_ != 0) HttpCloseUrlGroup(group_);
    if (queue_ != nullptr) HttpCloseRequestQueue(queue_);
    if (session_ != 0) HttpCloseServerSession(session_);
    HttpTerminate(HTTP_INITIALIZE_SERVER, nullptr);
  }

  void listen(std::stop_token stop) {
    std::vector<char> buffer(sizeof(HTTP_REQUEST) + 16384);  // http.sys ไม่รับ header ยาวกว่านี้ตามค่าเริ่มต้น
    while (!stop.stop_requested()) {
      auto* request = reinterpret_cast<HTTP_REQUEST*>(buffer.data());
      *request = {};
      ULONG received = 0;
      ULONG result = HttpReceiveHttpRequest(queue_, HTTP_NULL_ID, 0, request, static_cast<ULONG>(buffer.size()), &received, nullptr);
      if (result == ERROR_MORE_DATA) {
        const HTTP_REQUEST_ID id = request->RequestId;
        buffer.resize(received);
        request = reinterpret_cast<HTTP_REQUEST*>(buffer.data());
        result = HttpReceiveHttpRequest(queue_, id, 0, request, static_cast<ULONG>(buffer.size()), &received, nullptr);
      }
      if (result == NO_ERROR) serve(*request);
    }
  }

  void serve(const HTTP_REQUEST& request) {
    const std::string path = narrow({request.CookedUrl.pAbsPath, request.CookedUrl.AbsPathLength / sizeof(wchar_t)}), origin = header_of(request, "Origin");
    const bool owner = request.UrlContext == kOwner;  // รู้จากประตูที่เข้ามา ไม่ใช่จากสิ่งที่คำขอบอก
    const bool ours = owner ? origin == home_ || origin == std::format("http://localhost:{}", kDevPort) : origin == public_->site;
    // เว็บอื่นที่เปิดอยู่ในเบราว์เซอร์เดียวกันสั่งไลฟ์หรือดูไม่ได้
    if (!from_here(request) || (!origin.empty() && !ours)) return reply(request, 403, "Forbidden", {"text/plain", ""});
    if (request.Verb == HttpVerbPOST && ours && path.starts_with(kOrders)) return accept(request, path.substr(sizeof(kOrders) - 1), owner);
    if (request.Verb != HttpVerbGET) return reply(request, 405, "Method Not Allowed", {"text/plain", ""});
    if (path == kStream) return connect(request, owner ? "" : place_of(request));
    const auto file = files_.find(path);
    if (file == files_.end()) return reply(request, 404, "Not Found", {"text/plain; charset=utf-8", "ไม่พบหน้านี้"});
    reply(request, 200, "OK", file->second);
  }

  void accept(const HTTP_REQUEST& request, std::string name, bool owner) {
    if (!owner && std::ranges::find(kPublicOrders, name) == kPublicOrders.end()) return reply(request, 403, "Forbidden", {"text/plain", ""});
    if (!owner && name == "say" && !may_say(place_of(request))) return reply(request, 429, "Too Many Requests", {"text/plain", ""});
    std::string text;
    std::array<char, 1024> part;
    while (text.size() <= kLongestOrder) {
      ULONG received = 0;
      const ULONG result = HttpReceiveRequestEntityBody(queue_, request.RequestId, 0, part.data(), static_cast<ULONG>(part.size()), &received, nullptr);
      text.append(part.data(), received);
      if (result == NO_ERROR) continue;
      if (result == ERROR_HANDLE_EOF) break;
      return;  // สายหลุด
    }
    if (text.size() > kLongestOrder) return reply(request, 413, "Content Too Large", {"text/plain", ""});
    {
      const std::scoped_lock lock(mutex_);
      orders_.push_back({std::move(name), std::move(text), owner});
    }
    reply(request, 204, "No Content", {"text/plain", ""});
  }

  // คนดูทั่วไปพิมพ์ถี่เกินไปหรือยัง
  bool may_say(const std::string& place) {
    const double now = now_seconds();
    const std::scoped_lock lock(mutex_);
    std::erase_if(sayings_, [now](const Saying& saying) { return now - saying.at > kSayingWindow; });
    const bool again = std::any_of(sayings_.begin(), sayings_.end(), [&](const Saying& saying) { return saying.place == place && now - saying.at < kBetweenSayings; });
    if (again || sayings_.size() >= kSayingsInWindow) return false;
    sayings_.push_back({place, now});
    return true;
  }

  static HTTP_RESPONSE response_of(USHORT status, std::string_view reason, std::string_view type, std::array<HTTP_UNKNOWN_HEADER, 3>& more) {
    more = {{{22, 7, "X-Content-Type-Options", "nosniff"}, {28, 11, "Cross-Origin-Resource-Policy", "same-origin"}, {23, 22, "Content-Security-Policy", "frame-ancestors 'none'"}}};
    HTTP_RESPONSE response{};
    response.StatusCode = status;
    response.pReason = reason.data();
    response.ReasonLength = static_cast<USHORT>(reason.size());
    set_header(response, HttpHeaderContentType, type);
    set_header(response, HttpHeaderCacheControl, "no-store");
    response.Headers.UnknownHeaderCount = static_cast<USHORT>(more.size());
    response.Headers.pUnknownHeaders = more.data();
    return response;
  }

  void reply(const HTTP_REQUEST& request, USHORT status, std::string_view reason, const File& file) {
    std::array<HTTP_UNKNOWN_HEADER, 3> more;
    HTTP_RESPONSE response = response_of(status, reason, file.type, more);
    HTTP_DATA_CHUNK body = chunk_of(file.bytes.data(), file.bytes.size());
    if (!file.bytes.empty()) {
      response.EntityChunkCount = 1;
      response.pEntityChunks = &body;
    }
    ULONG sent = 0;
    HttpSendHttpResponse(queue_, request.RequestId, 0, &response, nullptr, &sent, nullptr, 0, nullptr, nullptr);
  }

  bool has_room(const std::string& from) const {
    const auto watching = [this](const auto& same) { return std::count_if(lines_.begin(), lines_.end(), [&](const Line& line) { return same(line.viewer->from); }); };
    if (static_cast<std::ptrdiff_t>(lines_.size()) >= kMostViewers) return false;
    return from.empty() || (watching([](const std::string& place) { return !place.empty(); }) < kMostPublic && watching([&](const std::string& place) { return place == from; }) < kMostFromOnePlace);
  }

  void connect(const HTTP_REQUEST& request, const std::string& from) {
    std::unique_lock lock(mutex_);
    std::list<Line> left;  // thread ที่จบแล้วต้องไม่รอกันในล็อก
    for (auto line = lines_.begin(); line != lines_.end();) {
      const auto next = std::next(line);
      if (line->viewer->gone) left.splice(left.end(), lines_, line);
      line = next;
    }
    if (has_room(from)) {
      auto viewer = std::make_shared<Viewer>(Viewer{request.RequestId, from});
      lines_.push_back({viewer, std::jthread([this, viewer](std::stop_token stop) { follow(stop, *viewer); })});
      ++arrivals_;
      return;
    }
    lock.unlock();
    reply(request, 503, "Service Unavailable", {"text/plain; charset=utf-8", "ตอนนี้คนดูเต็มแล้ว ลองใหม่อีกครั้งในอีกสักครู่"});
  }

  // ส่งทุกอย่างให้หน้าเว็บหนึ่งหน้าจนหน้านั้นปิด
  void follow(std::stop_token stop, Viewer& viewer) {
    std::array<HTTP_UNKNOWN_HEADER, 3> more;
    HTTP_RESPONSE response = response_of(200, "OK", "application/octet-stream", more);
    ULONG sent = 0;
    bool open = HttpSendHttpResponse(queue_, viewer.request, HTTP_SEND_RESPONSE_FLAG_MORE_DATA, &response, nullptr, &sent, nullptr, 0, nullptr, nullptr) == NO_ERROR;
    while (open) {
      std::optional<Packet> packet;
      {
        std::unique_lock lock(mutex_);
        if (!changed_.wait(lock, stop, [&] { return viewer.gone || !viewer.waiting.empty(); }) || viewer.gone) break;
        packet = std::move(viewer.waiting.front());
        viewer.waiting.pop_front();
      }
      const PacketHead head{static_cast<std::uint32_t>(packet->kind), static_cast<std::uint32_t>(packet->bytes->size()), packet->when, now_seconds()};
      std::array<HTTP_DATA_CHUNK, 2> chunks{chunk_of(&head, sizeof(head)), chunk_of(packet->bytes->data(), packet->bytes->size())};
      open = HttpSendResponseEntityBody(queue_, viewer.request, HTTP_SEND_RESPONSE_FLAG_MORE_DATA, static_cast<USHORT>(chunks.size()), chunks.data(), &sent, nullptr, 0, nullptr, nullptr) == NO_ERROR;
    }
    HttpSendResponseEntityBody(queue_, viewer.request, HTTP_SEND_RESPONSE_FLAG_DISCONNECT, 0, nullptr, &sent, nullptr, 0, nullptr, nullptr);
    const std::scoped_lock lock(mutex_);
    viewer.gone = true;
  }

  const Files files_;
  const std::string home_;
  const std::optional<Public> public_;
  HTTP_SERVER_SESSION_ID session_ = 0;
  HTTP_URL_GROUP_ID group_ = 0;
  HANDLE queue_ = nullptr;

  mutable std::mutex mutex_;
  std::condition_variable_any changed_;
  std::list<Line> lines_;
  std::vector<Order> orders_;
  std::vector<Saying> sayings_;
  int arrivals_ = 0;
  std::vector<std::jthread> listeners_;
};

LiveFeed::LiveFeed(int port, Files files, std::optional<Public> open_to) : server_(std::make_unique<Server>(port, std::move(files), std::move(open_to))) {}
LiveFeed::~LiveFeed() = default;
void LiveFeed::send(Kind kind, double when, std::vector<std::uint8_t> bytes) { server_->send({kind, when, std::make_shared<const std::vector<std::uint8_t>>(std::move(bytes))}); }
std::vector<LiveFeed::Order> LiveFeed::take_orders() { return server_->take_orders(); }
int LiveFeed::viewers() const { return server_->viewers(); }
int LiveFeed::arrivals() const { return server_->arrivals(); }
bool LiveFeed::needs_key() const { return server_->needs_key(); }

LiveFeed::File read_file(const fs::path& path) {
  static const std::map<std::wstring, std::string> kTypes{{L".html", "text/html; charset=utf-8"}, {L".js", "text/javascript; charset=utf-8"}, {L".css", "text/css; charset=utf-8"}, {L".json", "application/json"},
                                                          {L".txt", "text/plain; charset=utf-8"}, {L".svg", "image/svg+xml"}, {L".ico", "image/x-icon"}, {L".png", "image/png"}, {L".jpg", "image/jpeg"}};
  std::ifstream file(path, std::ios::binary);
  if (!file) throw std::runtime_error("เปิดไฟล์ไม่ได้: " + narrow(path.wstring()));
  const auto type = kTypes.find(path.extension().wstring());
  return {type == kTypes.end() ? "application/octet-stream" : type->second, std::string(std::istreambuf_iterator<char>(file), {})};
}

LiveFeed::Files read_site(const fs::path& folder) {
  if (!fs::exists(folder / "index.html")) throw std::runtime_error("ยังไม่ได้สร้างหน้าเว็บของไลฟ์ ให้รัน .\\build.ps1 ก่อน");
  LiveFeed::Files files;
  for (const fs::directory_entry& entry : fs::recursive_directory_iterator(folder)) {
    if (entry.is_regular_file()) files["/" + narrow(fs::relative(entry.path(), folder).generic_wstring())] = read_file(entry.path());
  }
  files["/"] = files.at("/index.html");
  return files;
}

}  // namespace cloneface
