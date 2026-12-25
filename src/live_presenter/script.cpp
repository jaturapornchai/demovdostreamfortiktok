#include "live_presenter/script.h"

#include <algorithm>
#include <format>
#include <fstream>
#include <iterator>
#include <sstream>
#include <stdexcept>
#include <string_view>

namespace cloneface {
namespace {

std::string trimmed(std::string_view text) {
  constexpr std::string_view kBlank = " \t\r";
  const std::size_t first = text.find_first_not_of(kBlank);
  if (first == std::string_view::npos) return {};
  return std::string(text.substr(first, text.find_last_not_of(kBlank) - first + 1));
}

}  // namespace

Script parse_script(const std::string& text) {
  Script script;
  std::istringstream lines(text.starts_with("\xEF\xBB\xBF") ? text.substr(3) : text);
  std::string raw;
  for (int number = 1; std::getline(lines, raw); ++number) {
    const std::string line = trimmed(raw);
    if (line.empty() || line.starts_with("//")) continue;
    const auto after = [&line](std::string_view mark) { return trimmed(std::string_view(line).substr(mark.size())); };
    if (line.starts_with("ป้าย:")) {
      script.badge = after("ป้าย:");
    } else if (line.starts_with("รายการ:")) {
      script.series = after("รายการ:");
    } else if (line.starts_with("ชวนติดตาม:")) {
      script.invite.push_back(after("ชวนติดตาม:"));
    } else if (line.starts_with("#")) {
      script.slides.push_back({after("#"), {}, {}});
    } else if (line.starts_with("-") || line.starts_with(">")) {
      if (script.slides.empty()) throw std::runtime_error(std::format("บทพูดบรรทัด {}: ต้องมีหัวข้อ (ขึ้นต้นด้วย #) ก่อน", number));
      Slide& slide = script.slides.back();
      (line.front() == '-' ? slide.points : slide.captions).push_back(after(line.substr(0, 1)));
    } else {
      throw std::runtime_error(std::format("บทพูดบรรทัด {}: ต้องขึ้นต้นด้วย # - > หรือ ป้าย: รายการ: ชวนติดตาม:", number));
    }
  }
  if (script.slides.empty()) throw std::runtime_error("บทพูดยังไม่มีหัวข้อ (บรรทัดที่ขึ้นต้นด้วย #)");
  return script;
}

Script load_script(const std::filesystem::path& path) {
  std::ifstream file(path, std::ios::binary);
  if (!file) throw std::runtime_error("ไม่พบบทพูด " + path.filename().string());
  return parse_script(std::string(std::istreambuf_iterator<char>(file), {}));
}

std::vector<Step> steps_of(const Script& script) {
  std::vector<Step> steps;
  for (std::size_t slide = 0; slide < script.slides.size(); ++slide) {
    for (std::size_t caption = 0; caption < std::max<std::size_t>(1, script.slides[slide].captions.size()); ++caption) steps.push_back({slide, caption});
  }
  return steps;
}

}  // namespace cloneface
