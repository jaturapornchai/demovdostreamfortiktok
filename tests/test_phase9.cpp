// ตรวจโหมดไลฟ์: คำอ่านไทย การตัดประโยค ข้อมูลร้าน ตัวตรวจคำพูด คำตอบแบบทยอยส่ง และปากต้องขยับตามเสียง
// ใช้: test_phase9 <โฟลเดอร์โปรเจกต์>

#include <windows.h>
#include <winhttp.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <iterator>
#include <memory>
#include <mutex>
#include <numeric>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>
#include <opencv2/videoio.hpp>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "core/desktop.h"
#include "live_presenter/audience.h"
#include "live_presenter/brain.h"
#include "live_presenter/footage.h"
#include "live_presenter/framing.h"
#include "live_presenter/game.h"
#include "live_presenter/host.h"
#include "live_presenter/live_feed.h"
#include "live_presenter/moves.h"
#include "live_presenter/painter.h"
#include "live_presenter/reel.h"
#include "live_presenter/shop.h"
#include "live_presenter/speech_motion.h"
#include "live_presenter/talker.h"
#include "live_presenter/video_encoder.h"
#include "live_presenter/viewers.h"
#include "live_presenter/wording.h"

namespace fs = std::filesystem;
using namespace cloneface;

namespace {

int failures = 0;

void same(const std::string& name, const std::string& value, const std::string& wanted) {
  const bool passed = value == wanted;
  failures += !passed;
  std::printf("%s %s: \"%s\"%s\n", passed ? "ผ่าน" : "ไม่ผ่าน", name.c_str(), value.c_str(), passed ? "" : (" ต้องได้ \"" + wanted + "\"").c_str());
}
void holds(const std::string& name, bool passed) {
  failures += !passed;
  std::printf("%s %s\n", passed ? "ผ่าน" : "ไม่ผ่าน", name.c_str());
}
void at_most(const std::string& name, double value, double limit) {
  const bool passed = value <= limit;
  failures += !passed;
  std::printf("%s %s: %.4f (เกณฑ์ <= %.4g)\n", passed ? "ผ่าน" : "ไม่ผ่าน", name.c_str(), value, limit);
}
void at_least(const std::string& name, double value, double limit) {
  const bool passed = value >= limit;
  failures += !passed;
  std::printf("%s %s: %.4f (เกณฑ์ >= %.4g)\n", passed ? "ผ่าน" : "ไม่ผ่าน", name.c_str(), value, limit);
}

std::string joined(const std::vector<std::string>& parts) {
  std::string result;
  for (const std::string& part : parts) result += (result.empty() ? "" : "|") + part;
  return result;
}

void test_numbers() {
  const std::pair<const char*, const char*> cases[] = {
      {"0", "ศูนย์"},           {"1", "หนึ่ง"},           {"10", "สิบ"},
      {"11", "สิบเอ็ด"},        {"20", "ยี่สิบ"},         {"21", "ยี่สิบเอ็ด"},
      {"101", "หนึ่งร้อยเอ็ด"}, {"199", "หนึ่งร้อยเก้าสิบเก้า"}, {"1,250", "หนึ่งพันสองร้อยห้าสิบ"},
      {"1000000", "หนึ่งล้าน"}, {"23.5", "ยี่สิบสามจุดห้า"},     {"0812345678", "ศูนย์แปดหนึ่งสองสามสี่ห้าหกเจ็ดแปด"},
  };
  for (const auto& [digits, words] : cases) same(std::string("คำอ่านเลข ") + digits, thai_number(digits), words);
}

void test_speakable(const Shop& shop) {
  same("คำพูด: ช่วงเลขและอีโมจิ", speakable("ไซซ์ 36-44 ค่ะ 😊", shop.spoken), "ไซซ์ สามสิบหกถึงสี่สิบสี่ ค่ะ");
  same("คำพูด: เปอร์เซ็นต์และบาท", speakable("ลด 5% เหลือ ฿199", {}), "ลด ห้าเปอร์เซ็นต์ เหลือ บาทหนึ่งร้อยเก้าสิบเก้า");
  same("คำพูด: คำอังกฤษตามพจนานุกรม", speakable("สี navy ค่ะ", {{"navy", "กรมท่า"}}), "สี กรมท่า ค่ะ");
  for (const char* text : {"รองเท้าแตะ或是อย่างอื่นคะ", "Capacity ตั้ง 900 มิลลิลิตร"}) holds(std::string("คำพูด: ไม่พูดประโยคที่อ่านเป็นไทยไม่ได้: ") + text, !is_readable(text, shop.spoken));
  holds("คำพูด: คำอังกฤษที่มีคำอ่านพูดได้", is_readable("พื้น EVA นุ่ม 289 บาทค่ะ 😊", shop.spoken));
  same("เลขในข้อความ", joined(numbers_in("๑๙๙ บาท ส่ง 1,250 ชิ้น 23.5 ซม.")), "199|1250|23.5");
}

void test_sentences() {
  const std::string text = "มีไซซ์ 36 ถึง 44 ค่ะ ใส่สบายมากเลยนะคะ\nกดตะกร้าได้เลย";
  for (const std::size_t step : {std::size_t{1}, std::size_t{4}, text.size()}) {  // ท่อนละไม่กี่ไบต์จึงขาดกลางตัวอักษร
    SentenceSplitter splitter;
    std::vector<std::string> parts;
    for (std::size_t i = 0; i < text.size(); i += step) {
      for (std::string& part : splitter.add(std::string_view(text).substr(i, step))) parts.push_back(std::move(part));
    }
    parts.push_back(splitter.rest());
    same("ตัดประโยค ท่อนละ " + std::to_string(step) + " ไบต์", joined(parts), "มีไซซ์ 36 ถึง 44 ค่ะ|ใส่สบายมากเลยนะคะ|กดตะกร้าได้เลย");
  }
  SentenceSplitter splitter;  // ไม่มีคำลงท้ายเลย ต้องตัดเอง แต่ไม่แยกตัวเลขจากหน่วย
  const std::vector<std::string> parts = splitter.add("แก้วใบนี้สีเขียวพาสเทลวางในครัวน่ารักมากเลย เก็บเย็นได้นานถึง 12 ชั่วโมง ถือสบายเพราะมีหูจับ");
  same("ตัดประโยคยาว", joined(parts), "แก้วใบนี้สีเขียวพาสเทลวางในครัวน่ารักมากเลย เก็บเย็นได้นานถึง 12 ชั่วโมง");
}

void test_stream() {
  const std::string bytes =
      "data: {\"choices\":[{\"delta\":{\"role\":\"assistant\",\"content\":\"\"}}]}\n\n: keep-alive\n\n"
      "data: {\"choices\":[{\"delta\":{\"content\":\"มีค่ะ\"}}]}\r\n\r\n"
      "data: {\"choices\":[{\"delta\":{\"content\":\" พี่ๆ\"},\"finish_reason\":\"stop\"}],"
      "\"usage\":{\"prompt_tokens\":100,\"completion_tokens\":7,\"prompt_tokens_details\":{\"cached_tokens\":60}}}\n\ndata: [DONE]\n\n";
  for (const std::size_t step : {std::size_t{1}, std::size_t{7}, bytes.size()}) {
    StreamReader reader;
    std::string text;
    for (std::size_t i = 0; i < bytes.size(); i += step) text += reader.add(std::string_view(bytes).substr(i, step));
    same("คำตอบทยอยส่ง ท่อนละ " + std::to_string(step) + " ไบต์", text, "มีค่ะ พี่ๆ");
    holds("คำตอบทยอยส่ง: รู้ว่าจบและนับ token", reader.finished() && reader.usage().cached == 60 && reader.usage().fresh == 40 && reader.usage().written == 7);
  }
}

// ร้านขายแก้วใบละ 289 บาท ค่าส่ง 30 บาท ครบ 300 บาทส่งฟรี
void test_shipping(Shop shop) {
  shop.products = {{"แก้ว", "แก้ว", 289, {}, {}}};
  shop.shipping = 30;
  shop.free_shipping_from = 300;
  for (const char* wrong : {"กดตะกร้าใบเดียวส่งฟรี 289 บาทน้า", "289 บาทส่งฟรีน้า", "ใบเดียวก็ส่งฟรีค่ะ", "ส่งฟรีด้วยน้า", "ซื้อ 1 ใบ ส่งฟรี", "289 บาท ไม่มีค่าส่งค่ะ"}) {
    holds(std::string("ค่าส่ง: พูดไม่ได้ ") + wrong, overpromises_shipping(shop, wrong));
  }
  for (const char* right : {"ซื้อครบ 300 บาท ส่งฟรีค่ะ", "2 ใบ 578 บาท ส่งฟรีเลย", "กด 2 ใบส่งฟรีเลยน้า", "ใบเดียวยังไม่ส่งฟรีนะคะ", "289 บาท บวกค่าส่ง 30 บาทค่ะ"}) {
    holds(std::string("ค่าส่ง: พูดได้ ") + right, !overpromises_shipping(shop, right));
  }
  holds("ค่าส่ง: ประโยคที่พูดแทนถูกเอง", !overpromises_shipping(shop, shipping_terms(shop)));
}

void test_shop(const Shop& shop) {
  std::string text = "[2] กระเป๋าใบนี้ค่ะ";
  const std::size_t product = take_product(text, shop.products.size());
  holds("เลขสินค้าต้นคำตอบ", product == 2 && text == "กระเป๋าใบนี้ค่ะ");
  text = "[9] ไม่มีสินค้านี้";
  holds("เลขสินค้าที่ไม่มี", take_product(text, shop.products.size()) == 0 && text == "ไม่มีสินค้านี้");
  bool pictures = fs::exists(shop.host_picture);
  for (const Product& item : shop.products) pictures = pictures && fs::exists(item.picture);
  holds("ข้อมูลร้าน: ภาพครบ", pictures);

  const Censor censor(shop);
  const std::string price = std::to_string(shop.products[0].price), three = std::to_string(3 * shop.products[0].price + shop.shipping);
  holds("ตรวจคำพูด: ราคาจริงพูดได้", censor.allows("ราคา " + price + " บาทค่ะ", ""));
  holds("ตรวจคำพูด: ยอดรวม 3 คู่พร้อมค่าส่งพูดได้", censor.allows("รวม " + three + " บาทค่ะ", ""));
  holds("ตรวจคำพูด: ราคาแต่งพูดไม่ได้", !censor.allows("ลดเหลือ 77 บาทค่ะ", "ลดได้ไหม"));
  holds("ตรวจคำพูด: เลขที่ลูกค้าถามพูดได้", censor.allows("ไซซ์ 52 ไม่มีค่ะ", "มีไซซ์ 52 ไหม"));
  holds("ตรวจคำพูด: อ้างว่าเป็นคนจริงไม่ได้", !censor.allows("หนูเป็นคนจริงค่ะ", ""));
  holds("ตรวจคำพูด: บอกว่าไม่ใช่คนจริงได้", censor.allows("หนูไม่ใช่คนจริงนะคะ", ""));
  holds("ตรวจคำพูด: คำตอบเรื่องเอไอที่เตรียมไว้ผ่าน", censor.allows(shop.ai_answer, "") && censor.allows(shop.unknown_answer, ""));
  for (const Faq& entry : shop.faq) holds("ตรวจคำพูด: คำตอบที่เตรียมไว้ผ่าน (" + entry.words.front() + ")", censor.allows(entry.answer, "") && !overpromises_shipping(shop, entry.answer));
  test_shipping(shop);
  holds("อ่านข้อความ: คำถามปกติ", censor.may_read("มีไซซ์ 40 ไหมคะ"));
  holds("อ่านข้อความ: เบอร์โทรไม่อ่าน", !censor.may_read("โทร 081-234-5678 นะ"));
  holds("อ่านข้อความ: ลิงก์ไม่อ่าน", !censor.may_read("ดูที่ https://example.com"));
  holds("อ่านข้อความ: คำต้องห้ามไม่อ่าน", !censor.may_read("ก " + shop.never_read.front() + " ข"));
  same("คำตอบสำรอง: ถามว่าเป็นคนจริงไหม", prepared_answer(shop, "คนจริงหรือเปล่า"), shop.ai_answer);
  same("คำตอบสำรอง: ไม่รู้ก็บอกว่าไม่รู้", prepared_answer(shop, "วันนี้หวยออกอะไร"), shop.unknown_answer);
}

// ร้านที่ใช้จริงต้องไม่มีคำที่ตัวตรวจไม่ให้พูด เพราะคำตอบสำรองกับบทขายสำรองพูดออกไปตรงๆ
void test_real_shop(const Shop& shop) {
  const Censor censor(shop);
  bool pictures = fs::exists(shop.host_picture), spoken = !shop.faq.empty();
  for (const Product& item : shop.products) pictures = pictures && fs::exists(item.picture);
  for (const Faq& entry : shop.faq) spoken = spoken && censor.allows(entry.answer, "");
  holds("ร้านจริง: ภาพครบ", pictures);
  holds("ร้านจริง: คำตอบที่เตรียมไว้พูดได้ทุกข้อ", spoken);
}

// ท่าต้องเข้ากับเรื่องในประโยค และคำที่บังเอิญซ่อนอยู่ในคำอื่นต้องไม่หลอก
void test_moves(const Shop& shop) {
  const std::pair<const char*, const char*> cases[] = {
      {"สวัสดีค่ะพี่ๆ ที่เพิ่งเข้ามา", "wave"},
      {"กดตะกร้ามุมซ้ายล่างได้เลยน้า", "basket"},
      {"ฝาใสเปิดได้ 2 แบบเลยค่ะ", "lid"},
      {"หูจับข้างแก้ว ถือง่ายมาก", "handle"},
      {"เก็บเย็นได้ราว 12 ชั่วโมงเลยนะ", "steel"},
      {"วางในรถส่วนใหญ่ได้ค่ะ", "base"},
      {"ใบละ 289 บาทค่ะ", "show"},
      {"ค่าส่ง 30 บาทนะคะ", "count"},
      {"ฝากกดหัวใจให้หนูด้วยน้า", "thanks"},
      {"ฝากแก้วเก็บเย็นใบนี้ด้วยน้า", ""},
      {"หนูสามารถรอได้ค่ะ", ""},
  };
  for (const auto& [text, wanted] : cases) {
    const std::optional<std::size_t> move = move_for(shop, text);
    same(std::string("ท่าของประโยค ") + text, move ? shop.moves[*move].name : "", wanted);
  }
  bool reserved = true, opened = true;
  for (const char* name : {"read", "plead", "show", "explain"}) reserved = reserved && move_named(shop, name);
  for (const Pitch& pitch : shop.pitches) opened = opened && move_named(shop, pitch.move);
  const std::optional<std::size_t> handle = move_named(shop, "handle"), wave = move_named(shop, "wave");
  const char* plain = "ใช้ได้ทุกวันเลยค่ะ";
  holds("ท่า: ประโยคทั่วไปถือท่าของเรื่องเดิมต่อ", move_after(shop, plain, false, true, handle) == handle);
  holds("ท่า: ไม่โบกมือค้าง", move_after(shop, plain, false, true, wave) == move_named(shop, "show"));
  holds("ท่า: เรื่องใหม่เปลี่ยนท่า", move_after(shop, "ฝาใสเปิดได้ 2 แบบเลยค่ะ", false, true, handle) == move_named(shop, "lid"));
  holds("ท่า: อ้อนแล้วใช้ท่าอ้อน", move_after(shop, plain, true, true, handle) == move_named(shop, "plead"));
  holds("ท่า: มีท่าที่โปรแกรมเรียกใช้ครบ", reserved);
  holds("ท่า: ทุกแนวการขายมีท่าเปิด", opened);
}

void test_cue_sheet() {
  CueSheet cues;
  cues.plan({1, 10, 12});
  cues.plan({1, 11, 14});  // เวลาจริงของท่าเดิม
  holds("แผนท่า: ท่าเดิมต่อกันเป็นท่าเดียว", cues.ahead(0).size() == 1 && cues.ahead(0)[0].start == 10 && cues.ahead(0)[0].end == 14);
  cues.plan({2, 14, 16});
  cues.plan({3, 13, 15});
  const std::vector<Cue> ahead = cues.ahead(0);
  holds("แผนท่า: ของใหม่แทนที่วางไว้หลังจากนั้น", ahead.size() == 2 && ahead[0].end == 13 && ahead[1].move == 3);
  holds("แผนท่า: ที่จบไปแล้วไม่ต้องไป", cues.ahead(13).size() == 1);
  cues.clear();
  holds("แผนท่า: ล้างได้", cues.ahead(0).empty());
}

void test_game() {
  const std::vector<std::string> choices{"6 ชั่วโมง", "12 ชั่วโมง"};
  const std::pair<const char*, int> cases[] = {{"1", 1}, {"ข้อ 2 ค่ะ", 2}, {"ตอบ2ครับ", 2}, {"12 ชั่วโมง", 2}, {"เอา 2 ใบ", 0}, {"3", 0}, {"12", 0}, {"ราคาเท่าไร", 0}, {"ค่ะ", 0}, {"", 0}};
  for (const auto& [text, wanted] : cases) same(std::string("เกม: ข้อความ ") + text, std::to_string(choice_in(text, choices).value_or(0)), std::to_string(wanted));
  GameBoard board;
  holds("เกม: ยังไม่เปิดไม่นับ", !board.vote("แอน", "1", 5) && !board.view(5));
  board.open({"กี่ชั่วโมง", choices, 2, "", ""}, 10, 100);
  holds("เกม: ก่อนถามจบยังไม่ขึ้นจอ", !board.view(9) && !board.vote("แอน", "1", 9));
  holds("เกม: นับคำตอบ ไม่นับคำถามอื่น", board.vote("แอน", "1", 11) && board.vote("บีม", "2", 12) && !board.vote("ต้น", "ส่งฟรีไหม", 13));
  board.vote("แอน", "ข้อ 2", 14);
  const auto open = board.view(15);
  holds("เกม: เปลี่ยนใจได้ คนละหนึ่งเสียง", open && open->counts == std::vector<int>{0, 2} && !open->revealed && board.votes().size() == 2);
  board.reveal(20, 34);
  holds("เกม: เฉลยแล้วไม่รับเพิ่ม", !board.vote("ต้น", "1", 21) && board.view(21)->revealed);
  holds("เกม: ผลหายไปเมื่อครบเวลา", !board.view(35));
  board.open({"กี่ชั่วโมง", choices, 2, "", ""}, 40, 100);
  board.vote("แอน", "1", 41);
  board.close();
  holds("เกม: เลิกกลางคันแล้วหายไปทันที", !board.view(42) && !board.vote("แอน", "1", 42) && board.votes().empty());
}

void test_audience() {
  Audience audience;
  const auto is = [&](bool looking, bool watching) { return audience.looking() == looking && audience.watching() == watching; };
  audience.follow(0, 0, 100);
  holds("คนดู: ยังไม่มีใครมา พัก", is(false, false));
  audience.follow(1, 1, 101);
  holds("คนดู: เปิดหน้าเข้ามา วาดทันทีแต่ยังไม่พูด", is(true, false));
  audience.follow(1, 1, 102 + Audience::kDoor);
  holds("คนดู: เปิดหน้าทิ้งไว้ไม่กดเข้าดู พัก", is(false, false));
  audience.enter();
  audience.follow(1, 1, 103 + Audience::kDoor);
  holds("คนดู: กดเข้าดูแล้วเริ่มทันที", is(true, true));
  audience.follow(1, 1, 9000);
  holds("คนดู: ดูนานแค่ไหนก็ไม่พัก", is(true, true));
  audience.follow(0, 1, 9001);
  holds("คนดู: ออกหมดแล้วพักทันที", is(false, false));
  audience.follow(1, 2, 9002);
  holds("คนดู: คนใหม่ต้องกดเข้าดูเอง", is(true, false));
  Audience gone;
  gone.follow(0, 0, 100);
  holds("คนดู: ยังไม่มีใครมา ไม่ต้องโหลดโมเดล", !gone.needed());
  gone.follow(1, 1, 101);
  holds("คนดู: เปิดหน้าเข้ามา เริ่มโหลดทันที", gone.needed());
  gone.follow(0, 1, 100 + Audience::kLinger);
  holds("คนดู: เพิ่งออก เก็บโมเดลไว้ก่อน", gone.needed());
  gone.follow(0, 1, 102 + Audience::kLinger);
  holds("คนดู: ออกไปนานแล้ว คืนหน่วยความจำ", !gone.needed());
  gone.follow(0, 1, 103 + Audience::kLinger);
  holds("คนดู: ไม่มีใครกลับมา ไม่โหลดซ้ำ", !gone.needed());
}

// ทุกอย่างที่เจ้าของร้านเขียนไว้ต้องอ่านออกเสียงได้และตรงกับข้อมูลสินค้า
void test_real_games(const Shop& shop) {
  const Censor censor(shop);
  bool readable = true, honest = true;
  for (const Game& game : shop.games) {
    readable = readable && is_readable(game.ask, shop.spoken) && is_readable(game.reveal, shop.spoken);
    honest = honest && censor.allows(game.reveal, "") && (game.right == 0 || game.reveal.find("ข้อ " + std::to_string(game.right)) != std::string::npos);
  }
  holds("เกมของร้าน: อ่านออกเสียงได้ทั้งหมด", readable && !shop.games.empty());
  holds("เกมของร้าน: คำเฉลยตรงกับข้อที่ถูกและข้อมูลร้าน", honest);
  bool noted = !shop.notes.empty();
  for (const Note& note : shop.notes) noted = noted && censor.allows(note.label + " " + note.value, "");
  holds("ป้ายข้อมูล: เลขทุกตัวมาจากข้อมูลร้าน", noted);
  same("ป้ายข้อมูล: ขึ้นตามเรื่องที่พูด", note_for(shop, "เก็บเย็นได้ราว 12 ชั่วโมงเลยนะ")->value, "12 ชั่วโมง");
  holds("ป้ายข้อมูล: ประโยคทั่วไปไม่มีป้าย", note_for(shop, "แก้วเก็บเย็นใบนี้น่ารักนะ") == nullptr);
}

// กล้องต้องเลื่อนช้าจนไม่เห็นเป็นหัวใหญ่ขึ้นเล็กลง
void test_framing() {
  Framing framing;
  double fastest = 0, jerk = 0, before = Framing::kWide.closeup, speed = 0;
  float most = 0;
  for (double now = 100; now < 160; now += 1.0 / 60) {
    const bool close = static_cast<int>(now) % 2 == 0;  // คำพูดเปลี่ยนเรื่องทุกวินาที
    const Framing::Shot shot = framing.follow(close ? Framing::kHands : Framing::kWide, now);
    const double moved = (shot.closeup - before) * 60;
    fastest = std::max(fastest, std::abs(moved));
    jerk = std::max(jerk, std::abs(moved - speed));
    speed = moved;
    before = shot.closeup;
    most = std::max(most, shot.closeup);
  }
  at_most("กล้อง: ขยายเร็วสุดต่อวินาที", fastest, 0.09);
  at_most("กล้อง: ความเร็วไม่เปลี่ยนกะทันหัน", jerk, 0.01);
  at_most("กล้อง: ไม่เลยเป้า", most, Framing::kHands.closeup + 0.001);
  at_least("กล้อง: เข้าใกล้จริง", most, 1.12);
}

// สองตอนที่เดินผ่านท่าเดียวกันสวนทางกัน
void test_planner() {
  constexpr int kSpots = 100, kGrid = MovePlanner::kGrid;
  const Flaw flaw{200, 220};
  const std::vector<MovePlanner::Reel> reels{{kSpots, {flaw}}, {kSpots, {}}};
  cv::Mat clashes(2 * kSpots, 2 * kSpots, CV_32F);
  const auto pose = [](int spot) { return spot < kSpots ? spot : 2 * kSpots - spot; };
  for (int i = 0; i < clashes.rows; ++i) {
    for (int j = 0; j < clashes.cols; ++j) clashes.at<float>(i, j) = 13.0f * static_cast<float>(std::abs(pose(i) - pose(j)));
  }
  const std::vector<Move> moves{{"ต้น", {}, {{0, 0, 60}}, true}, {"ปลาย", {}, {{0, 320, 380}}}, {"ไม่ได้ถ่าย", {}, {}}};
  MovePlanner planner(reels, clashes, moves);
  bool clean = true, whole = true, resting = true, kept = true, calm = true;
  double when = 0;
  MovePlanner::Place last{0, 0, 1};
  const auto play = [&](double until, const std::vector<Cue>& cues, auto&& each) {
    while (when < until) {
      const MovePlanner::Leg leg = planner.next(when, cues);
      whole = whole && leg.from.film == last.film && leg.from.frame == last.frame && leg.from.way == last.way;
      for (const MovePlanner::Place& at : {leg.from, leg.to}) clean = clean && !(at.film == 0 && at.frame >= flaw.first && at.frame <= flaw.last);
      if (!leg.join) whole = whole && leg.to.film == leg.from.film && leg.to.frame == leg.from.frame + leg.from.way * kGrid;
      last = leg.to;
      when += leg.beats() * kFilmBeat;
      calm = calm && (!cues.empty() || !leg.hurry);
      each(leg.to);
    }
  };
  play(60, {}, [&](const MovePlanner::Place& at) { resting = resting && shows(moves[0], at.film, at.frame); });
  const double away = planner.away(1);
  at_most("ทางเดินท่า: รู้ว่าไกลแค่ไหน (วินาที)", away, 25);
  const Cue cue{1, when + away + 5, when + away + 15};
  double reached = 0;
  play(cue.end, {cue}, [&](const MovePlanner::Place& at) {
    if (reached == 0 && shows(moves[1], at.film, at.frame)) reached = when;
    if (reached > 0) kept = kept && shows(moves[1], at.film, at.frame);
  });
  at_most("ทางเดินท่า: ถึงตรงเวลาที่วางไว้ (วินาที)", std::abs(reached - cue.start), 0.6);
  holds("ทางเดินท่า: อยู่ท่านั้นจนจบ", kept && reached > 0);
  play(when + 40, {{2, when, when + 40}}, [](const MovePlanner::Place&) {});
  holds("ทางเดินท่า: ท่าที่ไม่ได้ถ่ายไว้ให้กลับไปท่าพัก", shows(moves[0], last.film, last.frame));
  holds("ทางเดินท่า: พักแล้วอยู่ในท่าพัก", resting);
  holds("ทางเดินท่า: ไม่มีเรื่องรออยู่ก็ไม่รีบ", calm);
  holds("ทางเดินท่า: ไม่ผ่านภาพเพี้ยน", clean);
  holds("ทางเดินท่า: ต่อกันสนิททุกช่วง", whole);
}

// วิดีโอเล็กที่ภาพนิ่งเลื่อนไปแล้วกลับมาที่เดิม รู้แน่ว่าแต่ละภาพเลื่อนเท่าไร
constexpr int kFilmFrames = 60;
double slide(int frame) { return 8 * (1 - std::cos(2 * 3.14159265 * frame / (kFilmFrames - 1))); }

std::vector<Film> make_films(const fs::path& folder, const cv::Mat& picture) {
  cv::Mat still;
  cv::resize(picture, still, {512, 896}, 0, 0, cv::INTER_AREA);  // เท่าวิดีโอจริง
  fs::create_directories(folder);
  std::vector<Film> films;
  for (const cv::Point2d way : {cv::Point2d(1, 0), cv::Point2d(0, 1)}) {
    const std::string name = way.x > 0 ? "side" : "down";
    films.push_back({name, folder / (name + ".mp4"), {}});
    cv::VideoWriter video(films.back().file.string(), cv::CAP_MSMF, cv::VideoWriter::fourcc('H', '2', '6', '4'), 24, still.size());
    if (!video.isOpened()) throw std::runtime_error("เขียนวิดีโอทดสอบไม่ได้");
    for (int i = 0; i < kFilmFrames; ++i) {
      const cv::Matx23d move(1, 0, way.x * slide(i), 0, 1, way.y * slide(i));
      cv::Mat moved;
      cv::warpAffine(still, moved, move, still.size(), cv::INTER_LINEAR, cv::BORDER_REPLICATE);
      video.write(moved);
    }
  }
  return films;
}

// แกะวิดีโอครั้งเดียว ครั้งต่อไปอ่านจากไฟล์ที่เก็บไว้ เว้นแต่วิดีโอเปลี่ยนหรือไฟล์เสีย
void test_reel(const fs::path& film) {
  const fs::path kept = fs::path(film).replace_extension(".reel");
  const auto pictures = [&film] { return Reel(film, {}).pictures(); };
  const int count = pictures();
  const auto written = fs::last_write_time(kept);
  {
    Reel reel(film, {});
    holds("แกะวิดีโอ: ครั้งต่อไปใช้ไฟล์เดิม", fs::last_write_time(kept) == written && reel.pictures() == count);
    holds("แกะวิดีโอ: มีภาพย่อครบทุกจุด", static_cast<int>(reel.spots().size()) == (count + MovePlanner::kGrid - 1) / MovePlanner::kGrid);
    cv::VideoCapture video(film.string(), cv::CAP_MSMF);
    double wrong = 0;
    int read = 0;
    for (cv::Mat picture; video.read(picture) && !picture.empty(); ++read) {
      if (read < count) wrong = std::max(wrong, cv::norm(reel.picture(read), picture, cv::NORM_L1) / static_cast<double>(3 * picture.total()));
    }
    holds("แกะวิดีโอ: ได้ครบทุกภาพ", count > 0 && count == read);
    at_most("แกะวิดีโอ: ภาพเหมือนต้นฉบับ (ระดับสี)", wrong, 2);
  }
  const auto size = fs::file_size(kept);
  fs::resize_file(kept, size / 2);
  holds("แกะวิดีโอ: ไฟล์ขาดกลางทางก็แกะใหม่", pictures() == count && fs::file_size(kept) == size);
  const auto before = fs::last_write_time(kept);
  fs::last_write_time(film, fs::last_write_time(film) + std::chrono::seconds(2));
  holds("แกะวิดีโอ: วิดีโอเปลี่ยนก็แกะใหม่", pictures() == count && fs::last_write_time(kept) != before);
}

// ท่าที่ขอสลับกันไปมาระหว่างสองตอน ภาพต้องไปถึงและไม่กระโดดตอนข้าม
void test_footage(const fs::path& root, const std::vector<Film>& films) {
  const std::vector<Move> moves{{"ข้าง", {}, {{0, 24, 36}}}, {"ล่าง", {}, {{1, 24, 36}}}};
  CueSheet cues;
  Footage footage({films, moves, &cues}, root / "models/mediapipe/face_landmarker.task");
  constexpr double kEach = 5;
  constexpr int kTurns = 6;
  constexpr std::size_t kJoin = MovePlanner::kJoin;
  bool faces = true;
  int reached = 0, compared = 0;
  double jump = 0, wrong = 0, when = now_seconds();
  cv::Mat before;
  std::optional<MovePlanner::Place> last;
  std::vector<double> errors;  // ของช่วงที่เลขภาพขยับทีละหนึ่งไปทางเดียว
  for (int turn = 0; turn < kTurns; ++turn) {
    const std::size_t move = static_cast<std::size_t>(turn % 2);
    cues.plan({move, when, when + kEach});
    bool seen = false;
    for (const double end = when + kEach; when < end; when += kFilmBeat) {
      const Footage::Frame frame = footage.next(when);
      faces = faces && !frame.points.empty();
      seen = seen || shows(moves[move], frame.at.film, frame.at.frame);
      if (!before.empty()) jump = std::max(jump, cv::norm(frame.picture, before, cv::NORM_L1) / static_cast<double>(3 * before.total()));
      const bool plain = last && last->film == frame.at.film && last->way == frame.at.way && frame.at.frame == last->frame + last->way;
      if (!plain) errors.clear();
      if (plain) {
        const cv::Rect face(frame.flow.cols / 4, frame.flow.rows / 6, frame.flow.cols / 2, frame.flow.rows / 3);
        const cv::Scalar moved = cv::mean(frame.flow(face));
        const double slid = frame.at.film == 0 ? moved[0] * frame.picture.cols : moved[1] * frame.picture.rows;
        errors.push_back(std::abs(slid - (slide(frame.at.frame) - slide(last->frame))));
        // ต้นกับปลายช่วงอาจกำลังผสมสองทางอยู่ เลขภาพจึงไม่ได้บอกว่าภาพเลื่อนเท่าไร
        if (errors.size() > 2 * kJoin) wrong = std::max(wrong, errors[errors.size() - 1 - kJoin]), ++compared;
      }
      last = frame.at;
      before = frame.picture;
    }
    reached += seen;
  }
  at_least("วิดีโอ: ไปถึงท่าที่ขอ (ครั้ง)", reached, kTurns);
  holds("วิดีโอ: เห็นหน้าทุกภาพ", faces);
  at_most("วิดีโอ: รอยต่อไม่กระโดด (ระดับสีต่อภาพ)", jump, 8);
  at_most("วิดีโอ: รู้ว่าภาพเลื่อนเท่าไร (จุดภาพ)", wrong, 0.35);
  at_least("วิดีโอ: ได้เทียบการเลื่อน (ภาพ)", compared, 50);
}

// เสียงต้นแบบ WAV 16 บิตช่องเดียว แปลงเป็น 16 kHz
std::vector<float> read_ear(const fs::path& file) {
  std::ifstream stream(file, std::ios::binary);
  const std::vector<char> bytes{std::istreambuf_iterator<char>(stream), {}};
  const auto number = [&bytes](std::size_t at, int size) {
    unsigned value = 0;
    for (int i = 0; i < size; ++i) value |= static_cast<unsigned>(static_cast<unsigned char>(bytes.at(at + static_cast<std::size_t>(i)))) << (8 * i);
    return value;
  };
  std::size_t at = 12, rate = 0;
  while (std::string(&bytes.at(at), 4) != "data") {
    if (std::string(&bytes.at(at), 4) == "fmt ") rate = number(at + 12, 4);
    at += 8 + number(at + 4, 4);
  }
  const std::size_t count = std::min<std::size_t>(number(at + 4, 4), bytes.size() - at - 8) / 2;
  std::vector<float> ear;
  for (double t = 0; t + 1 < static_cast<double>(count); t += static_cast<double>(rate) / 16000) {
    const auto sample = [&](std::size_t i) { return static_cast<float>(static_cast<std::int16_t>(number(at + 8 + 2 * i, 2))) / 32768; };
    const std::size_t i = static_cast<std::size_t>(t);
    const float share = static_cast<float>(t - static_cast<double>(i));
    ear.push_back(sample(i) * (1 - share) + sample(i + 1) * share);
  }
  return ear;
}

// ระยะปากบนกับปากล่างที่เปลี่ยนไปจากหน้านิ่ง
double lips(const Motion& motion, const Motion& neutral) {
  const KeyPoints change = motion.expression - neutral.expression;
  return change(19, 1) - change(20, 1);
}

void test_speech(const fs::path& root) {
  SpeechMotion speech(root / "models/ditto");
  constexpr std::size_t kSecond = 16000;
  std::vector<float> ear = read_ear(root / "shop/voice.wav");
  ear.resize(std::min(ear.size(), 5 * kSecond));
  const std::size_t talking = ear.size() / 640;
  ear.insert(ear.end(), kSecond, 0.0f);
  const std::vector<Motion> acts = speech.act(ear);
  at_most("ท่าตามเสียง: ยาวเท่าเสียงบวกช่วงปิดปาก", std::abs(static_cast<double>(acts.size()) - (static_cast<double>(talking) + 25 + 10)), 1);
  std::vector<double> open;
  double turned = 0, nodded = 0, looked = 0, jump = 0, moved = 0, closer = 0;
  for (std::size_t i = 0; i < acts.size(); ++i) {
    open.push_back(lips(acts[i], speech.neutral()));
    turned = std::max(turned, static_cast<double>((acts[i].angles - speech.neutral().angles).cwiseAbs().maxCoeff()));
    nodded = std::max(nodded, std::abs(static_cast<double>(acts[i].angles[0] - speech.neutral().angles[0])));
    looked = std::max(looked, std::abs(static_cast<double>(acts[i].angles[1] - speech.neutral().angles[1])));
    moved = std::max(moved, static_cast<double>((acts[i].shift - speech.neutral().shift).cwiseAbs().maxCoeff()));
    // จุดที่ 5 เลื่อนทั้งหัวเทียบกับไหล่ จุดอื่นอยู่รอบหัวและแก้ม
    for (const int around : {0, 3, 4, 5, 7, 8, 9, 10}) moved = std::max(moved, static_cast<double>((acts[i].expression - speech.neutral().expression).row(around).cwiseAbs().maxCoeff()));
    closer = std::max(closer, std::abs(static_cast<double>(acts[i].scale / speech.neutral().scale) - 1));
    if (i > 0) jump = std::max(jump, static_cast<double>((acts[i].angles - acts[i - 1].angles).cwiseAbs().maxCoeff()));
  }
  const auto [low, high] = std::minmax_element(open.begin(), open.begin() + static_cast<std::ptrdiff_t>(talking));
  at_least("ท่าตามเสียง: ปากขยับตอนพูด", *high - *low, 0.01);
  double quiet = 0;
  for (std::size_t i = talking + 10; i < acts.size(); ++i) quiet = std::max(quiet, static_cast<double>((acts[i].expression - speech.neutral().expression).cwiseAbs().maxCoeff()));
  at_most("ท่าตามเสียง: ปากนิ่งเมื่อเงียบ", quiet, 1e-4);
  at_most("ท่าตามเสียง: หัวหันไม่เกิน (องศา)", turned, 9);
  at_most("ท่าตามเสียง: คอไม่ยืดหดเพราะก้มเงย (องศา)", nodded, 1.001);
  at_most("ท่าตามเสียง: หัวไม่ใหญ่ๆ เล็กๆ เพราะหันข้าง (องศา)", looked, 1.001);
  at_most("ท่าตามเสียง: รูปหัวและคอไม่ขยับตามเสียง", moved, 1e-4);
  at_most("ท่าตามเสียง: หัวไม่ใหญ่ขึ้นหรือเล็กลง", closer, 1e-4);
  at_most("ท่าตามเสียง: หัวไม่กระตุก (องศาต่อท่า)", jump, 4);
  const std::vector<Motion> next = speech.act(ear);
  at_most("ท่าตามเสียง: หัวต่อเนื่องจากประโยคก่อน (องศา)", (next.front().angles - acts.back().angles).cwiseAbs().maxCoeff(), 8);
}

void test_reading() {
  Comment comment{4, "ฟ้าใส", "ส่งกี่วันคะ", Comment::Kind::kQuestion, 0};
  std::vector<std::string> heard;
  for (; comment.id < 8; ++comment.id) {
    heard.push_back(reading_of(comment, true));
    holds("อ่านแชท: มีชื่อและคำถามครบ แบบที่ " + std::to_string(comment.id - 3), heard.back().find(comment.name) != std::string::npos && heard.back().find(comment.text) != std::string::npos);
  }
  std::sort(heard.begin(), heard.end());
  holds("อ่านแชท: ไม่พูดแบบเดิมทุกครั้ง", std::unique(heard.begin(), heard.end()) == heard.end());
  holds("อ่านแชท: ข้อความที่ไม่ควรอ่านออกเสียง บอกแค่ชื่อ", reading_of(comment, false).find(comment.text) == std::string::npos);
}

void test_viewers(const fs::path& root, const Shop& real) {
  Viewers viewers(root / "shop" / "viewers.json");
  std::vector<Comment> seen;
  std::set<std::string> asked;
  int fewest = 1000;
  for (double now = 1; now < 601; now += 0.1) {
    if (const auto comment = viewers.next(now)) seen.push_back(*comment);
    fewest = std::min(fewest, viewers.watching(now));
  }
  at_least("คนดูจำลอง: ข้อความใน 10 นาที", static_cast<double>(seen.size()), 30);
  at_most("คนดูจำลอง: ข้อความใน 10 นาที", static_cast<double>(seen.size()), 200);
  at_least("คนดูจำลอง: จำนวนคนดู", fewest, 1);
  bool counted = true;
  for (int i = 0; i < 50; ++i) counted = counted && choice_in(viewers.vote(700, 2).text, {"ก", "ข"});
  holds("คนดูจำลอง: ทายเกมเป็นเลขข้อ", counted);
  bool repeated = false;
  for (std::size_t i = 1; i < seen.size(); ++i) repeated |= seen[i].text == seen[i - 1].text || seen[i].name == seen[i - 1].name;
  holds("คนดูจำลอง: ไม่ถามซ้ำติดกัน", !repeated);
  const Censor censor(real);
  for (double now = 1000; now < 40000; now += 1) {  // นานพอให้ถามครบทุกข้อ
    if (const auto comment = viewers.next(now); comment && comment->kind == Comment::Kind::kQuestion && asked.insert(comment->text).second) {
      if (!censor.may_read(comment->text) || !is_readable(comment->text, real.spoken)) same("คนดูจำลอง: คำถามที่อ่านออกเสียงไม่ได้", comment->text, "");
    }
  }
  at_least("คนดูจำลอง: คำถามที่ไม่ซ้ำกัน", static_cast<double>(asked.size()), 80);
}

// ที่ส่งไปหน้าเว็บต้องครบทุกตัวอย่างเสียง ไม่ซ้ำ และเริ่มตรงเวลาที่บอกไว้
void test_outlet() {
  std::mutex mutex;
  std::vector<std::int16_t> heard, wanted(kSpeakerRate / 2);
  double first = 0;
  Speaker speaker([&](double when, std::span<const std::int16_t> samples) {
    const std::scoped_lock lock(mutex);
    for (std::size_t i = 0; i < samples.size(); ++i) {
      if (samples[i] == 0) continue;
      if (heard.empty()) first = when + static_cast<double>(i) / kSpeakerRate;
      heard.push_back(samples[i]);
    }
  });
  std::iota(wanted.begin(), wanted.end(), std::int16_t{1});
  const Speaker::Turn turn = speaker.play(wanted);
  while (speaker.remaining() > 0) std::this_thread::sleep_for(std::chrono::milliseconds(20));
  const std::scoped_lock lock(mutex);
  holds("เสียงไปหน้าเว็บ: ครบและไม่ซ้ำ", heard == wanted);
  at_most("เสียงไปหน้าเว็บ: ตรงเวลา (วินาที)", std::abs(first - turn.start), 1e-6);
}

// ---------- เว็บของไลฟ์ ----------

using Handle = std::unique_ptr<void, decltype(&WinHttpCloseHandle)>;

// ขอหน้าเว็บเหมือนเบราว์เซอร์ origin ว่างคือไม่ได้มาจากหน้าเว็บไหน
class Visit {
 public:
  Visit(int port, const wchar_t* verb, const wchar_t* path, const std::wstring& origin = L"", std::string body = "", const std::wstring& through = L"")
      : session_(WinHttpOpen(L"test", WINHTTP_ACCESS_TYPE_NO_PROXY, nullptr, nullptr, 0), &WinHttpCloseHandle),
        host_(WinHttpConnect(session_.get(), L"localhost", static_cast<INTERNET_PORT>(port), 0), &WinHttpCloseHandle),
        request_(WinHttpOpenRequest(host_.get(), verb, path, nullptr, nullptr, nullptr, 0), &WinHttpCloseHandle) {
    for (const auto& [name, value] : {std::pair(L"Origin: ", origin), std::pair(L"X-Forwarded-For: ", through)}) {
      const std::wstring header = name + value;
      if (!value.empty()) WinHttpAddRequestHeaders(request_.get(), header.c_str(), static_cast<DWORD>(header.size()), WINHTTP_ADDREQ_FLAG_ADD);
    }
    const DWORD size = static_cast<DWORD>(body.size());
    if (!WinHttpSendRequest(request_.get(), nullptr, 0, body.data(), size, size, 0) || !WinHttpReceiveResponse(request_.get(), nullptr)) throw std::runtime_error("ต่อเว็บของไลฟ์ไม่ได้");
  }

  int status() const {
    DWORD value = 0, size = sizeof(value);
    WinHttpQueryHeaders(request_.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &value, &size, nullptr);
    return static_cast<int>(value);
  }
  // อ่านไม่เกิน bytes สั้นกว่านั้นเมื่อหมดแล้ว
  std::string read(std::size_t bytes) const {
    std::string result(bytes, '\0');
    std::size_t have = 0;
    for (DWORD got = 1; have < bytes && got > 0; have += got) {
      if (!WinHttpReadData(request_.get(), result.data() + have, static_cast<DWORD>(bytes - have), &got)) break;
    }
    result.resize(have);
    return result;
  }

 private:
  Handle session_, host_, request_;
};

void test_live_feed() {
  constexpr int kPort = 8119;
  const std::wstring home = L"http://localhost:8119", other = L"https://example.com";
  LiveFeed feed(kPort, {{"/", {"text/html; charset=utf-8", "หน้าไลฟ์"}}});
  same("เว็บไลฟ์: หน้าแรก", Visit(kPort, L"GET", L"/").read(100), "หน้าไลฟ์");
  holds("เว็บไลฟ์: ไม่มีหน้านี้", Visit(kPort, L"GET", L"/.env").status() == 404);
  holds("เว็บไลฟ์: เว็บอื่นดูไม่ได้", Visit(kPort, L"GET", L"/live/stream", other).status() == 403);
  holds("เว็บไลฟ์: เว็บอื่นสั่งไม่ได้", Visit(kPort, L"POST", L"/live/say", other, "x").status() == 403);
  holds("เว็บไลฟ์: คำสั่งที่ไม่บอกที่มาไม่รับ", Visit(kPort, L"POST", L"/live/say", L"", "x").status() == 405);
  holds("เว็บไลฟ์: ข้อความยาวเกินไม่รับ", Visit(kPort, L"POST", L"/live/say", home, std::string(5000, 'x')).status() == 413);
  holds("เว็บไลฟ์: รับข้อความ", Visit(kPort, L"POST", L"/live/say", home, "ส่งกี่วัน").status() == 204);
  const std::vector<LiveFeed::Order> orders = feed.take_orders();
  holds("เว็บไลฟ์: ได้ข้อความที่ส่งเท่านั้น", orders.size() == 1 && orders[0].name == "say" && orders[0].text == "ส่งกี่วัน");

  const auto send_later = std::async(std::launch::async, [&feed] {
    while (feed.viewers() == 0) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    feed.send(LiveFeed::Kind::kNews, 12.5, {'a', 'b', 'c'});
    feed.send(LiveFeed::Kind::kSound, 13, {1, 2});
  });
  {
    const Visit viewer(kPort, L"GET", L"/live/stream", home);
    const std::string first = viewer.read(24 + 3), second = viewer.read(24 + 2);
    std::uint32_t kind = 0, size = 0;
    double when = 0;
    std::memcpy(&kind, first.data(), 4);
    std::memcpy(&size, first.data() + 4, 4);
    std::memcpy(&when, first.data() + 8, 8);
    holds("เว็บไลฟ์: หัวของชิ้นในสตรีม", kind == 3 && size == 3 && when == 12.5);
    holds("เว็บไลฟ์: เนื้อของชิ้นในสตรีม", first.substr(24) == "abc" && second.substr(24) == "\1\2");
  }
  const double left = now_seconds();
  while (feed.viewers() > 0 && now_seconds() < left + 5) {  // รู้ว่าหน้าปิดไปแล้วตอนส่งไม่ออก
    feed.send(LiveFeed::Kind::kSound, 14, {1, 2});
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  holds("เว็บไลฟ์: รู้ว่าหน้าปิดไปแล้ว", feed.viewers() == 0);
}

// หน้าที่เพิ่งเปิดต้องได้ภาพที่เริ่มถอดรหัสได้ก่อนภาพอื่น
void test_first_picture() {
  LiveFeed feed(8119, {});
  const auto send_later = std::async(std::launch::async, [&feed] {
    while (feed.viewers() == 0) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    holds("เว็บไลฟ์: หน้าใหม่รอภาพเต็ม", feed.needs_key());
    feed.send(LiveFeed::Kind::kPicture, 1, {1});
    feed.send(LiveFeed::Kind::kKeyPicture, 2, {2});
    feed.send(LiveFeed::Kind::kPicture, 3, {3});
    holds("เว็บไลฟ์: ได้ภาพเต็มแล้วไม่ขอซ้ำ", !feed.needs_key());
  });
  const Visit viewer(8119, L"GET", L"/live/stream");
  const std::string first = viewer.read(25), second = viewer.read(25);
  holds("เว็บไลฟ์: ภาพแรกถอดรหัสได้เสมอ", first[0] == 4 && first[24] == 2 && second[0] == 1 && second[24] == 3);
}

// คนดูทั่วไปดูและพิมพ์ได้ แต่ปิดไลฟ์หรือเปลี่ยนอะไรไม่ได้ ต่อให้คำขอแอบอ้างว่าเป็นเจ้าของ
void test_public_door() {
  constexpr int kPort = 8119, kDoor = 8120;
  const std::wstring home = L"http://localhost:8119", site = L"https://live.example.com", ann = L"203.0.113.5", ben = L"203.0.113.6";
  LiveFeed feed(kPort, {{"/", {"text/html; charset=utf-8", "หน้าไลฟ์"}}}, LiveFeed::Public{kDoor, "https://live.example.com"});
  const auto post = [&](int port, const wchar_t* path, const std::wstring& origin, const std::wstring& through) { return Visit(port, L"POST", path, origin, "ก", through).status(); };
  same("คนดูทั่วไป: เห็นหน้าเว็บ", Visit(kDoor, L"GET", L"/", L"", "", ann).read(100), "หน้าไลฟ์");
  holds("คนดูทั่วไป: ปิดไลฟ์ไม่ได้", post(kDoor, L"/live/close", site, ann) == 403);
  holds("คนดูทั่วไป: กดหัวใจได้", post(kDoor, L"/live/heart", site, L"198.51.100.99") == 204 && feed.take_orders().size() == 1);
  holds("คนดูทั่วไป: ปิดคนดูจำลองไม่ได้", post(kDoor, L"/live/crowd", site, ann) == 403);
  holds("คนดูทั่วไป: อ้างว่ามาจากเครื่องนี้ไม่ได้", post(kDoor, L"/live/close", home, L"") == 403);
  holds("คนดูทั่วไป: เข้าทางเจ้าของไม่ได้", post(kPort, L"/live/say", site, ann) == 403);
  holds("คนดูทั่วไป: พิมพ์ได้", post(kDoor, L"/live/say", site, ann) == 204);
  holds("คนดูทั่วไป: พิมพ์ถี่เกินไม่รับ", post(kDoor, L"/live/say", site, L"10.0.0.1, " + ann) == 429);
  holds("คนดูทั่วไป: ที่มาที่เขียนไม่ครบไม่ทำให้ล้ม", post(kDoor, L"/live/say", site, ann + L", ") == 429 && post(kDoor, L"/live/close", site, L",") == 403);
  holds("คนดูทั่วไป: คนอื่นยังพิมพ์ได้", post(kDoor, L"/live/say", site, ben) == 204);
  holds("คนดูทั่วไป: เจ้าของพิมพ์ถี่ได้", post(kPort, L"/live/say", home, L"") == 204 && post(kPort, L"/live/say", home, L"") == 204);
  const std::vector<LiveFeed::Order> orders = feed.take_orders();
  holds("คนดูทั่วไป: รู้ว่าข้อความไหนของเจ้าของ", orders.size() == 4 && !orders[0].owner && !orders[1].owner && orders[2].owner && orders[3].owner);
  int most = 0;
  for (int i = 0; i < 40; ++i) most += post(kDoor, L"/live/say", site, L"198.51.100." + std::to_wstring(i)) == 204;
  at_most("คนดูทั่วไป: รวมทุกคนใน 1 นาที (ข้อความ)", most, 18);
  std::vector<std::unique_ptr<Visit>> open;
  for (int i = 0; i < 4; ++i) open.push_back(std::make_unique<Visit>(kDoor, L"GET", L"/live/stream", L"", "", ann));
  holds("คนดูทั่วไป: ที่เดียวเปิดได้ 3 หน้า", open[2]->status() == 200 && open[3]->status() == 503);
  for (int i = 0; i < 6; ++i) open.push_back(std::make_unique<Visit>(kDoor, L"GET", L"/live/stream", L"", "", L"198.51.100." + std::to_wstring(i)));
  holds("คนดูทั่วไป: เต็มที่ 8 หน้า", open[8]->status() == 200 && open[9]->status() == 503);
  holds("คนดูทั่วไป: เต็มแล้วเจ้าของยังเข้าได้", Visit(kPort, L"GET", L"/live/stream").status() == 200);
}

// วิดีโอที่ส่งไปหน้าเว็บต้องครบทุกภาพ ตรงเวลา และเริ่มถอดรหัสได้เมื่อขอ
void test_video_encoder() {
  constexpr int kPictures = 90, kAsked = 50;
  std::mutex mutex;
  std::vector<VideoEncoder::Picture> made;
  std::vector<double> late;
  const double start = now_seconds() + 0.5;
  {
    VideoEncoder encoder({{1080, 1920}, 60}, [&](VideoEncoder::Picture picture) {
      const std::scoped_lock lock(mutex);
      late.push_back(now_seconds() - picture.when);
      made.push_back(std::move(picture));
    });
    for (int i = 0; i < kPictures; ++i) {
      cv::Mat picture(1920, 1080, CV_8UC3, cv::Scalar(90, 120, 200));
      cv::circle(picture, {540, 300 + 12 * i}, 160, {40, 60, 230}, cv::FILLED);
      const double when = start + i / 60.0;
      std::this_thread::sleep_for(std::chrono::duration<double>(when - now_seconds()));
      encoder.encode(picture, when, i == kAsked);
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    encoder.check();
  }
  at_least("วิดีโอ: ได้ครบ (ภาพ)", static_cast<double>(made.size()), kPictures);
  if (made.size() != kPictures) return;
  bool ordered = true, keyed = true, settings = true;
  std::size_t bytes = 0;
  for (int i = 0; i < kPictures; ++i) {
    const VideoEncoder::Picture& picture = made[static_cast<std::size_t>(i)];
    ordered &= std::abs(picture.when - (start + i / 60.0)) < 1e-6;
    keyed &= picture.key == (i == 0 || i == kAsked);
    const std::string head(picture.bytes.begin(), picture.bytes.begin() + std::min<std::ptrdiff_t>(64, std::ssize(picture.bytes)));
    if (picture.key) settings &= head.find(std::string("\0\0\1\x67", 4)) != std::string::npos;
    bytes += picture.bytes.size();
  }
  holds("วิดีโอ: เรียงตามเวลา", ordered);
  holds("วิดีโอ: ภาพเต็มมาเมื่อขอเท่านั้น", keyed);
  holds("วิดีโอ: ภาพเต็มมีค่าตั้งต้นนำหน้า", settings);
  at_most("วิดีโอ: ขนาด (เมกะบิต/วินาที)", static_cast<double>(bytes) * 8 / 1e6 / (kPictures / 60.0), 8);
  std::sort(late.begin(), late.end());
  at_most("วิดีโอ: ใช้เวลาบีบ 19 ใน 20 ภาพ (วินาที)", late[late.size() * 19 / 20], 0.05);
}

// รู้ล่วงหน้าว่าจะได้ยินอะไรเมื่อไร และที่วาดปากไปแล้วต้องไม่เปลี่ยน
void test_speaker() {
  Speaker speaker;
  Talker talker(speaker);
  talker.set_neutral({});
  std::this_thread::sleep_for(std::chrono::milliseconds(200));
  const auto say = [&](double seconds, const std::string& caption) {
    Sound sound;
    sound.speaker.assign(static_cast<std::size_t>(seconds * kSpeakerRate), 100);
    return talker.say(std::move(sound), std::vector<Motion>(static_cast<std::size_t>(seconds * kSpeechRate)), {caption});
  };
  const double asked = now_seconds(), first = say(1, "ก่อน"), second = say(1, "หลัง");
  at_least("เส้นเวลาเสียง: ไม่แทรกในช่วงที่วาดไปแล้ว (วิ)", first - asked, Speaker::kSettled - 0.001);
  at_most("เส้นเวลาเสียง: ไม่ให้รอนาน (วิ)", first - asked, Speaker::kSettled + 0.1);
  at_most("เส้นเวลาเสียง: ประโยคต่อกันสนิท (วิ)", std::abs(second - first - 1), 0.001);
  const auto id_at = [&](double when) {
    const std::optional<Speaker::Playing> playing = speaker.playing(when);
    return playing ? playing->id : 0;
  };
  holds("เส้นเวลาเสียง: รู้ล่วงหน้า", id_at(first - 0.05) == 0 && id_at(first + 0.05) == 1 && id_at(second + 0.05) == 2 && id_at(second + 1.05) == 0);
  std::this_thread::sleep_for(std::chrono::duration<double>(first + 0.7 - now_seconds()));
  for (double when = first; when < second + 0.2; when += Painter::kBeat) talker.pose(when);
  const std::optional<Line> line = talker.line(now_seconds());
  holds("เส้นเวลาเสียง: คำบรรยายตรงกับที่ได้ยิน แม้วาดไปถึงประโยคถัดไปแล้ว", line && line->caption == "ก่อน");
  at_most("เส้นเวลาเสียง: นาฬิกาไม่เพี้ยน (วิ)", std::abs(speaker.playing(first + 0.7)->seconds - 0.7), 0.02);
  say(1, "ทิ้ง");
  speaker.drop_waiting();
  holds("เส้นเวลาเสียง: ทิ้งเฉพาะที่ยังไม่ได้วาด", id_at(second + 0.05) == 2 && id_at(second + 1.05) == 0);
}

// ภาพที่วาดล่วงหน้าต้องห่างเท่ากันและพร้อมก่อนถูกหยิบ
void test_painter(const std::string& name, const fs::path& root, const Shop& shop, const std::vector<Film>& films) {
  Painter painter(root / "models", {shop.host_picture}, [](double) { return Acting::Pose{{}, {}, false}; }, {films, {}, nullptr});
  painter.rest(true);  // ยังไม่มีใครดู
  painter.choose(0);
  const double limit = now_seconds() + 60;
  while (painter.state() != Painter::State::kActing && now_seconds() < limit) {
    painter.check();
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  holds(name + ": เตรียมพร้อมแม้ยังไม่มีใครดู", painter.state() == Painter::State::kActing);
  std::this_thread::sleep_for(std::chrono::seconds(1));
  while (painter.take(now_seconds() + 10)) std::this_thread::sleep_for(std::chrono::milliseconds(200));  // ภาพที่วาดค้างอยู่ตอนพัก
  std::this_thread::sleep_for(std::chrono::seconds(1));
  holds(name + ": ไม่มีใครดูก็ไม่วาด", !painter.take(now_seconds() + 10));
  painter.rest(false);
  constexpr double kSeconds = 4;
  const double start = now_seconds() + 1;
  double last = 0, uneven = 0, late = 0;
  int count = 0, filmed = 0;
  while (now_seconds() < start + kSeconds) {
    painter.check();
    const double now = now_seconds(), when = now + Painter::kReady;
    if (const std::optional<Painter::Frame> frame = painter.take(when); frame && now > start) {
      if (count++ > 0) uneven = std::max(uneven, std::abs(frame->seconds - last - Painter::kBeat));
      filmed += frame->filmed.has_value();
      late = std::max(late, when - frame->seconds);
      last = frame->seconds;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  at_least(name + ": จำนวนภาพ", count, kSeconds / Painter::kBeat - 2);
  at_most(name + ": ภาพห่างเท่ากัน (วิ)", uneven, 1e-6);
  at_most(name + ": ภาพมาทันเวลา (วิ)", late, 0.03);
  holds(name + ": บอกภาพของวิดีโอที่ใช้", filmed == (films.empty() ? 0 : count));
}

// ไม่ได้พูดอยู่ก็ต้องกะพริบตาและขยับ แต่ไม่กระตุก
// สายตาใน 2 นาทีของสิ่งที่ทำอยู่
struct Watched {
  double camera = 0;  // ส่วนของเวลาที่มองกล้อง
  double stare = 0;   // จ้องจุดเดียวนานสุด (วินาที)
  double pleading = 0, turned = 0;
};

Watched watch(Doing doing) {
  Gaze gaze;
  Watched result;
  Eigen::Vector2f last = Eigen::Vector2f::Zero();
  double since = 1000;
  constexpr int kFrames = 20 * 120;
  for (int i = 0; i < kFrames; ++i) {
    const double when = 1000 + i / 20.0;
    Motion motion;
    gaze.move(motion, when, 0.05f, doing);
    const Eigen::Vector2f eye = motion.expression.row(11).head<2>();
    result.camera += eye.y() < 0 ? 1.0 / kFrames : 0;  // มองจอคือหลุบตาลง
    if ((eye - last).norm() > 1e-4f) since = when;
    last = eye;
    result.stare = std::max(result.stare, when - since);
    result.pleading += motion.expression(1, 0) / kFrames;
    result.turned = std::max(result.turned, static_cast<double>(motion.angles.head<2>().cwiseAbs().maxCoeff()));
  }
  return result;
}

void test_gaze() {
  const Watched talking = watch(Doing::kTalking), reading = watch(Doing::kReading), thinking = watch(Doing::kThinking), coaxing = watch(Doing::kCoaxing);
  at_least("สายตา: ตอนพูดมองกล้องเป็นหลัก", talking.camera, 0.6);
  at_most("สายตา: ตอนพูดเหลือบมองจอด้วย", talking.camera, 0.93);
  at_most("สายตา: ตอนอ่านแชทมองจอเป็นหลัก", reading.camera, 0.45);
  at_least("สายตา: ตอนคิดเงยมามองกล้องด้วย", thinking.camera, 0.2);
  at_least("สายตา: ตอนอ้อนสบตาตลอด", coaxing.camera, 0.98);
  at_least("สายตา: ตอนอ้อนคิ้วด้านในยก", coaxing.pleading / talking.pleading, 2.5);
  for (const Watched& each : {talking, reading, thinking, coaxing}) {
    at_most("สายตา: ไม่จ้องค้าง (วินาที)", each.stare, 1.8);
    at_most("สายตา: หัวไม่ใหญ่ๆ เล็กๆ เพราะหันตามตา (องศา)", each.turned, 1);
  }
  for (const char* text : {"กดตะกร้าให้หนูหน่อยน้า", "รับไปลองสักใบน้า ถือสบายมาก"}) holds(std::string("คำอ้อน: ") + text, is_coaxing(text));
  for (const char* text : {"มีช่องด้านหน้า 1 ช่องค่ะ", "ใส่ของด้านหน้า", "ซักเครื่องได้เลยค่ะ"}) holds(std::string("ไม่ใช่คำอ้อน: ") + text, !is_coaxing(text));
}

void test_idle() {
  Speaker speaker;
  Talker talker(speaker);
  Motion neutral;
  neutral.scale = 1.5f;
  talker.set_neutral(neutral);
  const double start = 1000;
  std::vector<Motion> shown;
  for (int i = 0; i < 25 * 60; ++i) shown.push_back(talker.pose(start + i / 25.0).now);
  double turned = 0, jump = 0;
  int blinks = 0;
  bool closed = false;
  for (std::size_t i = 1; i < shown.size(); ++i) {
    turned = std::max(turned, static_cast<double>((shown[i].angles - neutral.angles).cwiseAbs().maxCoeff()));
    jump = std::max(jump, static_cast<double>((shown[i].angles - shown[i - 1].angles).cwiseAbs().maxCoeff()));
    const bool now = shown[i].eyes.minCoeff() < 0.5f;
    blinks += now && !closed;
    closed = now;
  }
  at_least("ตอนเงียบ: หัวขยับ (องศา)", turned, 0.3);
  at_most("ตอนเงียบ: หัวไม่กระตุก (องศาต่อภาพ)", jump, 2);
  at_least("ตอนเงียบ: กะพริบตาใน 1 นาที", blinks, 8);
  at_most("ตอนเงียบ: กะพริบตาใน 1 นาที", blinks, 40);
}

}  // namespace

int main(int argc, char** argv) try {
  std::setvbuf(stdout, nullptr, _IONBF, 0);
  if (argc < 2) throw std::invalid_argument("ใช้: test_phase9 <โฟลเดอร์โปรเจกต์>");
  const fs::path root = argv[1];
  const Shop shop = load_shop(root / "tests/shop"), real = load_shop(root / "shop");
  test_numbers();
  test_speakable(shop);
  test_sentences();
  test_stream();
  test_shop(shop);
  test_real_shop(real);
  test_moves(real);
  test_cue_sheet();
  test_planner();
  test_game();
  test_real_games(real);
  test_audience();
  test_framing();
  test_reading();
  test_viewers(root, real);
  test_live_feed();
  test_first_picture();
  test_public_door();
  test_video_encoder();
  test_gaze();
  test_idle();
  test_speaker();
  test_outlet();
  test_speech(root);
  test_painter("วาดล่วงหน้า", root, shop, {});
  const std::vector<Film> films = make_films(root / "build/films", cv::imread(shop.host_picture.string()));
  test_reel(films.front().file);
  test_footage(root, films);
  test_painter("วาดทับวิดีโอ", root, shop, films);
  std::printf("ไม่ผ่านรวม %d ข้อ\n", failures);
  return failures == 0 ? 0 : 1;
} catch (const std::exception& error) {
  std::fprintf(stderr, "ผิดพลาด: %s\n", error.what());
  return 2;
}
