// Unit tests for the debug-interface building blocks (no game code). Build with
// -DOPENGOTHIC_DEBUG_INTERFACE_TESTS=ON and run with ctest.

#include "debuginterface/jsondom.h"

#include <cstdio>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "debuginterface/debugmanifest.h"
#include "debuginterface/debugprotocol.h"
#include "debuginterface/wscodec.h"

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
  CHECK(ac("open_document", R"({"item":"ItWr_Map_NewWorld"})"));
  CHECK(ac("dialog_skip", "null"));
  CHECK(ac("dialog_choose", R"({"index":2})") && act.index == 2);
  CHECK(!ac("dialog_choose", "{}"));
  CHECK(!ac("dance", "null") && err.find("Unknown action") != std::string::npos);
  CHECK(!ac("heal", "5"));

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
  CHECK(json.size() < 65535); // MSVC limit for concatenated string literals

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
  CHECK(states2.size() == 14);
  for(auto& [id, in] : states2)
    if(id == "close_inventory")
      CHECK(in.size() == 1 && in[0] == "inventory");

  const auto actions = DebugProtocol::actionIds(json);
  CHECK(actions.size() == 14);
  std::set<std::string> actionSet(actions.begin(), actions.end());
  for(auto id : {"marvin", "teleport_waypoint", "give_item", "set_time", "heal", "new_game", "load_save", "quick_save",
                 "open_inventory", "close_inventory", "open_map", "open_document", "dialog_skip", "dialog_choose"})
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
  for(auto id : {"smoke", "teleport-screenshot", "save-load-roundtrip"})
    CHECK(flows.count(id) == 1);

  CHECK(m["dataSchema"]["properties"].HasMember("player"));
  CHECK(m["dataSchema"]["properties"]["ui"]["properties"].HasMember("cursor"));
  auto& headless = m["dataSchema"]["properties"]["build"]["properties"]["headless"];
  CHECK(headless.IsObject() && isStr(headless["type"], "boolean") && headless["readOnly"].IsTrue());
  CHECK(m["dataSchema"]["properties"]["fog"]["properties"].HasMember("cells"));
  CHECK(m["dataSchema"]["properties"]["fog"]["properties"].HasMember("wholeMap"));
  for(auto& st : m["states"].GetArray())
    if(std::string(st["id"].GetString()) == "document")
      CHECK(st["params"]["properties"].HasMember("fog"));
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
  testUtf8();
  if(failures != 0) {
    std::fprintf(stderr, "%d check(s) failed\n", failures);
    return 1;
    }
  std::printf("debug-interface tests passed\n");
  return 0;
  }
