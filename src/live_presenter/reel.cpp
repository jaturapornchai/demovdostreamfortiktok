#include "live_presenter/reel.h"

#include <opencv2/imgcodecs.hpp>
#include <opencv2/videoio.hpp>
#include <stdexcept>
#include <string>

#include "core/text.h"
#include "live_presenter/blend.h"
#include "live_presenter/moves.h"

namespace cloneface {
namespace {

constexpr std::uint64_t kFormat = 0x314C454552ull;  // "REEL1" เปลี่ยนเมื่อวิธีเก็บเปลี่ยน
constexpr int kQuality = 95;                        // JPEG ที่มองไม่ออกว่าต่างจากต้นฉบับ
constexpr std::uint64_t kMostImages = 1'000'000;    // มากกว่านี้คือไฟล์เสีย

struct Header {
  std::uint64_t format, film_size;
  std::int64_t film_time;
  std::uint64_t pictures, spots;
  bool operator==(const Header&) const = default;
};

using Images = std::vector<std::vector<std::uint8_t>>;

Header header_of(const std::filesystem::path& film) {
  return {kFormat, std::filesystem::file_size(film), std::filesystem::last_write_time(film).time_since_epoch().count(), 0, 0};
}

// เขียนชื่ออื่นก่อนแล้วค่อยเปลี่ยนชื่อ ไฟล์ที่เขียนไม่จบจะไม่ถูกใช้
void save(const std::filesystem::path& file, Header header, const Images& pictures, const Images& spots) {
  header.pictures = pictures.size();
  header.spots = spots.size();
  std::vector<std::uint64_t> starts{sizeof(Header) + sizeof(std::uint64_t) * (pictures.size() + spots.size() + 1)};
  for (const Images* images : {&pictures, &spots}) {
    for (const std::vector<std::uint8_t>& image : *images) starts.push_back(starts.back() + image.size());
  }
  std::filesystem::path part = file;
  part += ".part";
  {
    std::ofstream stream(part, std::ios::binary);
    stream.write(reinterpret_cast<const char*>(&header), sizeof(header));
    stream.write(reinterpret_cast<const char*>(starts.data()), static_cast<std::streamsize>(starts.size() * sizeof(starts[0])));
    for (const Images* images : {&pictures, &spots}) {
      for (const std::vector<std::uint8_t>& image : *images) stream.write(reinterpret_cast<const char*>(image.data()), static_cast<std::streamsize>(image.size()));
    }
    stream.close();
    if (!stream) throw std::runtime_error("เขียน " + narrow(part.wstring()) + " ไม่ได้ พื้นที่ดิสก์อาจเต็ม");
  }
  std::filesystem::rename(part, file);
}

}  // namespace

Reel::Reel(const std::filesystem::path& film, std::stop_token stop) {
  std::filesystem::path file = film;
  file.replace_extension(".reel");
  if (open(file, film)) return;
  stream_.close();  // ไฟล์ที่เปิดค้างอยู่เขียนทับไม่ได้
  cv::VideoCapture video(film.string(), cv::CAP_MSMF);
  if (!video.isOpened()) throw std::runtime_error("เปิดวิดีโอ " + narrow(film.filename().wstring()) + " ไม่ได้");
  const Header header = header_of(film);
  Images pictures, spots;
  for (cv::Mat picture; video.read(picture) && !picture.empty();) {
    if (stop.stop_requested()) return;
    if (pictures.size() % MovePlanner::kGrid == 0) cv::imencode(".png", thumbnail(picture), spots.emplace_back());
    cv::imencode(".jpg", picture, pictures.emplace_back(), {cv::IMWRITE_JPEG_QUALITY, kQuality});
  }
  save(file, header, pictures, spots);
  if (!open(file, film)) throw std::runtime_error("อ่าน " + narrow(file.wstring()) + " ไม่ได้");
}

bool Reel::open(const std::filesystem::path& file, const std::filesystem::path& film) {
  stream_ = std::ifstream(file, std::ios::binary);
  Header header{};
  if (!stream_.read(reinterpret_cast<char*>(&header), sizeof(header))) return false;
  Header wanted = header_of(film);
  wanted.pictures = header.pictures;
  wanted.spots = header.spots;
  if (header != wanted || header.pictures > kMostImages || header.spots > kMostImages) return false;
  starts_.resize(header.pictures + header.spots + 1);
  if (!stream_.read(reinterpret_cast<char*>(starts_.data()), static_cast<std::streamsize>(starts_.size() * sizeof(starts_[0])))) return false;
  if (starts_.back() != std::filesystem::file_size(file)) return false;
  pictures_ = static_cast<int>(header.pictures);
  return true;
}

cv::Mat Reel::image(int index) {
  const std::uint64_t start = starts_.at(static_cast<std::size_t>(index)), end = starts_.at(static_cast<std::size_t>(index) + 1);
  std::vector<std::uint8_t> bytes(end - start);
  stream_.seekg(static_cast<std::streamoff>(start));
  if (!stream_.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) throw std::runtime_error("อ่านภาพของวิดีโอไม่ได้");
  return cv::imdecode(bytes, cv::IMREAD_COLOR);
}

cv::Mat Reel::picture(int index) {
  if (index < 0 || index >= pictures_) throw std::out_of_range("ไม่มีภาพนี้ในวิดีโอ");
  return image(index);
}

std::vector<cv::Mat> Reel::spots() {
  std::vector<cv::Mat> spots;
  for (int index = pictures_; index + 1 < static_cast<int>(starts_.size()); ++index) spots.push_back(image(index));
  return spots;
}

}  // namespace cloneface
