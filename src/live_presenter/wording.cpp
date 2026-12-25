#include "live_presenter/wording.h"

#include <algorithm>
#include <array>
#include <cwctype>
#include <optional>

#include "core/text.h"

namespace cloneface {
namespace {

constexpr std::array<const wchar_t*, 10> kDigits = {L"ศูนย์", L"หนึ่ง", L"สอง", L"สาม", L"สี่", L"ห้า", L"หก", L"เจ็ด", L"แปด", L"เก้า"};
constexpr std::array<const wchar_t*, 6> kPlaces = {L"", L"สิบ", L"ร้อย", L"พัน", L"หมื่น", L"แสน"};
constexpr std::size_t kLongestCount = 12;  // ยาวกว่านี้ไม่ใช่จำนวน แต่เป็นรหัส

bool is_digit(wchar_t c) { return c >= L'0' && c <= L'9'; }
bool is_latin(wchar_t c) { return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z'); }
bool is_thai(wchar_t c) { return c >= 0x0E01 && c <= 0x0E5B; }
// สระบนล่าง วรรณยุกต์ และการันต์ ไม่กินที่บนบรรทัด
bool is_mark(wchar_t c) { return c == 0x0E31 || (c >= 0x0E34 && c <= 0x0E3A) || (c >= 0x0E47 && c <= 0x0E4E); }

std::wstring one_by_one(std::wstring_view digits) {
  std::wstring result;
  for (const wchar_t digit : digits) result += kDigits[static_cast<std::size_t>(digit - L'0')];
  return result;
}

// digits ไม่ขึ้นต้นด้วยศูนย์ after คือมีหลักที่ใหญ่กว่าอยู่ข้างหน้า ซึ่งทำให้ 1 ตัวท้ายอ่านว่าเอ็ด
std::wstring below_million(std::wstring_view digits, bool after) {
  std::wstring result;
  for (std::size_t i = 0; i < digits.size(); ++i) {
    const std::size_t place = digits.size() - 1 - i;
    const wchar_t digit = digits[i];
    if (digit == L'0') continue;
    if (place == 1 && digit == L'1') {
      result += L"สิบ";
    } else if (place == 1 && digit == L'2') {
      result += L"ยี่สิบ";
    } else if (place == 0 && digit == L'1' && (after || digits.size() > 1)) {
      result += L"เอ็ด";
    } else {
      result += kDigits[static_cast<std::size_t>(digit - L'0')];
      result += kPlaces[place];
    }
  }
  return result;
}

std::wstring count(std::wstring_view digits) {
  const std::size_t first = digits.find_first_not_of(L'0');
  if (first == std::wstring_view::npos) return kDigits[0];
  digits.remove_prefix(first);
  if (digits.size() <= 6) return below_million(digits, false);
  return below_million(digits.substr(0, digits.size() - 6), false) + L"ล้าน" + below_million(digits.substr(digits.size() - 6), true);
}

std::wstring thai_number(std::wstring_view text) {
  std::wstring digits;
  for (const wchar_t c : text) {
    if (c != L',') digits += c;
  }
  const std::size_t point = digits.find(L'.');
  const std::wstring_view whole = std::wstring_view(digits).substr(0, point);
  const bool code = whole.size() > kLongestCount || (whole.size() > 1 && whole.front() == L'0');
  std::wstring result = code ? one_by_one(whole) : count(whole);
  if (point != std::wstring::npos) result += L"จุด" + one_by_one(std::wstring_view(digits).substr(point + 1));
  return result;
}

std::wstring plain_digits(std::string_view text) {
  std::wstring result = wide(text);
  for (wchar_t& c : result) {
    if (c >= 0x0E50 && c <= 0x0E59) c = static_cast<wchar_t>(L'0' + (c - 0x0E50));
  }
  return result;
}

// ความยาวของเลขที่เริ่มตรงนี้ รวมเครื่องหมายคั่นหลักพันและจุดทศนิยม
std::size_t number_length(std::wstring_view text) {
  std::size_t length = 0;
  while (length < text.size() && is_digit(text[length])) ++length;
  while (length > 0 && length + 3 < text.size() && text[length] == L',' && std::all_of(text.begin() + length + 1, text.begin() + length + 4, is_digit)) length += 4;
  if (length > 0 && length + 1 < text.size() && text[length] == L'.' && is_digit(text[length + 1])) {
    ++length;
    while (length < text.size() && is_digit(text[length])) ++length;
  }
  return length;
}

bool same(std::wstring_view a, std::wstring_view b) {
  return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](wchar_t x, wchar_t y) { return std::towlower(x) == std::towlower(y); });
}

// คำอ่านของคำที่เริ่มตรงนี้ เลือกคำที่ยาวที่สุดก่อน คำภาษาอังกฤษต้องตรงทั้งคำ
std::optional<std::pair<std::size_t, std::wstring>> spoken_at(std::wstring_view text, std::size_t at, const SpokenWords& spoken) {
  std::optional<std::pair<std::size_t, std::wstring>> best;
  for (const auto& [word, reading] : spoken) {
    const std::wstring key = wide(word);
    if (key.empty() || (best && best->first >= key.size()) || !same(text.substr(at, key.size()), key)) continue;
    const bool cut_before = at > 0 && is_latin(text[at - 1]) && is_latin(key.front());
    const bool cut_after = at + key.size() < text.size() && is_latin(text[at + key.size()]) && is_latin(key.back());
    if (!cut_before && !cut_after) best = {key.size(), wide(reading)};
  }
  return best;
}

// 36-44 อ่านว่า 36 ถึง 44
bool is_range(std::wstring_view text, std::size_t at) {
  return (text[at] == L'-' || text[at] == L'–') && at > 0 && is_digit(text[at - 1]) && at + 1 < text.size() && is_digit(text[at + 1]);
}

std::wstring trimmed(std::wstring_view text) {
  std::wstring result;
  for (const wchar_t c : text) {
    if (c == L' ' && (result.empty() || result.back() == L' ')) continue;
    result += c;
  }
  while (!result.empty() && result.back() == L' ') result.pop_back();
  return result;
}

constexpr std::size_t kShortest = 14, kLongest = 45;  // ตัวอักษรต่อประโยค ยาวกว่านี้คนดูรอเสียงนาน

// จบประโยคด้วยคำลงท้ายแล้วเว้นวรรค หรือยาวเกินไปแล้วเจอเว้นวรรคที่ไม่ได้คั่นตัวเลขกับหน่วย คืนตำแหน่งหลังคำนั้น
std::size_t sentence_end(std::wstring_view text) {
  for (std::size_t i = 0; i < text.size(); ++i) {
    if (text[i] == L'\n') return i + 1;
    const std::wstring_view before = text.substr(0, i);
    const std::size_t length = static_cast<std::size_t>(std::count_if(before.begin(), before.end(), [](wchar_t c) { return !is_mark(c); }));
    if (text[i] != L' ' || length < kShortest) continue;
    constexpr std::wstring_view kEndings[] = {L"ค่ะ", L"คะ", L"ค่า", L"จ้า", L"น้า", L"นะ", L"เนอะ", L"?", L"!"};
    if (std::any_of(std::begin(kEndings), std::end(kEndings), [before](std::wstring_view word) { return before.ends_with(word); })) return i + 1;
    const auto is_number = [](wchar_t c) { return c >= L'0' && c <= L'9'; };
    if (length > kLongest && i + 1 < text.size() && !is_number(text[i - 1]) && !is_number(text[i + 1])) return i + 1;
  }
  return 0;
}

}  // namespace

std::string thai_number(std::string_view digits) { return narrow(thai_number(std::wstring_view(plain_digits(digits)))); }

std::string speakable(std::string_view text, const SpokenWords& spoken) {
  const std::wstring source = plain_digits(text);
  std::wstring result;
  for (std::size_t i = 0; i < source.size();) {
    const std::wstring_view rest = std::wstring_view(source).substr(i);
    if (const std::size_t length = number_length(rest); length > 0) {
      result += thai_number(rest.substr(0, length));
      i += length;
      continue;
    }
    if (const auto word = spoken_at(source, i, spoken)) {
      result += word->second;
      i += word->first;
      continue;
    }
    const wchar_t c = source[i];
    if (is_range(source, i)) {
      result += L"ถึง";
    } else if (c == L'%') {
      result += L"เปอร์เซ็นต์";
    } else if (c == L'฿') {
      result += L"บาท";
    } else if (is_thai(c) || is_latin(c) || c == L',' || c == L'?' || c == L'!') {
      result += c;
    } else {
      result += L' ';
    }
    ++i;
  }
  return narrow(trimmed(result));
}

bool is_readable(std::string_view text, const SpokenWords& spoken) {
  const std::string words = speakable(text, spoken);
  return std::none_of(words.begin(), words.end(), [](char c) { return is_latin(static_cast<unsigned char>(c)); }) &&
         std::none_of(text.begin(), text.end(), [](unsigned char c) { return c >= 0xE3 && c <= 0xED; });  // ไบต์แรกของอักษรจีน ญี่ปุ่น เกาหลี (U+3000 ถึง U+DFFF)
}

std::vector<std::string> numbers_in(std::string_view text) {
  const std::wstring source = plain_digits(text);
  std::vector<std::string> result;
  for (std::size_t i = 0; i < source.size();) {
    const std::size_t length = number_length(std::wstring_view(source).substr(i));
    if (length > 0) {
      std::string number = narrow(source.substr(i, length));
      std::erase(number, ',');
      result.push_back(std::move(number));
    }
    i += std::max<std::size_t>(length, 1);
  }
  return result;
}

std::size_t letters_in(std::string_view text) {
  const std::wstring value = wide(text);
  return static_cast<std::size_t>(std::count_if(value.begin(), value.end(), [](wchar_t c) { return !is_mark(c); }));
}

std::vector<std::string> SentenceSplitter::add(std::string_view text) {
  waiting_ += text;
  // ตัวอักษรท้ายอาจมาไม่ครบไบต์ ถอยไปถึงต้นตัวอักษรนั้นก่อน
  std::size_t whole = waiting_.size();
  while (whole > 0 && (static_cast<unsigned char>(waiting_[whole - 1]) & 0xC0) == 0x80) --whole;
  if (whole > 0 && static_cast<unsigned char>(waiting_[whole - 1]) >= 0xC0) --whole;
  else whole = waiting_.size();
  std::wstring ready = wide(std::string_view(waiting_).substr(0, whole));
  const std::string partial = waiting_.substr(whole);
  std::vector<std::string> result;
  while (const std::size_t end = sentence_end(ready)) {
    std::wstring sentence = ready.substr(0, end);
    std::replace(sentence.begin(), sentence.end(), L'\n', L' ');
    ready.erase(0, end);
    if (sentence = trimmed(sentence); !sentence.empty()) result.push_back(narrow(sentence));
  }
  waiting_ = narrow(ready) + partial;
  return result;
}

std::string SentenceSplitter::rest() {
  const std::string result = narrow(trimmed(wide(waiting_)));
  waiting_.clear();
  return result;
}

}  // namespace cloneface
