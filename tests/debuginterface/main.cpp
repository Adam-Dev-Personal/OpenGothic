// Unit tests for the debug-interface building blocks (no game code). Build with
// -DOPENGOTHIC_DEBUG_INTERFACE_TESTS=ON and run with ctest.

#include "debuginterface/jsondom.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "debuginterface/debugmanifest.h"
#include "debuginterface/debugprotocol.h"
#include "debuginterface/wscodec.h"
#include "mapstoragetests.h"
#include "hinttests.h"
#include "game/mapnpcs.h"
#include "game/mapquestnpcs.h"
#include "game/mappins.h"
#include "game/mapchests.h"
#include "game/mapitemrects.h"
#include "game/mapunveil.h"
#include "game/mapopeneditems.h"
#include "game/mapzones.h"
#include "ui/mapprojection.h"
#include "ui/mapview.h"

static int failures = 0;

#define CHECK(cond)                                                                                                    \
  do {                                                                                                                 \
    if(!(cond)) {                                                                                                      \
      std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond);                                   \
      ++failures;                                                                                                      \
      }                                                                                                                \
    } while(false)

static std::string hex(const uint8_t* data, size_t size) {
  static const char digits[] = "0123456789abcdef";
  std::string       ret;
  for(size_t i = 0; i < size; ++i) {
    ret.push_back(digits[data[i] >> 4]);
    ret.push_back(digits[data[i] & 0xF]);
    }
  return ret;
  }

static std::string sha1Hex(std::string_view s) {
  const auto h = WsCodec::sha1(s);
  return hex(h.data(), h.size());
  }

static std::string b64(std::string_view s) {
  return WsCodec::base64(reinterpret_cast<const uint8_t*>(s.data()), s.size());
  }

static std::string bytes(std::initializer_list<int> b) {
  std::string ret;
  for(int i : b)
    ret.push_back(char(i));
  return ret;
  }

static void testSha1Base64() {
  CHECK(sha1Hex("") == "da39a3ee5e6b4b0d3255bfef95601890afd80709");
  CHECK(sha1Hex("abc") == "a9993e364706816aba3e25717850c26c9cd0d89d");
  CHECK(sha1Hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") ==
        "84983e441c3bd26ebaae4aa1f95129e5e54670f1");
  CHECK(sha1Hex(std::string(1000000, 'a')) == "34aa973cd4c4daa4f61eeb2bdbad27316534016f");

  CHECK(b64("") == "");
  CHECK(b64("f") == "Zg==");
  CHECK(b64("fo") == "Zm8=");
  CHECK(b64("foo") == "Zm9v");
  CHECK(b64("foobar") == "Zm9vYmFy");

  // RFC 6455, section 1.3
  CHECK(WsCodec::acceptKey("dGhlIHNhbXBsZSBub25jZQ==") == "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=");
  }

static void testEncode() {
  // RFC 6455, section 5.7
  CHECK(WsCodec::encode(WsCodec::Text, "Hello", nullptr) == bytes({0x81, 0x05, 'H', 'e', 'l', 'l', 'o'}));
  const uint8_t mask[4] = {0x37, 0xfa, 0x21, 0x3d};
  CHECK(WsCodec::encode(WsCodec::Text, "Hello", mask) ==
        bytes({0x81, 0x85, 0x37, 0xfa, 0x21, 0x3d, 0x7f, 0x9f, 0x4d, 0x51, 0x58}));
  CHECK(WsCodec::encode(WsCodec::Ping, "Hello", nullptr) == bytes({0x89, 0x05, 'H', 'e', 'l', 'l', 'o'}));
  CHECK(WsCodec::encode(WsCodec::Text, "Hel", nullptr, false) == bytes({0x01, 0x03, 'H', 'e', 'l'}));

  const std::string s256 = WsCodec::encode(WsCodec::Binary, std::string(256, 'x'), nullptr);
  CHECK(s256.size() == 4 + 256);
  CHECK(s256.substr(0, 4) == bytes({0x82, 0x7E, 0x01, 0x00}));

  const std::string s64k = WsCodec::encode(WsCodec::Binary, std::string(65536, 'x'), nullptr);
  CHECK(s64k.size() == 10 + 65536);
  CHECK(s64k.substr(0, 10) == bytes({0x82, 0x7F, 0, 0, 0, 0, 0, 1, 0, 0}));

  const std::string m125 = WsCodec::encode(WsCodec::Text, std::string(125, 'x'), mask);
  CHECK(m125.substr(0, 2) == bytes({0x81, 0x80 | 125}));
  CHECK(m125.size() == 2 + 4 + 125);
  }

static void testRoundTrip() {
  const uint8_t mask[4] = {0x12, 0x34, 0x56, 0x78};
  for(size_t len : {size_t(0), size_t(1), size_t(125), size_t(126), size_t(65535), size_t(65536), size_t(70000)}) {
    std::string payload(len, '\0');
    for(size_t i = 0; i < len; ++i)
      payload[i] = char('a' + i % 26);
    for(const uint8_t* m : {static_cast<const uint8_t*>(nullptr), mask}) {
      WsCodec           codec;
      WsCodec::Message  msg;
      const std::string frame = WsCodec::encode(WsCodec::Text, payload, m);
      codec.push(frame.data(), frame.size());
      CHECK(codec.next(msg) == WsCodec::Result::Message);
      CHECK(msg.op == WsCodec::Text);
      CHECK(msg.payload == payload);
      CHECK(codec.next(msg) == WsCodec::Result::NeedMore);
      }
    }

  // arrives byte by byte
  WsCodec           codec;
  WsCodec::Message  msg;
  const std::string frame = WsCodec::encode(WsCodec::Text, std::string(300, 'q'), mask);
  for(size_t i = 0; i + 1 < frame.size(); ++i) {
    codec.push(frame.data() + i, 1);
    CHECK(codec.next(msg) == WsCodec::Result::NeedMore);
    }
  codec.push(frame.data() + frame.size() - 1, 1);
  CHECK(codec.next(msg) == WsCodec::Result::Message);
  CHECK(msg.payload == std::string(300, 'q'));
  }

static void testFragmentsAndControl() {
  WsCodec          codec;
  WsCodec::Message msg;

  // RFC 6455 fragmented "Hello" with a ping in between
  std::string stream = bytes({0x01, 0x03, 'H', 'e', 'l'});
  stream += WsCodec::encode(WsCodec::Ping, "p", nullptr);
  stream += bytes({0x80, 0x02, 'l', 'o'});
  stream += WsCodec::encode(WsCodec::Pong, "q", nullptr);
  stream += WsCodec::encode(WsCodec::Close, bytes({0x03, 0xE8}), nullptr);
  codec.push(stream.data(), stream.size());

  CHECK(codec.next(msg) == WsCodec::Result::Message);
  CHECK(msg.op == WsCodec::Ping && msg.payload == "p");
  CHECK(codec.next(msg) == WsCodec::Result::Message);
  CHECK(msg.op == WsCodec::Text && msg.payload == "Hello");
  CHECK(codec.next(msg) == WsCodec::Result::Message);
  CHECK(msg.op == WsCodec::Pong && msg.payload == "q");
  CHECK(codec.next(msg) == WsCodec::Result::Message);
  CHECK(msg.op == WsCodec::Close && msg.payload == bytes({0x03, 0xE8}));
  CHECK(codec.next(msg) == WsCodec::Result::NeedMore);

  // three fragments
  stream = WsCodec::encode(WsCodec::Text, "ab", nullptr, false);
  stream += WsCodec::encode(WsCodec::Continuation, "cd", nullptr, false);
  stream += WsCodec::encode(WsCodec::Continuation, "ef", nullptr, true);
  codec.push(stream.data(), stream.size());
  CHECK(codec.next(msg) == WsCodec::Result::Message);
  CHECK(msg.op == WsCodec::Text && msg.payload == "abcdef");
  }

static void testErrors() {
  WsCodec::Message msg;
  {
  WsCodec codec;
  auto    s = WsCodec::encode(WsCodec::Continuation, "x", nullptr);
  codec.push(s.data(), s.size());
  CHECK(codec.next(msg) == WsCodec::Result::Error);
  }
  {
  WsCodec codec;
  auto    s = WsCodec::encode(WsCodec::Ping, "x", nullptr, false);
  codec.push(s.data(), s.size());
  CHECK(codec.next(msg) == WsCodec::Result::Error);
  }
  {
  WsCodec codec;
  auto    s = bytes({0xC1, 0x00}); // RSV1 without negotiated extension
  codec.push(s.data(), s.size());
  CHECK(codec.next(msg) == WsCodec::Result::Error);
  }
  {
  WsCodec codec;
  auto    s = bytes({0x82, 0x7F, 0x7F, 0, 0, 0, 0, 0, 0, 0});
  codec.push(s.data(), s.size());
  CHECK(codec.next(msg) == WsCodec::Result::Error);
  }
  {
  WsCodec codec;
  auto    s = WsCodec::encode(WsCodec::Text, "a", nullptr, false);
  s += WsCodec::encode(WsCodec::Text, "b", nullptr);
  codec.push(s.data(), s.size());
  CHECK(codec.next(msg) == WsCodec::Result::Error);
  }
  }

static rapidjson::Document parse(const std::string& s) {
  rapidjson::Document doc;
  doc.Parse(s.c_str());
  CHECK(!doc.HasParseError());
  CHECK(doc.IsObject());
  return doc;
  }

static bool isStr(const rapidjson::Value& v, std::string_view s) {
  return v.IsString() && std::string_view(v.GetString(), v.GetStringLength()) == s;
  }

static void testMessages() {
  DebugProtocol::Product p;
  p.id       = "opengothic";
  p.name     = "OpenGothic (fork)";
  p.version  = "OpenGothic v1.0 dev";
  p.build    = "abc123";
  p.platform = "macos";
  p.engine   = "opengothic";

  DebugProtocol::Snapshot s;
  s.state  = "main_menu";
  s.params = R"({"menu":"main","inGame":false})";
  s.data   = R"({"paused":false,"name":"ä"})";
  const std::vector<std::string> disabled = {"heal", "marvin"};

  auto hello = parse(DebugProtocol::hello(p, {}, DebugManifest::json(), s, disabled));
  CHECK(isStr(hello["t"], "hello"));
  CHECK(isStr(hello["role"], "product"));
  CHECK(isStr(hello["product"]["id"], "opengothic"));
  CHECK(isStr(hello["product"]["build"], "abc123"));
  CHECK(isStr(hello["interface"], "2"));
  CHECK(hello["capabilities"].IsArray() && hello["capabilities"].Size() == 0);
  CHECK(hello["manifest"].IsObject() && isStr(hello["manifest"]["initialState"], "boot"));
  CHECK(isStr(hello["state"], "main_menu"));
  CHECK(isStr(hello["params"]["menu"], "main"));
  CHECK(hello["data"]["paused"].IsFalse());
  CHECK(hello["disabledActions"].Size() == 2 && isStr(hello["disabledActions"][1], "marvin"));

  auto state = parse(DebugProtocol::state(s, disabled));
  CHECK(isStr(state["t"], "state"));
  CHECK(isStr(state["state"], "main_menu"));
  CHECK(state["data"].IsObject());
  CHECK(state["disabledActions"].IsArray());

  DebugProtocol::Snapshot boot;
  boot.state = "boot";
  auto nul   = parse(DebugProtocol::state(boot, {}));
  CHECK(nul["params"].IsNull() && nul["data"].IsNull());

  DebugProtocol::Command cmd;
  CHECK(!DebugProtocol::parseCommand(R"({"t":"welcome","hub":{"version":"1"}})", cmd));
  CHECK(!DebugProtocol::parseCommand("not json", cmd));

  CHECK(DebugProtocol::parseCommand(R"({"t":"command","id":"c-7","kind":"ping"})", cmd));
  CHECK(cmd.kind == "ping" && cmd.id == "\"c-7\"");
  auto ping = parse(DebugProtocol::result(cmd, DebugProtocol::execute(cmd), s, disabled));
  CHECK(isStr(ping["t"], "result"));
  CHECK(isStr(ping["id"], "c-7"));
  CHECK(ping["ok"].IsTrue());
  CHECK(ping["result"]["pong"].IsTrue());
  CHECK(isStr(ping["state"], "main_menu"));

  CHECK(DebugProtocol::parseCommand(R"({"t":"command","id":42,"kind":"navigate","stateId":"in_world"})", cmd));
  CHECK(cmd.kind == "navigate" && cmd.target == "in_world" && cmd.params == "null");
  DebugProtocol::Reply failed;
  failed.error = "navigate: nope";
  auto r       = parse(DebugProtocol::result(cmd, failed, s, disabled));
  CHECK(r["id"].IsInt() && r["id"].GetInt() == 42);
  CHECK(r["ok"].IsFalse());
  CHECK(isStr(r["error"], "navigate: nope"));
  CHECK(!r.HasMember("result"));

  CHECK(DebugProtocol::parseCommand(R"({"t":"command","id":1,"kind":"dance"})", cmd));
  CHECK(!DebugProtocol::execute(cmd).ok);
  CHECK(DebugProtocol::parseCommand(R"({"t":"command","id":1,"kind":"setData"})", cmd));
  CHECK(!DebugProtocol::execute(cmd).ok);

  p.instance = "pid42";
  auto inst  = parse(DebugProtocol::hello(p, {"navigate", "screenshot"}, DebugManifest::json(), s, disabled));
  CHECK(isStr(inst["product"]["instance"], "pid42"));
  CHECK(inst["capabilities"].Size() == 2 && isStr(inst["capabilities"][1], "screenshot"));
  }

static DebugProtocol::Command command(const std::string& json) {
  DebugProtocol::Command c;
  CHECK(DebugProtocol::parseCommand(json, c));
  return c;
  }

static void testCommandFields() {
  auto c = command(
    R"({"t":"command","id":"a","kind":"action","actionId":"give_item","params":{"item":"ItMi_Gold","count":5}})");
  CHECK(c.target == "give_item");
  CHECK(c.params == R"({"item":"ItMi_Gold","count":5})");

  c = command(R"({"t":"command","id":"b","kind":"setData","patch":{"player":{"gold":3}}})");
  CHECK(c.params == R"({"player":{"gold":3}})");

  c = command(R"({"t":"command","id":"c","kind":"screenshot","maxWidth":640,"format":"jpeg"})");
  CHECK(c.maxWidth == 640 && c.format == "jpeg");
  std::string err;
  CHECK(DebugProtocol::parseScreenshot(c, err));
  c = command(R"({"t":"command","id":"c","kind":"screenshot"})");
  CHECK(c.maxWidth == 1280 && c.format == "png");
  c = command(R"({"t":"command","id":"c","kind":"screenshot","maxWidth":100000,"format":"gif"})");
  CHECK(c.maxWidth == 4096);
  CHECK(!DebugProtocol::parseScreenshot(c, err) && err.find("png or jpeg") != std::string::npos);
  c = command(R"({"t":"command","id":"c","kind":"screenshot","maxWidth":2})");
  CHECK(c.maxWidth == 16);
  }

static void testNavigate() {
  DebugProtocol::Navigate nav;
  std::string             err;
  auto nv = [&](const std::string& state, const std::string& params) {
    auto c =
      command(R"({"t":"command","id":1,"kind":"navigate","stateId":")" + state + R"(","params":)" + params + "}");
    err.clear();
    return DebugProtocol::parseNavigate(c, nav, err);
    };

  CHECK(nv("in_world", "null") && nav.slot == -1 && !nav.newGame);
  CHECK(nv("in_world", R"({"newGame":true})") && nav.newGame);
  CHECK(nv("in_world", R"({"save":"q"})") && nav.slot == 0);
  CHECK(nv("in_world", R"({"save":3})") && nav.slot == 3);
  CHECK(nv("in_world", R"({"save":"20"})") && nav.slot == 20);
  CHECK(!nv("in_world", R"({"save":"21"})"));
  CHECK(!nv("in_world", R"({"save":"x"})"));
  CHECK(!nv("in_world", R"({"save":1,"newGame":true})") && err.find("not both") != std::string::npos);
  CHECK(!nv("in_world", R"({"level":1})") && err.find("unknown parameter") != std::string::npos);
  CHECK(!nv("in_world", R"([1])"));
  CHECK(nv("main_menu", "null") && nav.menu.empty());
  CHECK(nv("main_menu", R"({"menu":"log","inGame":true})") && nav.menu == "log");
  CHECK(!nv("main_menu", R"({"menu":"settings"})"));
  CHECK(!nv("inventory", "null") && err.find("jumpable") != std::string::npos);
  }

static void testActions() {
  DebugProtocol::Action act;
  std::string           err;
  auto ac = [&](const std::string& id, const std::string& params) {
    auto c = command(R"({"t":"command","id":1,"kind":"action","actionId":")" + id + R"(","params":)" + params + "}");
    err.clear();
    return DebugProtocol::parseAction(c, act, err);
    };

  CHECK(ac("marvin", R"({"command":"cheat full"})") && act.text == "cheat full");
  CHECK(!ac("marvin", "{}") && err.find("\"command\"") != std::string::npos);
  CHECK(!ac("marvin", R"({"command":""})"));
  CHECK(ac("teleport_waypoint", R"({"waypoint":"NW_XARDAS_START"})") && act.text == "NW_XARDAS_START");
  CHECK(ac("give_item", R"({"item":"ItMi_Gold"})") && act.text == "ItMi_Gold" && act.count == 1);
  CHECK(ac("give_item", R"({"instance":"ItFo_Apple","amount":7})") && act.text == "ItFo_Apple" && act.count == 7);
  CHECK(!ac("give_item", R"({"item":"ItMi_Gold","count":0})"));
  CHECK(!ac("give_item", R"({"item":"ItMi_Gold","count":"5"})"));
  CHECK(ac("set_time", R"({"hour":12})") && act.hour == 12 && act.minute == 0 && act.day == -1);
  CHECK(ac("set_time", R"({"hour":23,"minute":59,"day":3})") && act.minute == 59 && act.day == 3);
  CHECK(!ac("set_time", R"({"hour":24})"));
  CHECK(!ac("set_time", R"({"minute":5})"));
  CHECK(ac("load_save", R"({"slot":"q"})") && act.slot == 0);
  CHECK(ac("load_save", R"({"slot":12})") && act.slot == 12);
  CHECK(!ac("load_save", "null"));
  CHECK(ac("heal", "null") && ac("quick_save", "{}") && ac("open_inventory", "null") && ac("close_inventory", "null") &&
        ac("open_map", "null") && ac("new_game", "null"));
  // new_game skips the intro unless asked (T8)
  CHECK(ac("new_game", "null") && !act.intro);
  CHECK(ac("new_game", R"({"intro":false})") && !act.intro);
  CHECK(ac("new_game", R"({"intro":true})") && act.intro);
  CHECK(!ac("new_game", R"({"intro":1})") && err.find("\"intro\" must be a boolean") != std::string::npos);
  CHECK(!ac("new_game", R"({"world":"NEWWORLD.ZEN"})") && err.find("unknown parameter \"world\"") != std::string::npos);
  CHECK(ac("open_document", R"({"item":"ItWr_Map_NewWorld"})"));
  CHECK(ac("dialog_skip", "null"));
  CHECK(ac("dialog_choose", R"({"index":2})") && act.index == 2);
  CHECK(!ac("dialog_choose", "{}"));
  CHECK(!ac("dance", "null") && err.find("Unknown action") != std::string::npos);
  CHECK(!ac("heal", "5"));

  // own map pins (T2c)
  CHECK(ac("add_map_pin", R"({"x":1200.5,"z":-3400,"type":"merchant"})") && act.x == 1200.5f && act.z == -3400.f &&
        act.type == int(MapPins::Type::Merchant) && act.label.empty());
  CHECK(ac("add_map_pin", R"({"x":0,"z":0,"type":"note","label":"Händler am Hafen und noch viel mehr Text"})") &&
        act.label == "H\xC3\xA4ndler am Hafen und noc" && MapPins::labelLength(act.label) == MapPins::MaxLabel);
  CHECK(!ac("add_map_pin", R"({"x":0,"z":0,"type":"chest"})") && err.find("merchant") != std::string::npos);
  CHECK(!ac("add_map_pin", R"({"x":0,"type":"note"})") && err.find("\"z\"") != std::string::npos);
  CHECK(!ac("add_map_pin", R"({"x":"1","z":0,"type":"note"})"));
  CHECK(!ac("add_map_pin", R"({"x":1e9,"z":0,"type":"note"})"));
  CHECK(!ac("add_map_pin", R"({"x":0,"z":0,"type":"note","label":5})"));
  CHECK(!ac("add_map_pin", R"({"x":0,"z":0,"type":"note","colour":"red"})") && err.find("colour") != std::string::npos);
  CHECK(ac("remove_map_pin", R"({"index":3})") && act.index == 3);
  CHECK(!ac("remove_map_pin", R"({"index":200})") && !ac("remove_map_pin", "{}"));
  CHECK(ac("remove_map_pin", R"({"all":true})") && act.all);
  CHECK(!ac("remove_map_pin", R"({"all":false})") && !ac("remove_map_pin", R"({"all":true,"index":1})"));
  CHECK(ac("map_click", R"({"u":0.5,"v":0.25})") && act.u == 0.5f && act.v == 0.25f && act.button == 1);
  CHECK(ac("map_click", R"({"u":0,"v":1,"button":"right"})") && act.button == 2);
  CHECK(ac("map_click", R"({"u":1.2,"v":-0.1,"button":"none"})") && act.button == 0);
  CHECK(!ac("map_click", R"({"u":3,"v":0})") && !ac("map_click", R"({"u":0.5})"));
  CHECK(!ac("map_click", R"({"u":0.5,"v":0.5,"button":"middle"})"));
  CHECK(ac("map_click", R"({"cell":"pin"})") && act.text == "pin" && act.button == 1);
  CHECK(!ac("map_click", R"({"cell":"pin","u":0.5})") && !ac("map_click", R"({"cell":"pin","button":"right"})"));
  CHECK(!ac("map_click", R"({"cell":""})") && !ac("map_click", R"({"cell":5})"));
  CHECK(ac("map_waypoint", R"({"op":"set","x":10.5,"z":-20})") && act.text == "set" && act.hasPos && act.x == 10.5f &&
        act.z == -20.f);
  CHECK(ac("map_waypoint", R"({"op":"set"})") && !act.hasPos);
  CHECK(ac("map_waypoint", R"({"op":"clear"})") && act.text == "clear");
  CHECK(!ac("map_waypoint", "{}") && !ac("map_waypoint", R"({"op":"move"})") &&
        !ac("map_waypoint", R"({"op":"set","x":1})"));
  CHECK(!ac("map_waypoint", R"({"op":"clear","x":1,"z":2})") && !ac("map_waypoint", R"({"op":"set","x":1e9,"z":0})"));
  CHECK(!ac("map_waypoint", R"({"op":"set","y":1})"));
  CHECK(ac("map_zoom", R"({"level":2.5})") && act.level == 2.5f && act.u == 0.5f && act.v == 0.5f);
  CHECK(ac("map_zoom", R"({"level":4,"centerU":0.25,"centerV":1})") && act.level == 4.f && act.u == 0.25f &&
        act.v == 1.f);
  CHECK(!ac("map_zoom", "{}") && !ac("map_zoom", R"({"level":5})") && !ac("map_zoom", R"({"level":0.5})"));
  // L15-T4: map_focus, map_back, map_opened_item
  CHECK(ac("map_focus", R"({"zone":"city_market"})") && act.text == "city_market" && act.highlight);
  CHECK(ac("map_focus", R"({"zone":"city_market","highlight":false})") && !act.highlight);
  CHECK(ac("map_focus", R"({"x":100,"z":-200.5,"w":-300,"h":400})") && act.text.empty() && act.x == 100.f &&
        act.z == -200.5f && act.w == -300.f && act.h == 400.f);
  CHECK(!ac("map_focus", "{}") && !ac("map_focus", R"({"zone":"a","x":1,"z":1,"w":1,"h":1})") &&
        !ac("map_focus", R"({"x":1,"z":1,"w":1})") && !ac("map_focus", R"({"zone":"Bad Id"})") &&
        !ac("map_focus", R"({"zone":"a","highlight":1})") && !ac("map_focus", R"({"x":1e9,"z":0,"w":1,"h":1})"));
  CHECK(ac("map_back", "{}") && act.text == "back");
  CHECK(ac("map_back", R"({"op":"home"})") && act.text == "home");
  CHECK(!ac("map_back", R"({"op":"close"})") && !ac("map_back", R"({"op":1})") && !ac("map_back", R"({"x":1})"));
  CHECK(ac("map_opened_item", R"({"op":"add","item":"ItWr_Map_NewWorld_City"})") && act.text == "add" &&
        act.label == "ItWr_Map_NewWorld_City");
  CHECK(ac("map_opened_item", R"({"op":"clear"})") && act.text == "clear");
  CHECK(!ac("map_opened_item", "{}") && !ac("map_opened_item", R"({"op":"add"})") &&
        !ac("map_opened_item", R"({"op":"add","item":"bad name"})") &&
        !ac("map_opened_item", R"({"op":"clear","item":"A"})") && !ac("map_opened_item", R"({"op":"del"})"));
  CHECK(!ac("map_zoom", R"({"level":2,"centerU":1.5})") && !ac("map_zoom", R"({"level":2,"u":0.5})"));

  // trigger_hint (L15-H2): id upper-cased; kind from the LOG_ prefix unless given
  CHECK(ac("trigger_hint", R"({"id":"dia_test_alpha_01"})") && act.text == "DIA_TEST_ALPHA_01" && !act.log);
  CHECK(ac("trigger_hint", R"({"id":"LOG_E40C292C"})") && act.text == "LOG_E40C292C" && act.log);
  CHECK(ac("trigger_hint", R"({"id":"LOG_E40C292C","kind":"dialog"})") && !act.log);
  CHECK(ac("trigger_hint", R"({"id":"DIA_TEST","kind":"log"})") && act.log);
  CHECK(!ac("trigger_hint", "{}") && !ac("trigger_hint", R"({"id":""})") && !ac("trigger_hint", R"({"id":5})"));
  CHECK(!ac("trigger_hint", R"({"id":"DIA_TEST","kind":"quest"})") && !ac("trigger_hint", R"({"id":"A","x":1})"));

  // track_quest (L25-T1): empty = none
  CHECK(ac("track_quest", R"({"quest":"The Lost Shells"})") && act.text == "The Lost Shells");
  CHECK(ac("track_quest", R"({"quest":""})") && act.text.empty());
  CHECK(!ac("track_quest", "{}") && !ac("track_quest", R"({"quest":1})") &&
        !ac("track_quest", R"({"quest":"A","x":1})"));
  // or a note topic (L32-T1), never both
  CHECK(ac("track_quest", R"({"quest":"A"})") && !act.note);
  CHECK(ac("track_quest", R"({"note":"Glimmer Traders"})") && act.note && act.text == "Glimmer Traders");
  CHECK(ac("track_quest", R"({"note":""})") && act.note && act.text.empty());
  CHECK(!ac("track_quest", R"({"note":1})") && !ac("track_quest", R"({"quest":"A","note":"B"})"));

  CHECK(DebugProtocol::saveFile(0) == "save_slot_0.sav");
  CHECK(DebugProtocol::saveFile(7) == "save_slot_7.sav");
  CHECK(DebugProtocol::parseSlot("\"quick\"") == 0);
  CHECK(DebugProtocol::parseSlot("-1") == -1);
  CHECK(DebugProtocol::parseSlot("\"\"") == -1);

  // map documents: Gothic II's NewWorld map passes top > bottom (h = -93000)
  CHECK(DebugProtocol::isMapBounds(128000, -93000));
  CHECK(DebugProtocol::isMapBounds(100, 100));
  CHECK(!DebugProtocol::isMapBounds(0, 0));
  CHECK(!DebugProtocol::isMapBounds(100, 0));
  }

static void testDataPatch() {
  DebugProtocol::DataPatch d;
  std::string              err;
  CHECK(DebugProtocol::parseDataPatch(R"({"time":{"hour":7,"minute":30},"player":{"hp":10,"mana":0,"gold":99}})", d,
                                      err));
  CHECK(d.hour == 7 && d.minute == 30 && d.hp == 10 && d.mana == 0 && d.gold == 99);
  CHECK(DebugProtocol::parseDataPatch(R"({"player":{"gold":0}})", d, err) && d.gold == 0 && d.hp == -1 && d.hour == -1);
  CHECK(!DebugProtocol::parseDataPatch(R"({"paused":true})", d, err) &&
        err.find("\"paused\" is read-only") != std::string::npos);
  CHECK(!DebugProtocol::parseDataPatch(R"({"player":{"level":5}})", d, err) &&
        err.find("\"player.level\" is read-only") != std::string::npos);
  CHECK(!DebugProtocol::parseDataPatch(R"({"time":{"day":5}})", d, err));
  CHECK(!DebugProtocol::parseDataPatch(R"({"time":{"hour":24}})", d, err));
  CHECK(!DebugProtocol::parseDataPatch(R"({"player":{"gold":-1}})", d, err));
  CHECK(!DebugProtocol::parseDataPatch(R"({"player":{"gold":null}})", d, err));
  CHECK(!DebugProtocol::parseDataPatch(R"({"player":5})", d, err));
  CHECK(!DebugProtocol::parseDataPatch(R"({})", d, err) && err.find("changes nothing") != std::string::npos);
  CHECK(!DebugProtocol::parseDataPatch("null", d, err));
  }

static void testImage() {
  // 4x2 RGBA: left half red, right half blue
  std::vector<uint8_t> px;
  for(int y = 0; y < 2; ++y)
    for(int x = 0; x < 4; ++x) {
      px.push_back(x < 2 ? 255 : 0);
      px.push_back(0);
      px.push_back(x < 2 ? 0 : 255);
      px.push_back(0);
      }
  std::vector<uint8_t> out;
  uint32_t             w = 0, h = 0;
  DebugProtocol::scaleRgb(px.data(), 4, 2, 2, out, w, h);
  CHECK(w == 2 && h == 1 && out.size() == 6);
  CHECK(out[0] == 255 && out[1] == 0 && out[2] == 0);
  CHECK(out[3] == 0 && out[4] == 0 && out[5] == 255);

  DebugProtocol::scaleRgb(px.data(), 4, 2, 1280, out, w, h); // never upscales
  CHECK(w == 4 && h == 2 && out.size() == 24);
  CHECK(out[9] == 0 && out[11] == 255);

  std::vector<uint8_t> big(1920 * 1080 * 4, 128);
  DebugProtocol::scaleRgb(big.data(), 1920, 1080, 640, out, w, h);
  CHECK(w == 640 && h == 360 && out[0] == 128 && out.back() == 128);

  auto img = parse(DebugProtocol::image("image/png", "AAAA", 640, 360));
  CHECK(isStr(img["mime"], "image/png") && isStr(img["data"], "AAAA"));
  CHECK(img["width"].GetUint() == 640 && img["height"].GetUint() == 360);
  }

static void testManifest() {
  const auto json = DebugManifest::json();
  CHECK(json.substr(0, json.find("\"dataSchema\"")).size() < 65535); // MSVC limit for concatenated string literals
  CHECK(json.substr(json.find("\"dataSchema\"")).size() < 65535);

  rapidjson::Document m;
  m.Parse(json.data(), json.size());
  CHECK(!m.HasParseError());
  if(m.HasParseError() || !m.IsObject())
    return;

  std::set<std::string> states;
  for(auto& st : m["states"].GetArray()) {
    CHECK(st.HasMember("docs") && st["docs"].HasMember("summary"));
    states.insert(st["id"].GetString());
    }
  for(auto id : {"boot", "loading", "main_menu", "in_world", "inventory", "dialog", "document", "console", "video",
                 "chapter", "paused"})
    CHECK(states.count(id) == 1);
  CHECK(states.count(m["initialState"].GetString()) == 1);
  for(auto& j : m["jumpable"].GetArray())
    CHECK(states.count(j.GetString()) == 1);

  const auto states2 = DebugProtocol::actionStates(json);
  CHECK(states2.size() == 24);
  for(auto& [id, in] : states2)
    if(id == "close_inventory")
      CHECK(in.size() == 1 && in[0] == "inventory");

  const auto actions = DebugProtocol::actionIds(json);
  CHECK(actions.size() == 24);
  std::set<std::string> actionSet(actions.begin(), actions.end());
  for(auto id : {"marvin", "teleport_waypoint", "give_item", "set_time", "heal", "new_game", "load_save", "quick_save",        "open_inventory", "close_inventory", "open_map",    "open_document",
              "dialog_skip",  "dialog_choose",     "add_map_pin",    "remove_map_pin",  "map_click",    "map_zoom",
              "map_waypoint", "map_focus",         "map_back",       "map_opened_item", "trigger_hint", "track_quest"})
    CHECK(actionSet.count(id) == 1);
  for(auto& a : m["actions"].GetArray()) {
    CHECK(a.HasMember("params") && a.HasMember("docs"));
    for(auto& s : a["availableIn"].GetArray())
      CHECK(states.count(s.GetString()) == 1);
    }

  bool autoBootMenu = false, autoLoadingWorld = false;
  for(auto& t : m["transitions"].GetArray()) {
    const std::string from = t["from"].GetString(), to = t["to"].GetString();
    CHECK(states.count(from) == 1);
    CHECK(states.count(to) == 1);
    CHECK(t.HasMember("docs"));
    if(t.HasMember("action"))
      CHECK(actionSet.count(t["action"].GetString()) == 1);
    const bool isAuto = t.HasMember("auto") && t["auto"].IsTrue();
    autoBootMenu |= isAuto && from == "boot" && to == "main_menu";
    autoLoadingWorld |= isAuto && from == "loading" && to == "in_world";
    }
  CHECK(autoBootMenu);
  CHECK(autoLoadingWorld);

  std::set<std::string> flows;
  for(auto& f : m["flows"].GetArray()) {
    flows.insert(f["id"].GetString());
    for(auto& st : f["steps"].GetArray()) {
      const std::string kind = st["do"].GetString();
      if(kind == "action")
        CHECK(actionSet.count(st["action"].GetString()) == 1);
      if(kind == "navigate")
        CHECK(states.count(st["state"].GetString()) == 1);
      }
    }
  for(auto id : {"smoke", "teleport-screenshot", "save-load-roundtrip", "release-review", "hint-status"})
    CHECK(flows.count(id) == 1);

  for(auto& a : m["actions"].GetArray())
    if(isStr(a["id"], "new_game")) {
      auto& intro = a["params"]["properties"]["intro"];
      CHECK(intro.IsObject() && isStr(intro["type"], "boolean") && intro["default"].IsFalse());
      }

  CHECK(m["dataSchema"]["properties"].HasMember("player"));
  CHECK(m["dataSchema"]["properties"]["ui"]["properties"].HasMember("cursor"));
  auto& headless = m["dataSchema"]["properties"]["build"]["properties"]["headless"];
  CHECK(headless.IsObject() && isStr(headless["type"], "boolean") && headless["readOnly"].IsTrue());
  CHECK(m["dataSchema"]["properties"]["fog"]["properties"].HasMember("cells"));
  CHECK(m["dataSchema"]["properties"]["fog"]["properties"].HasMember("wholeMap"));
  auto& mapPins = m["dataSchema"]["properties"]["mapPins"];
  CHECK(mapPins.IsObject() && mapPins["properties"].HasMember("count") && mapPins["properties"].HasMember("pins"));
  CHECK(mapPins["properties"]["pins"]["items"]["properties"].HasMember("index"));
  auto& mapZones = m["dataSchema"]["properties"]["mapZones"];
  CHECK(mapZones.IsObject() && mapZones["properties"].HasMember("count") && mapZones["properties"].HasMember("total") &&
        mapZones["properties"].HasMember("discovered"));
  auto& mapHints = m["dataSchema"]["properties"]["mapHints"];
  CHECK(mapHints.IsObject() && mapHints["properties"].HasMember("count") && mapHints["properties"].HasMember("hover"));
  auto& hintMarker = mapHints["properties"]["markers"]["items"]["properties"];
  for(const char* k : {"id", "kind", "target", "x", "z", "resolved", "pending", "source"})
    CHECK(hintMarker.HasMember(k));
  auto& hintArea = mapHints["properties"]["areas"]["items"]["properties"];
  for(const char* k : {"zone", "hints", "pending"})
    CHECK(hintArea.HasMember(k));
  auto& mapQuests = m["dataSchema"]["properties"]["mapQuests"];
  CHECK(mapQuests.IsObject() && mapQuests["properties"].HasMember("tracked") &&
        mapQuests["properties"].HasMember("shown") && mapQuests["properties"].HasMember("open"));
  for(const char* k : {"name", "hints", "hintsHere"})
    CHECK(mapQuests["properties"]["quests"]["items"]["properties"].HasMember(k));
  auto& mapNotes = m["dataSchema"]["properties"]["mapNotes"];
  CHECK(mapNotes.IsObject() && mapNotes["properties"].HasMember("tracked") && mapNotes["properties"].HasMember("open"));
  for(const char* k : {"name", "entries", "entriesHere"})
    CHECK(mapNotes["properties"]["notes"]["items"]["properties"].HasMember(k));
  auto& mapNpcs = m["dataSchema"]["properties"]["mapNpcs"];
  CHECK(mapNpcs.IsObject() && mapNpcs["properties"].HasMember("count") && mapNpcs["properties"].HasMember("shown") &&
        mapNpcs["properties"].HasMember("tags"));
  auto& npcTag = mapNpcs["properties"]["tags"]["items"]["properties"];
  CHECK(npcTag.HasMember("instance") && npcTag.HasMember("kind") && npcTag.HasMember("world") &&
        npcTag.HasMember("x") && npcTag.HasMember("z") && npcTag.HasMember("shown"));
  CHECK(npcTag["kind"]["enum"].Size() == size_t(MapNpcs::Kind::Count));
  CHECK(mapNpcs["properties"].HasMember("quest") && npcTag.HasMember("quest") && npcTag.HasMember("questTopic"));
  CHECK(isStr(npcTag["quest"]["type"], "boolean") && npcTag["questTopic"]["type"].IsArray());
  CHECK(mapNpcs["properties"].HasMember("tagged") && mapNpcs["properties"].HasMember("unveiled") &&
        mapNpcs["properties"].HasMember("unveiledQuest") && mapNpcs["properties"]["unveiledNpcs"]["items"]["properties"].HasMember("unveiled"));
  auto& mapChests = m["dataSchema"]["properties"]["mapChests"];
  CHECK(mapChests.IsObject() && mapChests["properties"].HasMember("count") &&
        mapChests["properties"].HasMember("total") && mapChests["properties"].HasMember("chests"));
  for(auto& [id, states] : states2) {
    if(id == "add_map_pin" || id == "remove_map_pin")
      CHECK(states == std::vector<std::string>({"in_world", "document"}));
    if(id == "map_click" || id == "map_zoom" || id == "map_focus" || id == "map_back")
      CHECK(states == std::vector<std::string>({"document"}));
    if(id == "map_opened_item")
      CHECK(states == std::vector<std::string>({"in_world", "document"}));
    }
  for(auto& st : m["states"].GetArray())
    if(std::string(st["id"].GetString()) == "document")
      CHECK(st["params"]["properties"].HasMember("fog") && st["params"]["properties"].HasMember("hint"));
  auto& hints = m["dataSchema"]["properties"]["hints"];
  CHECK(hints.IsObject() && hints["properties"].HasMember("loaded") && hints["properties"].HasMember("reason") &&
        hints["properties"].HasMember("unlocked") && hints["properties"].HasMember("pending") &&
        hints["properties"].HasMember("linked") && hints["properties"].HasMember("notes") &&
        hints["properties"].HasMember("autoJump") && hints["properties"].HasMember("phase"));
  CHECK(m["dataSchema"]["properties"]["settings"]["properties"].HasMember("mapHintAutoJump"));
  for(auto& [id, states] : states2)
    if(id == "trigger_hint")
      CHECK(states == std::vector<std::string>({"in_world", "dialog"}));
    else if(id == "track_quest")
      CHECK(states == std::vector<std::string>({"in_world", "dialog", "document"}));
  }

// Steps of the flow `id` in a manifest; null if it is missing.
static const rapidjson::Value* flowSteps(const rapidjson::Document& m, std::string_view id) {
  for(auto& f : m["flows"].GetArray())
    if(std::string_view(f["id"].GetString()) == id)
      return &f["steps"];
  return nullptr;
  }

// D-017: the release-review flow, its review fields, and the manifest for hubs before 2.1.
static void testReleaseReview() {
  rapidjson::Document m;
  const auto          json = DebugManifest::json();
  m.Parse(json.data(), json.size());
  CHECK(!m.HasParseError());
  if(m.HasParseError())
    return;
  auto steps = flowSteps(m, "release-review");
  CHECK(steps != nullptr && steps->IsArray());
  if(steps == nullptr)
    return;

  std::set<std::string> scenarios;
  int                   clips = 0;
  for(auto& st : steps->GetArray()) {
    const std::string kind = st["do"].GetString();
    const bool        known = kind == "navigate" || kind == "action" || kind == "screenshot" || kind == "clip" ||
                       kind == "wait" || kind == "assert";
    CHECK(known);
    if(kind != "screenshot" && kind != "clip")
      continue;
    // hub 2.1 rules: scenario id, label as the title, a description and 2-5 short checks
    CHECK(st.HasMember("scenario") && st["scenario"].IsString());
    const std::string id = st["scenario"].GetString();
    const bool        validId = id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-/") == std::string::npos;
    CHECK(!id.empty() && id.size() <= 128 && validId);
    CHECK(scenarios.insert(id).second);
    CHECK(st.HasMember("label") && st["label"].IsString());
    CHECK(st.HasMember("description") && st["description"].IsString() && st["description"].GetStringLength() <= 2000);
    CHECK(st.HasMember("checks") && st["checks"].IsArray());
    CHECK(st["checks"].Size() >= 2 && st["checks"].Size() <= 5);
    for(auto& c : st["checks"].GetArray())
      CHECK(c.IsString() && c.GetStringLength() > 0 && c.GetStringLength() <= 200);
    if(kind == "clip") {
      ++clips;
      CHECK(st["durationMs"].GetInt() <= 6000 && st["fps"].GetInt() <= 12);
      }
    }
  static const char* expected[] = {"menu/main",        "menu/status",      "world/start-xardas", "world/khorinis-market",
                              "inventory/player",
                              "map/fog-start",
                              "map/fog-explored",
                              "map/pins",
                              "map/pin-picker",
                              "map/zoomed",
                              "map/real-map-pins",
                              "document/letter",
                              "dialog/xardas-choices",
                              "map/context-menu",
                              "map/delete-confirm",
                              "map/waypoint",
                              "map/zone-highlight",
                              "map/city-map"};
  for(auto id : expected)
    CHECK(scenarios.count(id) == 1);
  CHECK(clips >= 1);

  // The hello carries the flow with every clip as a screenshot, the rest unchanged.
  rapidjson::Document c;
  const auto          compat = DebugManifest::compatJson();
  c.Parse(compat.data(), compat.size());
  CHECK(!c.HasParseError());
  if(c.HasParseError())
    return;
  CHECK(c["flows"].Size() == m["flows"].Size());
  CHECK(c["actions"].Size() == m["actions"].Size());
  auto compatSteps = flowSteps(c, "release-review");
  CHECK(compatSteps != nullptr && compatSteps->Size() == steps->Size());
  if(compatSteps == nullptr || compatSteps->Size() != steps->Size())
    return;
  for(rapidjson::SizeType i = 0; i < steps->Size(); ++i) {
    auto& full = (*steps)[i];
    auto& st   = (*compatSteps)[i];
    CHECK(std::string_view(st["do"].GetString()) != "clip");
    if(std::string_view(full["do"].GetString()) == "clip") {
      CHECK(isStr(st["do"], "screenshot"));
      CHECK(!st.HasMember("durationMs") && !st.HasMember("fps"));
      CHECK(st["scenario"] == full["scenario"] && st["checks"] == full["checks"]);
      }
    else {
      CHECK(st == full);
      }
    }

  CHECK(!DebugManifest::hubSupportsClips(""));
  CHECK(!DebugManifest::hubSupportsClips("2"));
  CHECK(!DebugManifest::hubSupportsClips("2.0.0"));
  CHECK(!DebugManifest::hubSupportsClips("1.9.9"));
  CHECK(!DebugManifest::hubSupportsClips("x.1"));
  CHECK(DebugManifest::hubSupportsClips("2.1.0"));
  CHECK(DebugManifest::hubSupportsClips("2.10.3"));
  CHECK(DebugManifest::hubSupportsClips("3.0.0"));

  std::string version = "old";
  CHECK(DebugProtocol::parseWelcome(R"({"t":"welcome","hub":{"version":"2.1.0","interface":"2"}})", version));
  CHECK(version == "2.1.0");
  CHECK(DebugProtocol::parseWelcome(R"({"t":"welcome"})", version) && version.empty());
  CHECK(!DebugProtocol::parseWelcome(R"({"t":"command","kind":"ping"})", version));
  CHECK(!DebugProtocol::parseWelcome("not json", version));
  DebugProtocol::Command cmd;
  CHECK(!DebugProtocol::parseCommand(R"({"t":"welcome","hub":{"version":"2.1.0"}})", cmd));

  rapidjson::Document msg;
  const auto          text = DebugProtocol::manifest(json);
  msg.Parse(text.data(), text.size());
  CHECK(!msg.HasParseError() && isStr(msg["t"], "manifest") && msg["manifest"] == m);
  }

static void testUtf8() {
  CHECK(DebugProtocol::validUtf8("Hello") == "Hello");
  CHECK(DebugProtocol::validUtf8("Sch\xC3\xA4" "del") == "Sch\xC3\xA4" "del");
  CHECK(DebugProtocol::validUtf8("\xE2\x82\xAC") == "\xE2\x82\xAC");
  CHECK(DebugProtocol::validUtf8("\xF0\x9F\x98\x80") == "\xF0\x9F\x98\x80");
  CHECK(DebugProtocol::validUtf8("Sch\xE4" "del") == "Sch?del"); // Windows-1252
  CHECK(DebugProtocol::validUtf8("\xC0\xAF") == "??");
  CHECK(DebugProtocol::validUtf8("\xED\xA0\x80") == "???");
  CHECK(DebugProtocol::validUtf8("\xC3") == "?");
  }

static bool near(float a, float b, float eps = 0.5f) {
  return std::fabs(a - b) <= eps;
  }

static void testMapProjection() {
  using MapProjection::Rect;
  // Gothic II NewWorld: Doc_SetLevelCoords(-28000, 50500, 95500, -42500) -> h is negative
  const Rect world{-28000, 50500, 123500, -93000};
  const Rect page{100, 50, 800, 600};
  float px = 0, py = 0, wx = 0, wz = 0;

  // corners: top-left of the page is (left, top), bottom-right is (right, bottom)
  CHECK(MapProjection::worldToPage(page, world, -28000.f, 50500.f, px, py) && near(px, 100) && near(py, 50));
  CHECK(MapProjection::worldToPage(page, world, 95500.f, -42500.f, px, py) && near(px, 900) && near(py, 650));
  CHECK(MapProjection::pageToWorld(page, world, 100.f, 50.f, wx, wz) && near(wx, -28000) && near(wz, 50500));
  CHECK(MapProjection::pageToWorld(page, world, 900.f, 650.f, wx, wz) && near(wx, 95500) && near(wz, -42500));
  // larger z is further up the page
  CHECK(MapProjection::worldToPage(page, world, 0.f, 0.f, px, py));
  float px2 = 0, py2 = 0;
  CHECK(MapProjection::worldToPage(page, world, 0.f, 1000.f, px2, py2) && py2 < py && near(px2, px));

  // round trips
  for(float x : {-27000.f, 0.f, 12345.f, 95000.f})
    for(float z : {-42000.f, -1.f, 4321.f, 50000.f}) {
      CHECK(MapProjection::worldToPage(page, world, x, z, px, py));
      CHECK(MapProjection::pageToWorld(page, world, px, py, wx, wz) && near(wx, x, 1.f) && near(wz, z, 1.f));
      }
  CHECK(MapProjection::pageToWorld(page, world, 437.f, 211.f, wx, wz));
  CHECK(MapProjection::worldToPage(page, world, wx, wz, px, py) && near(px, 437, 0.01f) && near(py, 211, 0.01f));

  // positive height (Gothic I style) works the same way
  const Rect up{0, 0, 1000, 2000};
  CHECK(MapProjection::worldToPage(page, up, 500.f, 500.f, px, py) && near(px, 500) && near(py, 200));

  // fractions, hit tests, empty bounds
  MapProjection::fractionToPage(page, 0.5f, 0.25f, px, py);
  CHECK(near(px, 500) && near(py, 200));
  CHECK(MapProjection::inPage(page, 100.f, 50.f) && !MapProjection::inPage(page, 900.f, 300.f) &&
        !MapProjection::inPage(page, 99.f, 300.f));
  CHECK(MapProjection::inWorld(world, 0.f, 0.f) && MapProjection::inWorld(world, 95500.f, -42500.f));
  CHECK(!MapProjection::inWorld(world, 0.f, 60000.f) && !MapProjection::inWorld(world, -30000.f, 0.f));
  CHECK(!MapProjection::worldToPage(page, Rect{0, 0, 100, 0}, 1.f, 1.f, px, py));
  CHECK(!MapProjection::pageToWorld(Rect{0, 0, 0, 10}, world, 1.f, 1.f, wx, wz));
  }

// Serialize-like stream: write(...) / read(...) of the types MapPins uses; reads past the end throw.
struct TestStream {
  std::string buf;
  size_t      at = 0;

  void raw(const void* p, size_t n) { buf.append(static_cast<const char*>(p), n); }
  void get(void* p, size_t n) {
    if(at + n > buf.size())
      throw std::runtime_error("unable to read save-game file");
    std::memcpy(p, buf.data() + at, n);
    at += n;
    }
  void put(uint32_t v) { raw(&v, sizeof(v)); }
  void put(float v) { raw(&v, sizeof(v)); }
  void put(uint8_t v) { raw(&v, sizeof(v)); }
  void put(const std::string& s) {
    put(uint32_t(s.size()));
    raw(s.data(), s.size());
    }
  void take(uint32_t& v) { get(&v, sizeof(v)); }
  void take(float& v) { get(&v, sizeof(v)); }
  void take(uint8_t& v) { get(&v, sizeof(v)); }
  void take(std::string& s) {
    uint32_t n = 0;
    take(n);
    if(at + n > buf.size())
      throw std::runtime_error("unable to read save-game file");
    s.assign(buf.data() + at, n);
    at += n;
    }
  template<class... A>
  void write(const A&... a) { (put(a), ...); }
  template<class... A>
  void read(A&... a) { (take(a), ...); }
  };

// L15-T4: fit a rectangle, zone bounds, which map item covers a zone (D-028)
static void testMapFocus() {
  auto eq = [](float a, float b) { return std::fabs(a - b) < 0.01f; };
  const MapView::RectF view{100, 50, 800, 600};
  float sx = 0, sy = 0;

  // a rectangle in the middle: zoom from the larger side with the margin, centred
  MapView v;
  CHECK(v.fitRect(view, MapView::RectF{400, 250, 200, 100}, 0.f));
  CHECK(eq(v.zoom, 4.f) && eq(v.cu, (500.f - 100.f) / 800.f) && eq(v.cv, (300.f - 50.f) / 600.f));
  v.reset();
  CHECK(v.fitRect(view, MapView::RectF{400, 250, 400, 100}, 0.25f));
  CHECK(eq(v.zoom, 2.f / 1.25f));     // min(800/400, 600/100) / 1.25
  v.toScreen(view, 600, 300, sx, sy); // target centre is the view centre when not clamped
  CHECK(eq(sx, 500) && eq(sy, 350));
  // a corner rectangle: the centre is clamped, the map still fills the view
  v.reset();
  CHECK(v.fitRect(view, MapView::RectF{100, 50, 100, 100}, 0.f));
  CHECK(eq(v.zoom, 4.f) && eq(v.cu, 0.125f) && eq(v.cv, 0.125f));
  v.reset();
  CHECK(v.fitRect(view, MapView::RectF{800, 550, 100, 100}, 0.f));
  CHECK(eq(v.cu, 0.875f) && eq(v.cv, 0.875f));
  // as large as the map or larger: zoom 1, centred; tiny: MaxZoom
  v.reset();
  CHECK(v.fitRect(view, MapView::RectF{0, 0, 5000, 5000}, 0.2f));
  CHECK(eq(v.zoom, 1.f) && eq(v.cu, 0.5f) && eq(v.cv, 0.5f));
  CHECK(v.fitRect(view, MapView::RectF{500, 300, 0.01f, 0.01f}, 0.f));
  CHECK(eq(v.zoom, MapView::MaxZoom));
  // empty or non-finite input: unchanged, no NaN
  v.setCenter(2.f, 0.3f, 0.6f);
  const MapView before = v;
  CHECK(!v.fitRect(view, MapView::RectF{400, 250, 0, 100}, 0.f));
  CHECK(!v.fitRect(view, MapView::RectF{400, 250, -5, 100}, 0.f));
  CHECK(!v.fitRect(view, MapView::RectF{std::nanf(""), 250, 10, 10}, 0.f));
  CHECK(!v.fitRect(view, MapView::RectF{400, 250, INFINITY, 10}, 0.f));
  CHECK(!v.fitRect(view, MapView::RectF{400, 250, 10, 10}, std::nanf("")));
  CHECK(!v.fitRect(MapView::RectF{}, MapView::RectF{1, 1, 1, 1}, 0.f));
  CHECK(v.zoom == before.zoom && v.cu == before.cu && v.cv == before.cv);
  CHECK(v.fitRect(view, MapView::RectF{400, 250, 100, 100}, -5.f) && std::isfinite(v.zoom)); // negative margin = 0

  // zone bounds through the G2 world rectangle (negative height) land inside the page
  const MapProjection::Rect page{10, 20, 1000, 1000};
  const MapProjection::Rect world{-28000, 50500, 123500, -93000}; // Doc_SetLevelCoords(-28000, 50500, 95500, -42500): z runs up
  const auto* market = MapZones::find("newworld.zen", "city_market");
  CHECK(market != nullptr);
  if(market != nullptr) {
    float x0 = 0, z0 = 0, x1 = 0, z1 = 0;
    CHECK(MapItemRects::zoneBounds(*market, x0, z0, x1, z1) && x0 < x1 && z0 < z1);
    float px0 = 0, py0 = 0, px1 = 0, py1 = 0;
    CHECK(MapProjection::worldToPage(page, world, x0, z0, px0, py0) &&
          MapProjection::worldToPage(page, world, x1, z1, px1, py1));
    CHECK(px1 > px0 && py1 < py0); // z runs up the page
    CHECK(MapProjection::inPage(page, px0, py0) && MapProjection::inPage(page, px1, py1));
    }

  // which map item covers a zone: all six city quarters the city map, the rest nothing
  for(auto id : {"city_harbour", "city_barracks", "city_market", "city_temple", "city_lower", "city_upper"}) {
    const auto* z = MapZones::find("newworld.zen", id);
    CHECK(z != nullptr);
    if(z == nullptr)
      continue;
    const auto* item = MapItemRects::forZone(*z);
    CHECK(item != nullptr && !item->whole && item->item == "ItWr_Map_NewWorld_City");
    }
  for(auto id : {"tavern", "lobart", "xardas", "monastery", "north_forest", "city_woods", "lighthouse", "paladin_ship"}) {
    const auto* z = MapZones::find("newworld.zen", id);
    CHECK(z != nullptr && MapItemRects::forZone(*z) == nullptr);
    }
  for(auto& z : MapZones::all())
    if(z.world != "newworld.zen")
      CHECK(MapItemRects::forZone(z) == nullptr);
  // whole-world items never count, whatever their (zero) rectangle
  const MapItemRects::Item whole{"newworld.zen", "ItWr_Map_NewWorld", true, -1000000, 1000000, 1000000, -1000000};
  CHECK(!MapItemRects::covers(whole, *MapZones::find("newworld.zen", "city_market")));
  CHECK(MapItemRects::find("newworld.zen", "itwr_map_newworld_city") != nullptr);
  CHECK(MapItemRects::find("", "ITWR_MAP_OLDWORLD") != nullptr &&
        MapItemRects::find("newworld.zen", "ITWR_MAP_OLDWORLD") == nullptr);
  CHECK(MapItemRects::find("newworld.zen", "ItWr_Letter") == nullptr);
  // the stored name matches the item instance name the opened set uses
  MapOpenedItems opened;
  CHECK(opened.add(MapItemRects::find("newworld.zen", "ItWr_Map_NewWorld_City")->item));
  CHECK(opened.contains("ITWR_MAP_NEWWORLD_CITY"));
  }

// L15-T5: opened map items unveil the friendly NPCs of their area (D-029)
static void testMapUnveil() {
  MapOpenedItems opened;
  // nothing opened: nothing unveiled, in any world
  CHECK(MapUnveil::itemsFor("newworld.zen", opened).empty());

  // wrong world: a new-world item opens nothing in the old world
  CHECK(opened.add("ItWr_Map_NewWorld"));
  CHECK(MapUnveil::itemsFor("oldworld.zen", opened).empty());
  CHECK(MapUnveil::itemsFor("addonworld.zen", opened).empty());
  auto whole = MapUnveil::itemsFor("newworld.zen", opened);
  CHECK(whole.size() == 1 && whole[0]->whole);
  CHECK(MapUnveil::itemsFor("NEWWORLD.ZEN", opened).size() == 1); // the world compares case-insensitively
  // a whole-world item covers everything, also far outside any rectangle
  CHECK(MapUnveil::coveredByAny(whole, 0, 0) && MapUnveil::coveredByAny(whole, 1e6f, -1e6f));

  // the city item: only inside its rectangle (-6900, 11800, 21600, -9400), edges included
  MapOpenedItems cityOnly;
  CHECK(cityOnly.add("ITWR_MAP_NEWWORLD_CITY")); // upper case as stored
  auto city = MapUnveil::itemsFor("newworld.zen", cityOnly);
  CHECK(city.size() == 1 && !city[0]->whole);
  CHECK(MapUnveil::covers(*city[0], 0, 0));
  CHECK(MapUnveil::covers(*city[0], -6900, 11800) && MapUnveil::covers(*city[0], 21600, -9400));
  CHECK(MapUnveil::covers(*city[0], -6900, -9400) && MapUnveil::covers(*city[0], 21600, 11800));
  CHECK(!MapUnveil::covers(*city[0], -6901, 0) && !MapUnveil::covers(*city[0], 21601, 0));
  CHECK(!MapUnveil::covers(*city[0], 0, 11801) && !MapUnveil::covers(*city[0], 0, -9401));
  CHECK(!MapUnveil::covers(*city[0], 100000, 100000));

  // corners in any order cover the same area (min/max normalisation)
  const MapItemRects::Item swapped{"newworld.zen", "X", false, 100, -50, -100, 50};
  CHECK(MapUnveil::covers(swapped, 0, 0) && MapUnveil::covers(swapped, -100, -50) && MapUnveil::covers(swapped, 100, 50));
  CHECK(!MapUnveil::covers(swapped, 101, 0) && !MapUnveil::covers(swapped, 0, 51));

  // the union of two items: inside either
  const MapItemRects::Item a{"newworld.zen", "A", false, 0, 10, 10, 0}, b{"newworld.zen", "B", false, 100, 110, 110, 100};
  const std::vector<const MapItemRects::Item*> both{&a, &b};
  CHECK(MapUnveil::coveredByAny(both, 5, 5) && MapUnveil::coveredByAny(both, 105, 105));
  CHECK(!MapUnveil::coveredByAny(both, 50, 50) && !MapUnveil::coveredByAny({}, 5, 5));
  // both real items of the new world: a position outside the city is still covered by the whole-world item
  CHECK(opened.add("ITWR_MAP_NEWWORLD_CITY"));
  auto two = MapUnveil::itemsFor("newworld.zen", opened);
  CHECK(two.size() == 2 && MapUnveil::coveredByAny(two, 90000, 90000));
  // an item the table does not know opens nothing
  MapOpenedItems unknown;
  CHECK(unknown.add("ITWR_LETTER") && MapUnveil::itemsFor("newworld.zen", unknown).empty());
  // clearing the set takes everything back; the revision moved, so a cache keyed on it refreshes
  const auto rev = opened.revision();
  opened.clear();
  CHECK(opened.revision() != rev && MapUnveil::itemsFor("newworld.zen", opened).empty());

  // who is eligible: living, human, non-hostile, not the hero
  MapUnveil::Facts f;
  f.isHuman = true;
  CHECK(MapUnveil::eligible(f));                      // a friendly or neutral townsperson
  { auto g = f; g.isPlayer = true;  CHECK(!MapUnveil::eligible(g)); }
  { auto g = f; g.isHuman = false;  CHECK(!MapUnveil::eligible(g)); }
  { auto g = f; g.isMonster = true; CHECK(!MapUnveil::eligible(g)); }
  { auto g = f; g.isDead = true;    CHECK(!MapUnveil::eligible(g)); }
  { auto g = f; g.hostile = true;   CHECK(!MapUnveil::eligible(g)); }
  CHECK(!MapUnveil::eligible(MapUnveil::Facts{}));    // not human
  }

// T14: zoom and pan of map documents (D-019)
static void testMapView() {
  auto eq = [](float a, float b) { return std::fabs(a - b) < 0.01f; };
  const MapView::RectF view{100, 50, 800, 600};
  float sx = 0, sy = 0, lx = 0, ly = 0;

  // zoom 1 is the identity: the whole map, as before T14
  MapView v;
  CHECK(!v.isZoomed());
  v.toScreen(view, 300, 200, sx, sy);
  CHECK(eq(sx, 300) && eq(sy, 200));
  const auto page = v.toScreen(view, view);
  CHECK(eq(page.x, 100) && eq(page.y, 50) && eq(page.w, 800) && eq(page.h, 600));
  // no panning at zoom 1: the map already fills the view
  v.panBy(view, 50, -30);
  CHECK(eq(v.cu, 0.5f) && eq(v.cv, 0.5f));

  // zooming around the pointer keeps the map point under it in place, both ways
  v.toLayout(view, 250, 500, lx, ly);
  v.zoomAt(view, 250, 500, 2.f);
  CHECK(v.isZoomed() && eq(v.zoom, 2.f));
  v.toScreen(view, lx, ly, sx, sy);
  CHECK(eq(sx, 250) && eq(sy, 500));
  float bx = 0, by = 0;
  v.toLayout(view, sx, sy, bx, by);
  CHECK(eq(bx, lx) && eq(by, ly));
  const auto zp = v.toScreen(view, view);
  CHECK(eq(zp.w, 1600) && eq(zp.h, 1200));

  // the zoomed map always covers the view: no empty space past its edges
  auto covers = [&](const MapView& m) {
    const auto r = m.toScreen(view, view);
    return r.x <= view.x + 0.01f && r.y <= view.y + 0.01f && r.x + r.w >= view.x + view.w - 0.01f &&
           r.y + r.h >= view.y + view.h - 0.01f;
  };
  CHECK(covers(v));
  v.panBy(view, 5000, 5000); // far to the bottom right: the top-left corner of the map is shown
  CHECK(covers(v) && eq(v.cu, 0.25f) && eq(v.cv, 0.25f));
  v.toScreen(view, 100, 50, sx, sy);
  CHECK(eq(sx, 100) && eq(sy, 50));
  v.panBy(view, -100000, -100000);
  CHECK(covers(v) && eq(v.cu, 0.75f) && eq(v.cv, 0.75f));
  // zooming at a corner of the view keeps that corner on the map edge
  v.reset();
  v.zoomAt(view, 100, 50, 3.f);
  CHECK(covers(v));
  v.toScreen(view, 100, 50, sx, sy);
  CHECK(eq(sx, 100) && eq(sy, 50));

  // limits 1..4; zooming out to 1 restores the whole map
  v.zoomAt(view, 500, 300, 100.f);
  CHECK(eq(v.zoom, MapView::MaxZoom) && covers(v));
  v.zoomAt(view, 500, 300, 0.1f);
  CHECK(eq(v.zoom, MapView::MinZoom) && eq(v.cu, 0.5f) && eq(v.cv, 0.5f));
  v.setCenter(2.f, 0.f, 1.f);
  CHECK(eq(v.zoom, 2.f) && eq(v.cu, 0.25f) && eq(v.cv, 0.75f));
  v.setCenter(std::nanf(""), 0.5f, 0.5f);
  CHECK(!v.isZoomed() && eq(v.cu, 0.5f));
  v.zoomAt(MapView::RectF{}, 0, 0, 2.f); // empty view: unchanged
  CHECK(!v.isZoomed());

  // wheel: 1.25 per notch of 120, proportional for trackpads
  CHECK(eq(MapView::wheelFactor(120), 1.25f) && eq(MapView::wheelFactor(-120), 0.8f));
  CHECK(eq(MapView::wheelFactor(240), 1.5625f) && eq(MapView::wheelFactor(0), 1.f));

  // pins: 60 % at zoom 1, growing with the square root of the zoom, at most 120 %
  CHECK(eq(MapView::pinScale(1.f), 0.6f));
  CHECK(eq(MapView::pinScale(2.f), 0.6f * std::sqrt(2.f)));
  CHECK(eq(MapView::pinScale(4.f), 1.2f) && eq(MapView::pinScale(10.f), 1.2f));
  CHECK(eq(MapView::pinScale(0.5f), 0.6f));
  CHECK(MapView::pinScale(1.5f) < MapView::pinScale(3.f));

  // label font scale (T15): the pin rule with its own base, in steps of 0.1 (one cached font per step)
  CHECK(eq(MapView::labelScale(1.f), 0.8f) && eq(MapView::labelScale(0.5f), 0.8f));
  CHECK(eq(MapView::labelScale(2.f), 1.1f) && eq(MapView::labelScale(4.f), 1.2f) && eq(MapView::labelScale(9.f), 1.2f));
  for(float z = 1.f; z <= 4.f; z += 0.05f) {
    const float l = MapView::labelScale(z);
    CHECK(eq(l * 10.f, std::round(l * 10.f)) && l <= MapView::LabelMax + 0.001f && l >= MapView::LabelBase - 0.001f);
    }

  // layout -> world through MapProjection after the zoom: the pointer picks the world point under it
  MapView z;
  const MapProjection::Rect pageR{100, 50, 800, 600};
  const MapProjection::Rect world{-28000, 50500, 123500, -93000};
  z.zoomAt(view, 500, 350, 4.f);
  z.toLayout(view, 500, 350, lx, ly);
  float wx = 0, wz = 0;
  CHECK(MapProjection::pageToWorld(pageR, world, lx, ly, wx, wz));
  CHECK(std::fabs(wx - 33750.f) < 2.f && std::fabs(wz - 4000.f) < 2.f);
  }

static void testMapPins() {
  MapPins pins;
  using T = MapPins::Type;

  CHECK(std::string(MapPins::typeId(T::Merchant)) == "merchant" && std::string(MapPins::typeId(T::Note)) == "note");
  T t = T::Note;
  CHECK(MapPins::typeFromId("danger", t) && t == T::Danger);
  CHECK(MapPins::typeFromId("loot", t) && t == T::Loot);
  CHECK(!MapPins::typeFromId("chest", t));

  const uint64_t r0 = pins.revision();
  CHECK(pins.add("NewWorld.ZEN", {1000.f, -2000.f, T::Merchant, "Bosper"}) == 0);
  CHECK(pins.add("newworld.zen", {5.f, 6.f, T::Quest, ""}) == 1);
  CHECK(pins.add("oldworld.zen", {7.f, 8.f, T::Danger, "Orks"}) == 0);
  CHECK(pins.revision() != r0);
  CHECK(pins.count("NEWWORLD.ZEN") == 2 && pins.count("oldworld.zen") == 1 && pins.count("addonworld.zen") == 0);
  CHECK(pins.add("", {0.f, 0.f, T::Note, ""}) == -1);
  CHECK(pins.add("newworld.zen", {NAN, 0.f, T::Note, ""}) == -1);
  CHECK(pins.setType("newworld.zen", 1, T::Teacher) && pins.pins("newworld.zen")[1].type == T::Teacher);
  CHECK(pins.setLabel("newworld.zen", 1, "Lehrer") && pins.pins("newworld.zen")[1].label == "Lehrer");
  CHECK(!pins.setType("newworld.zen", 2, T::Teacher) && !pins.remove("newworld.zen", 5));

  // the limit per world
  MapPins full;
  for(size_t i = 0; i < MapPins::MaxPerWorld; ++i)
    CHECK(full.add("newworld.zen", {float(i), 0.f, T::Note, ""}) == int(i));
  CHECK(full.isFull("newworld.zen") && full.add("newworld.zen", {1.f, 1.f, T::Note, ""}) == -1);
  CHECK(full.add("oldworld.zen", {1.f, 1.f, T::Note, ""}) == 0);
  CHECK(full.remove("newworld.zen", 0) && !full.isFull("newworld.zen") && full.pins("newworld.zen")[0].x == 1.f);

  // save / load round trip
  TestStream s;
  pins.save(s);
  MapPins     loaded;
  std::string err;
  CHECK(loaded.load(s, err) && err.empty());
  CHECK(loaded.count("newworld.zen") == 2 && loaded.count("oldworld.zen") == 1);
  CHECK(loaded.pins("newworld.zen")[0].x == 1000.f && loaded.pins("newworld.zen")[0].z == -2000.f);
  CHECK(loaded.pins("newworld.zen")[0].label == "Bosper" && loaded.pins("newworld.zen")[0].type == T::Merchant);
  CHECK(loaded.pins("newworld.zen")[1].type == T::Teacher && loaded.pins("oldworld.zen")[0].label == "Orks");

  // truncated entry: keeps what was read, reports the error
  TestStream cut;
  cut.buf = s.buf.substr(0, s.buf.size() - 3);
  MapPins partial;
  CHECK(!partial.load(cut, err) && !err.empty());
  CHECK(partial.count("newworld.zen") + partial.count("oldworld.zen") == 2);

  // unknown type values become notes
  TestStream odd;
  odd.write(uint32_t(1), std::string("newworld.zen"), uint32_t(1), 1.f, 2.f, uint8_t(42), std::string("x"));
  MapPins oddPins;
  CHECK(oddPins.load(odd, err) && oddPins.pins("newworld.zen")[0].type == T::Note);

  // removing keeps the order of the others
  CHECK(pins.remove("newworld.zen", 0) && pins.count("newworld.zen") == 1 && pins.pins("newworld.zen")[0].x == 5.f);

  // label editing
  std::string label;
  CHECK(MapPins::appendLabelChar(label, U'H') && MapPins::appendLabelChar(label, 0xE4) &&
        MapPins::appendLabelChar(label, U'n'));
  CHECK(label == "H\xC3\xA4n" && MapPins::labelLength(label) == 3);
  CHECK(MapPins::labelToCp1252(label) == "H\xE4n");
  CHECK(!MapPins::appendLabelChar(label, U'!') && !MapPins::appendLabelChar(label, U'\n') &&
        !MapPins::appendLabelChar(label, 0x20AC));
  MapPins::popLabelChar(label);
  MapPins::popLabelChar(label);
  CHECK(label == "H");
  MapPins::popLabelChar(label);
  MapPins::popLabelChar(label);
  CHECK(label.empty());
  for(int i = 0; i < 30; ++i)
    MapPins::appendLabelChar(label, U'\xDF');
  CHECK(MapPins::labelLength(label) == MapPins::MaxLabel);
  CHECK(MapPins::clampLabel(std::string(40, 'a')) == std::string(MapPins::MaxLabel, 'a'));
  CHECK(MapPins::clampLabel("a\nb\xFF" "c") == "abc");
  CHECK(MapPins::clampLabel("\xE2\x82\xAC") == "\xE2\x82\xAC");
  CHECK(MapPins::labelToCp1252("\xE2\x82\xAC" "1") == "?1");
  }

// T15: map zones (D-020): point in polygon, triangles, the generated table and the discovered-zones store
static void testMapZones() {
  using Pt = MapZones::Point;
  auto approx = [](float a, float b) { return std::fabs(a - b) <= 0.01f * std::max(1.f, std::fabs(b)); };

  // point in polygon: square, concave L shape, either orientation
  const Pt square[] = {{0, 0}, {10, 0}, {10, 10}, {0, 10}};
  CHECK(MapZones::contains(square, 5, 5) && MapZones::contains(square, 0.5f, 9.5f));
  CHECK(!MapZones::contains(square, -1, 5) && !MapZones::contains(square, 5, 11) &&
        !MapZones::contains(square, 15, 15));
  CHECK(!MapZones::contains(square, std::nanf(""), 5) && !MapZones::contains(square, 5, INFINITY));
  CHECK(!MapZones::contains(std::span<const Pt>(square, 2), 1, 1));
  const Pt ell[] = {{0, 0}, {10, 0}, {10, 4}, {4, 4}, {4, 10}, {0, 10}};
  CHECK(MapZones::contains(ell, 2, 8) && MapZones::contains(ell, 8, 2) && !MapZones::contains(ell, 8, 8));
  const Pt ellCw[] = {{0, 10}, {4, 10}, {4, 4}, {10, 4}, {10, 0}, {0, 0}};
  CHECK(MapZones::contains(ellCw, 2, 8) && !MapZones::contains(ellCw, 8, 8));
  CHECK(approx(MapZones::area(square), 100.f) && approx(MapZones::area(ell), 64.f) &&
        approx(MapZones::area(ellCw), 64.f));

  // triangles: n - 2 of them, covering the polygon's area, also for clockwise input
  auto trisArea = [](std::span<const Pt> poly, const std::vector<uint16_t>& t) {
    float a = 0;
    for(size_t i = 0; i + 2 < t.size(); i += 3) {
      const Pt tri[] = {poly[t[i]], poly[t[i + 1]], poly[t[i + 2]]};
      a += MapZones::area(tri);
      }
    return a;
  };
  const auto ts = MapZones::triangulate(square);
  CHECK(ts.size() == 6 && approx(trisArea(square, ts), 100.f));
  const auto te = MapZones::triangulate(ell);
  CHECK(te.size() == 12 && approx(trisArea(ell, te), 64.f));
  const auto tc = MapZones::triangulate(ellCw);
  CHECK(tc.size() == 12 && approx(trisArea(ellCw, tc), 64.f));
  CHECK(MapZones::triangulate(std::span<const Pt>(square, 2)).empty());

  // the generated table: 6-30 points, simple counter-clockwise outlines, unique ids, labels and places inside
  std::set<std::string> ids;
  size_t                newWorld = 0;
  for(auto& z : MapZones::all()) {
    CHECK(z.outline.size() >= 6 && z.outline.size() <= 30);
    CHECK(MapZones::isValidId(z.id) && !z.nameDe.empty() && !z.nameEn.empty());
    CHECK(ids.insert(std::string(z.world) + "/" + std::string(z.id)).second);
    CHECK(MapZones::key(z.world) == z.world);
    CHECK(MapZones::contains(z.outline, z.label.x, z.label.z));
    for(auto& pl : z.places)
      CHECK(MapZones::contains(z.outline, pl.pos.x, pl.pos.z) && !pl.nameDe.empty());
    const auto t = MapZones::triangulate(z.outline);
    CHECK(t.size() == 3 * (z.outline.size() - 2) && approx(trisArea(z.outline, t), MapZones::area(z.outline)));
    CHECK(MapZones::find(z.world, z.id) == &z);
    if(z.world == "newworld.zen")
      ++newWorld;
    }
  CHECK(newWorld >= 20);
  CHECK(MapZones::find("NewWorld.zen", "city_harbour") != nullptr && MapZones::find("newworld.zen", "nope") == nullptr);

  // discovery by position: Kardif's tavern lies in the harbour district, the sea outside every zone
  MapZones zones;
  CHECK(zones.discover("NewWorld.zen", 1345.f, -790.f) == 1);
  CHECK(zones.isDiscovered("newworld.zen", "city_harbour") && zones.count("NEWWORLD.ZEN") == 1);
  CHECK(zones.discover("newworld.zen", 1345.f, -790.f) == 0);
  CHECK(zones.discover("newworld.zen", -25000.f, 45000.f) == 0);
  MapZones other;
  other.discover("oldworld.zen", 1345.f, -790.f); // only zones of that world, whatever lies there
  CHECK(other.count("newworld.zen") == 0 && !other.isDiscovered("oldworld.zen", "city_harbour"));
  const uint64_t rev = zones.revision();
  CHECK(zones.discover("newworld.zen", "lighthouse") && !zones.discover("newworld.zen", "lighthouse"));
  CHECK(!zones.discover("newworld.zen", "Bad Id") && !zones.discover("newworld.zen", "") && !zones.discover("", "x"));
  CHECK(!zones.discover("newworld.zen", std::string(MapZones::MaxIdLength + 1, 'a')));
  CHECK(zones.revision() != rev);
  CHECK(zones.discovered("newworld.zen").size() == 2 && zones.discovered("newworld.zen")[1] == "lighthouse");
  CHECK(zones.discover("addonworld.zen", "pirates") && zones.count("addonworld.zen") == 1);

  // save / load round trip; unknown but valid ids are kept
  CHECK(zones.discover("newworld.zen", "from_a_later_table"));
  TestStream s;
  zones.save(s);
  MapZones    loaded;
  std::string err;
  CHECK(loaded.load(s, err) && err.empty());
  CHECK(loaded.discovered("newworld.zen") == zones.discovered("newworld.zen"));
  CHECK(loaded.isDiscovered("addonworld.zen", "pirates") && loaded.isDiscovered("newworld.zen", "from_a_later_table"));
  CHECK(loaded.count("oldworld.zen") == 0);

  // truncated entry: keeps what was read, reports the error
  TestStream cut;
  cut.buf = s.buf.substr(0, s.buf.size() - 2);
  MapZones partial;
  CHECK(!partial.load(cut, err) && !err.empty());
  CHECK(partial.count("newworld.zen") + partial.count("addonworld.zen") >= 2);
  TestStream empty;
  MapZones   none;
  CHECK(!none.load(empty, err) && none.count("newworld.zen") == 0);

  // invalid and duplicate ids are dropped, world names are keyed in lower case
  TestStream odd;
  odd.write(uint32_t(1), std::string("NewWorld.ZEN"), uint32_t(4), std::string("city_harbour"), std::string("Bad Id"),
            std::string("city_harbour"), std::string("tavern"));
  MapZones oddZones;
  CHECK(oddZones.load(odd, err) && oddZones.count("newworld.zen") == 2 &&
        oddZones.isDiscovered("newworld.zen", "tavern"));

  // at most MaxPerWorld per world
  MapZones full;
  for(size_t i = 0; i < MapZones::MaxPerWorld; ++i)
    CHECK(full.discover("newworld.zen", "z" + std::to_string(i)));
  CHECK(!full.discover("newworld.zen", "one_more") && full.count("newworld.zen") == MapZones::MaxPerWorld);
  full.clear();
  CHECK(full.count("newworld.zen") == 0);
  }

// T16: NPC tags on the map (D-021)
static void testMapNpcs() {
  using K = MapNpcs::Kind;

  // ids
  for(size_t i = 0; i < size_t(K::Count); ++i) {
    K k = K::Count;
    CHECK(MapNpcs::kindFromId(MapNpcs::kindId(K(i)), k) && k == K(i));
    }
  K unknown = K::Enemy;
  CHECK(!MapNpcs::kindFromId("boss", unknown) && unknown == K::Enemy);

  // merge: upgrades only, trader + trainer = both
  CHECK(MapNpcs::merge(K::Enemy, K::Friendly) == K::Friendly);
  CHECK(MapNpcs::merge(K::Friendly, K::Enemy) == K::Friendly);
  CHECK(MapNpcs::merge(K::Friendly, K::Trader) == K::Trader && MapNpcs::merge(K::Trader, K::Friendly) == K::Trader);
  CHECK(MapNpcs::merge(K::Trainer, K::Enemy) == K::Trainer && MapNpcs::merge(K::Friendly, K::Trainer) == K::Trainer);
  CHECK(MapNpcs::merge(K::Trader, K::Trainer) == K::TraderTrainer);
  CHECK(MapNpcs::merge(K::Trainer, K::Trader) == K::TraderTrainer);
  CHECK(MapNpcs::merge(K::TraderTrainer, K::Friendly) == K::TraderTrainer);
  CHECK(MapNpcs::merge(K::TraderTrainer, K::Enemy) == K::TraderTrainer);

  // classification of a dialog start
  CHECK(MapNpcs::classify({}) == K::Friendly);
  CHECK(MapNpcs::classify({true, false, false}) == K::Enemy);
  CHECK(MapNpcs::classify({false, true, false}) == K::Trader);
  CHECK(MapNpcs::classify({false, false, true}) == K::Trainer);
  CHECK(MapNpcs::classify({false, true, true}) == K::TraderTrainer);
  CHECK(MapNpcs::classify({true, true, false}) == K::Trader);

  // teaching infos by name (Gothic II naming), case-insensitive; other infos are not
  for(auto n : {"DIA_Harad_TEACH", "DIA_Addon_Cavalorn_WannaLearn", "DIA_Carl_Lernen", "DIA_MiltenOW_Lehren",
             "DIA_Dobar_beibringen", "DIA_Ruga_Train", "DIA_Bosper_TeachHunting", "dia_lee_canteach"})
    CHECK(MapNpcs::isTeachInfo(n));
  for(auto n : {"DIA_Harad_EXIT", "DIA_Bosper_Trade", "DIA_Harad_Lehrling", "DIA_Thorben_Hallo", ""})
    CHECK(!MapNpcs::isTeachInfo(n));

  // store: add, upgrade, no downgrade, per world, names in upper case
  MapNpcs  npcs;
  uint64_t rev = npcs.revision();
  CHECK(npcs.tag("NewWorld.zen", "Vlk_407_Hakon", K::Friendly));
  CHECK(npcs.revision() != rev);
  CHECK(npcs.find("newworld.zen", "VLK_407_HAKON") != nullptr &&
        npcs.tags("newworld.zen")[0].instance == "VLK_407_HAKON");
  rev = npcs.revision();
  CHECK(!npcs.tag("newworld.zen", "VLK_407_HAKON", K::Friendly) &&
        !npcs.tag("newworld.zen", "VLK_407_HAKON", K::Enemy));
  CHECK(npcs.revision() == rev && npcs.find("newworld.zen", "vlk_407_hakon")->kind == K::Friendly);
  CHECK(npcs.tag("newworld.zen", "VLK_407_HAKON", K::Trader) &&
        npcs.find("newworld.zen", "VLK_407_HAKON")->kind == K::Trader);
  CHECK(npcs.tag("newworld.zen", "VLK_407_HAKON", K::Trainer) &&
        npcs.find("newworld.zen", "VLK_407_HAKON")->kind == K::TraderTrainer);
  CHECK(npcs.tag("newworld.zen", "BDT_1013_BANDIT_L", K::Enemy) &&
        npcs.tag("newworld.zen", "BDT_1013_BANDIT_L", K::Friendly));
  CHECK(npcs.find("newworld.zen", "BDT_1013_BANDIT_L")->kind == K::Friendly);
  CHECK(npcs.tag("oldworld.zen", "VLK_407_HAKON", K::Enemy) &&
        npcs.find("oldworld.zen", "VLK_407_HAKON")->kind == K::Enemy);
  CHECK(npcs.count("newworld.zen") == 2 && npcs.count("oldworld.zen") == 1 && npcs.count("addonworld.zen") == 0);
  CHECK(npcs.find("addonworld.zen", "VLK_407_HAKON") == nullptr);

  // invalid names, worlds and kinds are refused
  CHECK(!npcs.tag("newworld.zen", "", K::Friendly) && !npcs.tag("newworld.zen", "BAD NAME", K::Friendly));
  CHECK(!npcs.tag("newworld.zen", std::string(MapNpcs::MaxName + 1, 'A'), K::Friendly));
  CHECK(npcs.tag("newworld.zen", std::string(MapNpcs::MaxName, 'A'), K::Friendly));
  CHECK(!npcs.tag("", "VLK_1", K::Friendly) && !npcs.tag("newworld.zen", "VLK_1", K::Count));
  CHECK(!MapNpcs::isValidName("VLK\xC4") && MapNpcs::isValidName("pc_hero"));

  // save / load round trip
  TestStream s;
  npcs.save(s);
  MapNpcs     loaded;
  std::string err;
  CHECK(loaded.load(s, err) && err.empty());
  CHECK(loaded.count("newworld.zen") == 3 && loaded.count("oldworld.zen") == 1);
  CHECK(loaded.find("newworld.zen", "VLK_407_HAKON")->kind == K::TraderTrainer);
  CHECK(loaded.find("oldworld.zen", "VLK_407_HAKON")->kind == K::Enemy);
  CHECK(loaded.tags("newworld.zen")[1].instance == "BDT_1013_BANDIT_L");

  // truncated entry: keeps what was read, reports the error; an empty entry loads nothing
  TestStream cut;
  cut.buf = s.buf.substr(0, s.buf.size() - 3);
  MapNpcs partial;
  CHECK(!partial.load(cut, err) && !err.empty());
  CHECK(partial.count("newworld.zen") + partial.count("oldworld.zen") >= 2);
  TestStream empty;
  MapNpcs    none;
  CHECK(!none.load(empty, err) && none.count("newworld.zen") == 0);
  // an old save has no entry: the store stays empty
  MapNpcs oldSave;
  CHECK(oldSave.count("newworld.zen") == 0 && oldSave.tags("newworld.zen").empty());

  // unknown kinds load as friendly, invalid names are dropped, duplicates merged, worlds in lower case
  TestStream odd;
  odd.write(uint32_t(1), std::string("NewWorld.ZEN"), uint32_t(5), std::string("VLK_1"), uint8_t(200),
            std::string("bad name"), uint8_t(1), std::string("vlk_2"), uint8_t(2), std::string("VLK_2"), uint8_t(3),
            std::string("VLK_3"), uint8_t(0));
  MapNpcs oddNpcs;
  CHECK(oddNpcs.load(odd, err) && oddNpcs.count("newworld.zen") == 3);
  CHECK(oddNpcs.find("newworld.zen", "VLK_1")->kind == K::Friendly);
  CHECK(oddNpcs.find("newworld.zen", "VLK_2")->kind == K::TraderTrainer);
  CHECK(oddNpcs.find("newworld.zen", "VLK_3")->kind == K::Enemy);

  // at most MaxPerWorld names per world; existing tags can still be upgraded
  MapNpcs full;
  for(size_t i = 0; i < MapNpcs::MaxPerWorld; ++i)
    CHECK(full.tag("newworld.zen", "NPC_" + std::to_string(i), K::Enemy));
  CHECK(!full.tag("newworld.zen", "ONE_MORE", K::Friendly) && full.count("newworld.zen") == MapNpcs::MaxPerWorld);
  CHECK(full.tag("newworld.zen", "NPC_0", K::Trader) && full.tag("oldworld.zen", "ONE_MORE", K::Friendly));
  full.clear();
  CHECK(full.count("newworld.zen") == 0 && full.count("oldworld.zen") == 0);
  }

// T17: quest NPCs on the map (D-023), names in quest texts; cp1252 bytes as in the game data
static void testMapQuestNpcs() {
  using namespace MapQuestNpcs;

  // whole words, case-insensitive
  CHECK(containsName("Hakon will mehr Geld.", "Hakon"));
  CHECK(containsName("Ich soll mit hakon reden", "Hakon"));
  CHECK(containsName("TALK TO LARES", "Lares"));
  CHECK(containsName("Lares", "Lares"));
  CHECK(!containsName("Laresto is far away", "Lares"));
  CHECK(!containsName("Talk to Ylares", "Lares"));
  CHECK(!containsName("Hakons Laden", "Hakon"));

  // punctuation, digits and line breaks are boundaries; an English possessive still names the NPC
  CHECK(containsName("Hakon, der H\xE4ndler", "Hakon"));
  CHECK(containsName("(Hakon)", "Hakon"));
  CHECK(containsName("Vatras' tablets", "Vatras"));
  CHECK(containsName("Bring it to Vatras's temple", "Vatras"));
  CHECK(containsName("2Hakon3", "Hakon"));
  CHECK(containsName("first line\nHakon", "Hakon"));

  // cp1252 umlauts and sharp s are letters and fold
  CHECK(containsName("Ich soll J\xF6rgen finden.", "J\xF6rgen"));
  CHECK(containsName("J\xD6RGEN wartet", "J\xF6rgen"));
  CHECK(!containsName("J\xF6rgens Boot", "J\xF6rgen"));
  CHECK(!containsName("\xC4hakon", "Hakon"));
  CHECK(!containsName("Hakon\xFC", "Hakon"));
  CHECK(containsName("Wo ist Gro\xDF?", "Gro\xDF"));
  CHECK(!containsName("Gro\337e Freude", "Gro\xDF"));

  // multi-word names match as a sequence, single words alone do not
  CHECK(containsName("Ich soll zu Lord Hagen gehen.", "Lord Hagen"));
  CHECK(containsName("LORD  HAGEN", "Lord Hagen"));
  CHECK(containsName("Lord\nHagen", "Lord Hagen"));
  CHECK(!containsName("Hagen ist ein Lord.", "Lord Hagen"));
  CHECK(!containsName("Lord Andre and Hagen", "Lord Hagen"));
  CHECK(!containsName("Ich soll zu Lord", "Lord Hagen"));
  CHECK(containsName("Lord Andre, Lord Hagen", "Lord Hagen"));

  // empty strings
  CHECK(!containsName("", "Hakon"));
  CHECK(!containsName("Hakon", ""));
  CHECK(!containsName("", ""));
  CHECK(!containsName("Hakon", "..."));

  // minimum length
  CHECK(!isMatchableName("Ole", 1) && !matches("Ole is here", "Ole", 1));
  CHECK(isMatchableName("Lee's", 1) && isMatchableName("Lord Hagen", 1));
  CHECK(isMatchableName("Hakon", 1) && isMatchableName("Hakon", 0));
  CHECK(!isMatchableName("", 1));

  // stop list, German and English, case-insensitive
  static constexpr std::string_view generic[] = {
      "Bauer",      "S\xF6ldner", "Wache",   "J\xE4ger", "Sch\xFCrfer", "Novize",   "Wirt",
      "H\xE4ndler", "B\xFCrger",  "Magier",  "Paladin",  "Schatten",    "Knecht",   "Lehrling",
      "Arbeiter",   "Sklave",     "Gardist", "Diener",   "Bandit",      "Pirat",    "W\344chter",
      "Farmer",     "Mercenary",  "Guard",   "Pirate",   "Hunter",      "Digger",   "Novice",
      "Trader",     "Citizen",    "Mage",    "Shadow",   "City Guard",  "Fire Mage"};
  for(auto g : generic)
    CHECK(isGenericName(g) && !isMatchableName(g, 1));
  CHECK(isGenericName("WACHE") && isGenericName("s\xD6ldner") && isGenericName("guard"));
  CHECK(!isGenericName("Hakon") && !isGenericName("Wachen") && !isGenericName("Guardian"));
  CHECK(!matches("Talk to the guard", "Guard", 1));

  // names several NPCs of the world share
  CHECK(!isMatchableName("Hakon", 2) && !matches("Hakon will mehr Geld.", "Hakon", 2));
  CHECK(matches("Hakon will mehr Geld.", "Hakon", 1));
  CHECK(!matches("Laresto", "Lares", 1));
  }

// T18: chests the hero touched (D-022)
static void testMapChests() {
  // visibility: locked or holding items
  CHECK(!MapChests::isVisible(false, 0) && MapChests::isVisible(true, 0) && MapChests::isVisible(false, 3) &&
        MapChests::isVisible(true, 3));

  // id choice: a unique vob name, else the rounded position
  CHECK(MapChests::makeId("CHEST_NW_1", 1.f, 2.f, 3.f, true) == "name:chest_nw_1");
  CHECK(MapChests::makeId("", 100.4f, -20.6f, 3.f, true) == "pos:100:-21:3");
  CHECK(MapChests::makeId("CHEST_NW_1", 1.f, 2.f, 3.f, false) == "pos:1:2:3");
  CHECK(MapChests::makeId(std::string(MapChests::MaxIdLength, 'a'), 5.f, 6.f, 7.f, true) == "pos:5:6:7");
  CHECK(MapChests::isValidId(MapChests::makeId("a", 0.f, 0.f, 0.f, true)));
  CHECK(MapChests::isValidId(MapChests::makeId("", -123456.f, 99999.f, -99999.f, false)));
  CHECK(!MapChests::isValidId("") && !MapChests::isValidId(std::string(MapChests::MaxIdLength + 1, 'a')) &&
        !MapChests::isValidId("bad\nid") && MapChests::isValidId(std::string(MapChests::MaxIdLength, 'a')));

  // touch: new once, idempotent, world keyed in lower case
  MapChests  chests;
  const auto r0 = chests.revision();
  CHECK(chests.touch("NewWorld.zen", "name:a", 10.f, 20.f));
  CHECK(chests.revision() != r0);
  const auto r1 = chests.revision();
  CHECK(!chests.touch("newworld.ZEN", "name:a", 99.f, 99.f) && chests.revision() == r1);
  CHECK(chests.count("newworld.zen") == 1 && chests.chests("newworld.zen")[0].x == 10.f);
  CHECK(chests.isTouched("NEWWORLD.ZEN", "name:a") && !chests.isTouched("newworld.zen", "name:b"));
  CHECK(chests.touch("addonworld.zen", "pos:1:2:3", -5.f, 7.f) && chests.count("addonworld.zen") == 1);
  CHECK(chests.count("oldworld.zen") == 0 && chests.chests("oldworld.zen").empty());
  CHECK(!chests.touch("", "name:a", 0.f, 0.f) && !chests.touch("newworld.zen", "", 0.f, 0.f) &&
        !chests.touch("newworld.zen", std::string(MapChests::MaxIdLength + 1, 'x'), 0.f, 0.f) &&
        !chests.touch("newworld.zen", "name:nan", std::nanf(""), 0.f) &&
        !chests.touch("newworld.zen", "name:inf", 0.f, INFINITY));

  // save / load round trip over several worlds
  TestStream  s;
  std::string err;
  chests.save(s);
  MapChests loaded;
  CHECK(loaded.load(s, err) && err.empty());
  CHECK(loaded.count("newworld.zen") == 1 && loaded.count("addonworld.zen") == 1);
  CHECK(loaded.chests("addonworld.zen")[0].id == "pos:1:2:3" && loaded.chests("addonworld.zen")[0].x == -5.f &&
        loaded.chests("addonworld.zen")[0].z == 7.f);

  // truncated entry: keeps what was read, reports the error
  TestStream cut;
  cut.buf = s.buf.substr(0, s.buf.size() - 2);
  MapChests partial;
  CHECK(!partial.load(cut, err) && !err.empty());
  CHECK(partial.count("newworld.zen") + partial.count("addonworld.zen") == 1);
  // an empty or missing entry: nothing, with the error
  TestStream empty;
  MapChests  none;
  CHECK(!none.load(empty, err) && none.count("newworld.zen") == 0);
  // an empty store round-trips
  TestStream es;
  MapChests().save(es);
  MapChests ep;
  CHECK(ep.load(es, err) && ep.count("newworld.zen") == 0);

  // invalid, duplicate and non-finite entries are dropped, world names are keyed in lower case
  TestStream odd;
  odd.write(uint32_t(1), std::string("NewWorld.ZEN"), uint32_t(5), std::string("name:a"), 1.f, 2.f, std::string(""),
            1.f, 2.f, std::string("name:a"), 3.f, 4.f, std::string("name:b"), std::nanf(""), 4.f, std::string("name:c"),
            5.f, 6.f);
  MapChests oddChests;
  CHECK(oddChests.load(odd, err) && oddChests.count("newworld.zen") == 2 &&
        oddChests.chests("newworld.zen")[0].x == 1.f && oddChests.isTouched("newworld.zen", "name:c"));

  // at most MaxPerWorld per world
  MapChests full;
  for(size_t i = 0; i < MapChests::MaxPerWorld; ++i)
    CHECK(full.touch("newworld.zen", "pos:" + std::to_string(i) + ":0:0", float(i), 0.f));
  CHECK(!full.touch("newworld.zen", "name:one_more", 0.f, 0.f) && full.count("newworld.zen") == MapChests::MaxPerWorld);
  CHECK(full.touch("addonworld.zen", "name:one_more", 0.f, 0.f));
  full.clear();
  CHECK(full.count("newworld.zen") == 0 && full.count("addonworld.zen") == 0);
  }

int main() {
  testSha1Base64();
  testEncode();
  testRoundTrip();
  testFragmentsAndControl();
  testErrors();
  testMessages();
  testCommandFields();
  testNavigate();
  testActions();
  testDataPatch();
  testImage();
  testManifest();
  testReleaseReview();
  testUtf8();
  testMapProjection();
  testMapView();
  testMapFocus();
  testMapPins();
  testMapZones();
  testMapNpcs();
  testMapQuestNpcs();
  testMapUnveil();
  testMapChests();
  failures += runMapStorageTests();
  failures += runHintTests();
  if(failures != 0) {
    std::fprintf(stderr, "%d check(s) failed\n", failures);
    return 1;
    }
  std::printf("debug-interface tests passed\n");
  return 0;
  }
