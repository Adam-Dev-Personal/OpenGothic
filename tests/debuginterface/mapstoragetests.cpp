// Unit tests of the map sidecar storage (L15-T2, D-024): container, binding, load rules, saving, the stores of
// the sidecar and the playthrough file. Works on synthetic save games in a temp dir; with OG_TEST_SAVE_DIR set it
// also loads every save_slot_<n>.sav of that dir (use a scratch copy, never a real save dir) and checks that the
// dir stays byte-identical.

#include "mapstoragetests.h"

#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES // miniz would #define crc32, which clashes with MapSidecar::crc32
#include <miniz.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <random>
#include <string>
#include <vector>

#include "game/maphints.h"
#include "game/mapopeneditems.h"
#include "game/mappins.h"
#include "game/mapsidecar.h"
#include "game/mapstorage.h"
#include "game/mapwaypoint.h"

namespace fs = std::filesystem;

namespace {
int failures = 0;
}

#define CHECK(cond)                                                                                                    \
  do {                                                                                                                 \
    if(!(cond)) {                                                                                                      \
      std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond);                                   \
      ++failures;                                                                                                      \
      }                                                                                                                \
    } while(false)

// --- helpers ---

// SHA-256 (FIPS 180-4), for the byte-identical checks
static std::string sha256Hex(std::string_view data) {
  static const uint32_t k[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01,
    0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc,
    0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
    0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08,
    0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
    0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
  uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
  auto     rotr = [](uint32_t x, uint32_t n) { return (x >> n) | (x << (32 - n)); };

  std::string msg(data);
  const uint64_t bits = uint64_t(data.size()) * 8;
  msg.push_back(char(0x80));
  while(msg.size() % 64 != 56)
    msg.push_back(char(0));
  for(int i = 7; i >= 0; --i)
    msg.push_back(char(uint8_t(bits >> (i * 8))));

  for(size_t chunk = 0; chunk < msg.size(); chunk += 64) {
    uint32_t w[64];
    for(size_t i = 0; i < 16; ++i) {
      const auto* p = reinterpret_cast<const uint8_t*>(msg.data() + chunk + i * 4);
      w[i]          = (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
      }
    for(size_t i = 16; i < 64; ++i) {
      const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
      const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
      w[i]              = w[i - 16] + s0 + w[i - 7] + s1;
      }
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
    for(size_t i = 0; i < 64; ++i) {
      const uint32_t s1  = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
      const uint32_t ch  = (e & f) ^ (~e & g);
      const uint32_t t1  = hh + s1 + ch + k[i] + w[i];
      const uint32_t s0  = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
      const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
      const uint32_t t2  = s0 + maj;
      hh = g;
      g  = f;
      f  = e;
      e  = d + t1;
      d  = c;
      c  = b;
      b  = a;
      a  = t1 + t2;
      }
    h[0] += a;
    h[1] += b;
    h[2] += c;
    h[3] += d;
    h[4] += e;
    h[5] += f;
    h[6] += g;
    h[7] += hh;
    }
  static const char digits[] = "0123456789abcdef";
  std::string       ret;
  for(auto v : h)
    for(int i = 7; i >= 0; --i)
      ret.push_back(digits[(v >> (i * 4)) & 0xF]);
  return ret;
  }

static bool writeBytes(const fs::path& path, std::string_view data) {
  std::FILE* f = std::fopen(path.string().c_str(), "wb");
  if(f == nullptr)
    return false;
  const bool ok = std::fwrite(data.data(), 1, data.size(), f) == data.size();
  return std::fclose(f) == 0 && ok;
  }

static std::string readBytes(const fs::path& path) {
  std::string ret;
  MapStorage::readFile(path.string(), ret);
  return ret;
  }

// file name -> sha256 of every file in dir
static std::map<std::string, std::string> snapshot(const fs::path& dir) {
  std::map<std::string, std::string> ret;
  for(auto& e : fs::directory_iterator(dir))
    if(e.is_regular_file())
      ret[e.path().filename().string()] = sha256Hex(readBytes(e.path()));
  return ret;
  }

static fs::path tempDir(const char* name) {
  std::random_device rd;
  auto dir = fs::temp_directory_path() / ("og-mapstorage-" + std::string(name) + "-" + std::to_string(rd()));
  fs::remove_all(dir);
  fs::create_directories(dir);
  return dir;
  }

struct SaveSpec {
  std::string              name     = "Test";
  std::string              world    = "newworld.zen";
  uint64_t                 playTime = 1000;
  int32_t                  year = 126, mon = 11, mday = 20, hour = 12, min = 0;
  std::vector<std::string> worlds = {"newworld"};
  std::string              pins; // game/mappins payload, empty: no entry
  std::string              fog;  // game/mapfog payload, empty: no entry
  };

// the "header" entry of a save game (SaveGameHeader::save, version 48)
static std::string headerBytes(const SaveSpec& s) {
  MapBytes b;
  b.writeRaw(std::string_view("OpenGothic/Save\0", 16));
  b.write(uint16_t(48), s.name, s.world);
  const int32_t tm[9] = {0, s.min, s.hour, s.mday, s.mon, s.year, 0, 0, 0};
  for(auto v : tm)
    b.write(v);
  b.write(int64_t(0), s.playTime, uint8_t(1), uint16_t(s.worlds.size()));
  for(auto& w : s.worlds)
    b.write(w);
  return b.take();
  }

static bool writeSave(const fs::path& path, const SaveSpec& s) {
  std::vector<std::pair<std::string, std::string>> entries = {
    {"header", headerBytes(s)},
    {"game/session", "session data"}};
  if(!s.fog.empty())
    entries.push_back({"game/mapfog", s.fog});
  if(!s.pins.empty())
    entries.push_back({"game/mappins", s.pins});

  mz_zip_archive zip = {};
  if(!mz_zip_writer_init_heap(&zip, 0, 0))
    return false;
  bool ok = true;
  for(auto& [n, d] : entries)
    ok = ok && mz_zip_writer_add_mem(&zip, n.c_str(), d.data(), d.size(), mz_uint(MZ_DEFAULT_LEVEL));
  void*  buf  = nullptr;
  size_t size = 0;
  ok          = ok && mz_zip_writer_finalize_heap_archive(&zip, &buf, &size);
  std::string data;
  if(ok)
    data.assign(static_cast<const char*>(buf), size);
  if(buf != nullptr)
    mz_free(buf);
  mz_zip_writer_end(&zip);
  return ok && writeBytes(path, data);
  }

static std::string pinsPayload(std::initializer_list<std::pair<const char*, const char*>> list) {
  MapPins pins;
  float   x = 100;
  for(auto& [world, label] : list) {
    MapPins::Pin p;
    p.x     = x;
    p.z     = -x;
    p.type  = MapPins::Type::Note;
    p.label = label;
    pins.add(world, p);
    x += 100;
    }
  MapBytes b;
  pins.save(b);
  return b.take();
  }

// the labels of the pins of one world in a game/mappins payload
static std::vector<std::string> pinLabels(const std::string& payload, std::string_view world) {
  MapPins     pins;
  MapBytes    in(payload);
  std::string err;
  pins.load(in, err);
  std::vector<std::string> ret;
  for(auto& p : pins.pins(world))
    ret.push_back(p.label);
  return ret;
  }

static std::string waypointPayload(std::string_view world, float x, float z, std::string_view label) {
  MapWaypoint w;
  w.set(world, x, z, label);
  MapBytes b;
  w.save(b);
  return b.take();
  }

// a save as GameSession::saveSlot does it: tmp .sav, then commitSave
static bool saveLike(const fs::path& dir, const char* slot, const SaveSpec& s, MapStorage::Playthrough& pt,
                     std::vector<MapSidecar::Section> sections = {}, std::string waypoint = {},
                     std::vector<MapSidecar::Section> keep = {}) {
  const auto path = (dir / slot).string();
  if(!writeSave(path + ".tmp", s))
    return false;
  MapStorage::SaveRequest req;
  req.savPath  = path;
  req.tmpPath  = path + ".tmp";
  req.writer   = "test build";
  req.sections = std::move(sections);
  req.keep     = std::move(keep);
  req.pins     = s.pins;
  req.waypoint = waypoint.empty() ? waypointPayload("", 0, 0, "") : waypoint;
  pt.dir       = MapStorage::dirOf(path);
  std::string log;
  return MapStorage::commitSave(req, pt, log);
  }

static std::string slotPath(const fs::path& dir, const char* slot) {
  return (dir / slot).string();
  }

// --- container ---

static void testContainer() {
  using S = MapSidecar::Section;
  const std::vector<S> secs = {
    S{"bind", 1, 0, std::string("abc\0def", 7)},
    S{"fog", 1, MapSidecar::KeepIfUnknown, std::string(300, 'x')},
    S{"empty", 2, MapSidecar::KeepIfUnknown, ""}};
  const auto bytes = MapSidecar::encode(secs);
  auto       f     = MapSidecar::decode(bytes);
  CHECK(f.status == MapSidecar::Status::Ok && f.minor == MapSidecar::Minor && f.dropped == 0);
  CHECK(f.sections.size() == 3);
  for(size_t i = 0; i < secs.size() && i < f.sections.size(); ++i)
    CHECK(f.sections[i].id == secs[i].id && f.sections[i].version == secs[i].version &&
          f.sections[i].flags == secs[i].flags && f.sections[i].payload == secs[i].payload);
  CHECK(MapSidecar::find(f, "fog") != nullptr && MapSidecar::find(f, "pins") == nullptr);
  CHECK(MapSidecar::encode(f.sections) == bytes);

  // empty, garbage, truncated header
  CHECK(MapSidecar::decode("").status == MapSidecar::Status::Unreadable);
  CHECK(MapSidecar::decode("PK\3\4 not a sidecar at all").status == MapSidecar::Status::Unreadable);
  CHECK(MapSidecar::decode(bytes.substr(0, 20)).status == MapSidecar::Status::Unreadable);
  CHECK(MapSidecar::decode(MapSidecar::encode({})).status == MapSidecar::Status::Ok);

  // every single damaged byte: never a crash, and nothing damaged comes back as valid
  size_t unreadable = 0, dropped = 0;
  for(size_t i = 0; i < bytes.size(); ++i) {
    std::string bad = bytes;
    bad[i]          = char(bad[i] ^ 0x5A);
    auto d          = MapSidecar::decode(bad);
    if(d.status != MapSidecar::Status::Ok) {
      CHECK(d.status == MapSidecar::Status::Unreadable || d.status == MapSidecar::Status::NewerMajor);
      ++unreadable;
      continue;
      }
    bool allKnown = true;
    for(auto& s : d.sections) {
      bool match = false;
      for(auto& o : secs)
        match = match || (s.id == o.id && s.version == o.version && s.flags == o.flags && s.payload == o.payload);
      allKnown = allKnown && match;
      }
    CHECK(allKnown);
    CHECK(d.sections.size() < secs.size() && d.dropped > 0);
    ++dropped;
    }
  CHECK(unreadable > 0 && dropped > 0 && unreadable + dropped == bytes.size());

  // truncated at every length: never a crash
  for(size_t n = 0; n < bytes.size(); ++n) {
    auto d = MapSidecar::decode(bytes.substr(0, n));
    CHECK(d.status == MapSidecar::Status::Unreadable || d.sections.size() < secs.size());
    }

  // newer major: not parsed; newer minor: parsed, extra header flags ignored
  std::string newer = bytes;
  newer[8]          = char(MapSidecar::Major + 1);
  newer[9]          = 0;
  {
  // fix the header CRC
  const auto crc = MapSidecar::crc32(std::string_view(newer).substr(0, 20));
  std::memcpy(newer.data() + 20, &crc, 4);
  }
  CHECK(MapSidecar::decode(newer).status == MapSidecar::Status::NewerMajor);
  std::string minor = bytes;
  minor[10]         = 7;
  {
  const auto crc = MapSidecar::crc32(std::string_view(minor).substr(0, 20));
  std::memcpy(minor.data() + 20, &crc, 4);
  }
  auto fm = MapSidecar::decode(minor);
  CHECK(fm.status == MapSidecar::Status::Ok && fm.minor == 7 && fm.sections.size() == 3);

  // FNV-1a-64 reference values
  CHECK(MapSidecar::fnv1a64("") == 14695981039346656037ull);
  CHECK(MapSidecar::fnv1a64("a") == 0xaf63dc4c8601ec8cull);
  CHECK(MapSidecar::crc32("123456789") == 0xCBF43926u);
  CHECK(sha256Hex("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  CHECK(sha256Hex("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
  }

// --- header, fingerprint, binding ---

static void testBinding() {
  SaveSpec s;
  s.worlds = {"newworld", "oldworld"};
  MapStorage::SaveInfo info;
  CHECK(MapStorage::parseHeader(headerBytes(s), info));
  CHECK(info.version == 48 && info.name == "Test" && info.world == "newworld.zen" && info.playTime == 1000);
  CHECK(info.worlds == s.worlds && info.pcTime[5] == 126 && info.pcTime[2] == 12);
  CHECK(!MapStorage::parseHeader("garbage", info) && !MapStorage::parseHeader("", info));
  CHECK(!MapStorage::parseHeader(headerBytes(s).substr(0, 40), info));

  // the pins digest does not depend on the order of the worlds or the case of their names
  MapBytes a, b;
  a.write(uint32_t(2), std::string("NewWorld.zen"), uint32_t(1), 1.f, 2.f, uint8_t(5), std::string("x"),
          std::string("oldworld.zen"), uint32_t(1), 3.f, 4.f, uint8_t(5), std::string("y"));
  b.write(uint32_t(3), std::string("oldworld.zen"), uint32_t(1), 3.f, 4.f, uint8_t(5), std::string("y"),
          std::string("empty.zen"), uint32_t(0), std::string("newworld.zen"), uint32_t(1), 1.f, 2.f, uint8_t(5),
          std::string("x"));
  CHECK(MapStorage::pinsDigest(a.bytes()) == MapStorage::pinsDigest(b.bytes()));
  CHECK(MapStorage::pinsDigest(a.bytes()) != MapStorage::pinsDigest(pinsPayload({{"newworld.zen", "x"}})));
  CHECK(MapStorage::pinsDigest("") == MapStorage::pinsDigest(MapBytes().bytes()));

  // bind round trip, newer minor appends fields
  MapStorage::Bind bind;
  bind.fingerprint         = 0x1122334455667788ull;
  bind.playTime            = 4242;
  bind.name                = "Name";
  bind.world               = "newworld.zen";
  bind.worlds              = {"newworld", "addonworld"};
  bind.writer              = "OpenGothic fork 1.0.6";
  bind.unixTime            = 99;
  bind.slot                = "save_slot_3.sav";
  bind.playthroughId       = "0123456789abcdef";
  bind.playthroughRevision = 7;
  bind.pinsDigest          = 5;
  MapStorage::Bind back;
  CHECK(MapStorage::decodeBind(MapStorage::encodeBind(bind), back));
  CHECK(back.fingerprint == bind.fingerprint && back.playTime == 4242 && back.worlds == bind.worlds &&
        back.slot == bind.slot && back.playthroughId == bind.playthroughId && back.playthroughRevision == 7 &&
        back.pinsDigest == 5 && back.writer == bind.writer);
  CHECK(MapStorage::decodeBind(MapStorage::encodeBind(bind) + "future fields", back));
  CHECK(!MapStorage::decodeBind(MapStorage::encodeBind(bind).substr(0, 30), back));

  // load state table
  MapStorage::SaveInfo sav;
  sav.readable    = true;
  sav.parsed      = true;
  sav.fingerprint = 10;
  sav.playTime    = 500;
  sav.worlds      = {"newworld", "oldworld"};
  MapSidecar::File ok;
  ok.status = MapSidecar::Status::Ok;
  MapStorage::Bind bd;
  bd.fingerprint = 10;
  bd.playTime    = 400;
  bd.worlds      = {"newworld"};
  using St       = MapStorage::SidecarState;
  MapSidecar::File missing;
  missing.status = MapSidecar::Status::Missing;
  MapSidecar::File newer;
  newer.status = MapSidecar::Status::NewerMajor;
  CHECK(MapStorage::decideState(sav, missing, nullptr) == St::None);
  CHECK(MapStorage::decideState(sav, ok, &bd) == St::Bound);
  CHECK(MapStorage::decideState(sav, ok, nullptr) == St::Unreadable);
  CHECK(MapStorage::decideState(sav, newer, &bd) == St::Unreadable);
  bd.fingerprint = 11;
  CHECK(MapStorage::decideState(sav, ok, &bd) == St::StaleAdoptable); // later in the same game
  bd.playTime = 600;
  CHECK(MapStorage::decideState(sav, ok, &bd) == St::StaleForeign); // the save is older than the sidecar
  bd.playTime = 400;
  bd.worlds   = {"oldworld"};
  CHECK(MapStorage::decideState(sav, ok, &bd) == St::StaleForeign); // other world history
  bd.worlds   = {"newworld", "oldworld", "addonworld"};
  CHECK(MapStorage::decideState(sav, ok, &bd) == St::StaleForeign);
  sav.parsed = false;
  bd.worlds  = {"newworld"};
  CHECK(MapStorage::decideState(sav, ok, &bd) == St::StaleForeign);
  CHECK(std::string(MapStorage::stateId(St::StaleAdoptable)) == "stale-adoptable");

  // paths
  CHECK(MapStorage::sidecarPath("save_slot_3.sav") == "save_slot_3.ogmap");
  CHECK(MapStorage::sidecarPath("dir/save_slot_0.sav") == "dir/save_slot_0.ogmap");
  CHECK(MapStorage::dirOf("save_slot_3.sav").empty() && MapStorage::dirOf("a/b/save_slot_3.sav") == "a/b/");
  CHECK(MapStorage::fileNameOf("a/b/save_slot_3.sav") == "save_slot_3.sav");
  CHECK(MapStorage::playthroughPath("a/", "legacy") == "a/playthrough_legacy.ogmap");
  const auto id = MapStorage::newPlaythroughId();
  CHECK(id.size() == 16 && MapStorage::isValidPlaythroughId(id) && id != MapStorage::newPlaythroughId());
  CHECK(MapStorage::isValidPlaythroughId("legacy") && !MapStorage::isValidPlaythroughId("") &&
        !MapStorage::isValidPlaythroughId("../x") && !MapStorage::isValidPlaythroughId("ABC") &&
        !MapStorage::isValidPlaythroughId(std::string(33, 'a')));
  }

// --- load rules ---

static void testLoadRules() {
  const auto dir = tempDir("load");
  using PS       = MapStorage::PinSource;
  using St       = MapStorage::SidecarState;

  // old saves only: the legacy seed is the save with pins and the highest playtime, never a union
  SaveSpec early;
  early.playTime = 100;
  early.pins     = pinsPayload({{"newworld.zen", "early"}});
  SaveSpec late;
  late.playTime = 900;
  late.pins     = pinsPayload({{"newworld.zen", "late"}, {"oldworld.zen", "late old"}});
  SaveSpec nopins;
  nopins.playTime = 5000; // highest playtime but no pins entry: not a seed
  SaveSpec loaded;
  loaded.playTime = 300;
  loaded.pins     = pinsPayload({{"newworld.zen", "loaded"}});
  CHECK(writeSave(dir / "save_slot_1.sav", early));
  CHECK(writeSave(dir / "save_slot_2.sav", late));
  CHECK(writeSave(dir / "save_slot_3.sav", nopins));
  CHECK(writeSave(dir / "save_slot_4.sav", loaded));
  CHECK(writeBytes(dir / "save_slot_x.sav", "not a slot name"));
  CHECK(writeBytes(dir / "save_slot_5.sav", "damaged zip"));
  const auto seedSha = sha256Hex(readBytes(dir / "save_slot_2.sav"));

  {
  const auto before = snapshot(dir);
  auto       plan   = MapStorage::planLoad(slotPath(dir, "save_slot_4.sav"));
  CHECK(plan.state == St::None && plan.playthrough.id == "legacy");
  CHECK(plan.pinSource == PS::LegacySeed && plan.seedSlot == "save_slot_2.sav" && plan.hasPins);
  CHECK(pinLabels(plan.pins, "newworld.zen") == std::vector<std::string>{"late"});
  CHECK(pinLabels(plan.pins, "oldworld.zen") == std::vector<std::string>{"late old"});
  CHECK(plan.apply.empty() && !plan.hasWaypoint);
  CHECK(plan.log.find("sidecar=none") != std::string::npos && plan.log.find("playthrough=legacy") != std::string::npos &&
        plan.log.find("pins=legacy seed from save_slot_2.sav") != std::string::npos);
  // a load-only session leaves the saves dir byte-identical: same file list, same sha256 of every file
  CHECK(snapshot(dir) == before);
  // a damaged or missing save loads without a crash
  auto bad = MapStorage::planLoad(slotPath(dir, "save_slot_5.sav"));
  CHECK(bad.pinSource == PS::LegacySeed && bad.seedSlot == "save_slot_2.sav");
  auto gone = MapStorage::planLoad(slotPath(dir, "save_slot_9.sav"));
  CHECK(gone.state == St::None);
  CHECK(snapshot(dir) == before);
  }

  // playtime tie: the newer pcTime wins
  {
  const auto d2 = tempDir("tie");
  SaveSpec   a  = late, b = late;
  a.pins        = pinsPayload({{"newworld.zen", "a"}});
  b.pins        = pinsPayload({{"newworld.zen", "b"}});
  b.hour        = 13;
  CHECK(writeSave(d2 / "save_slot_7.sav", b));
  CHECK(writeSave(d2 / "save_slot_8.sav", a));
  auto plan = MapStorage::planLoad(slotPath(d2, "save_slot_8.sav"));
  CHECK(plan.seedSlot == "save_slot_7.sav" && pinLabels(plan.pins, "newworld.zen") == std::vector<std::string>{"b"});
  fs::remove_all(d2);
  }

  // the first save writes the legacy playthrough file; then all old saves take their pins from it
  MapStorage::Playthrough pt;
  {
  auto plan = MapStorage::planLoad(slotPath(dir, "save_slot_4.sav"));
  pt        = plan.playthrough;
  SaveSpec next = loaded;
  next.playTime = 350;
  next.pins     = plan.pins; // the seeded pins are what the session holds
  CHECK(saveLike(dir, "save_slot_4.sav", next, pt));
  CHECK(pt.revision == 1 && fs::exists(dir / "playthrough_legacy.ogmap") && fs::exists(dir / "save_slot_4.ogmap"));
  CHECK(!fs::exists(dir / "save_slot_4.sav.tmp") && !fs::exists(dir / "save_slot_4.ogmap.tmp"));
  CHECK(!fs::exists(dir / "playthrough_legacy.ogmap.tmp"));

  auto again = MapStorage::planLoad(slotPath(dir, "save_slot_4.sav"));
  CHECK(again.state == St::Bound && again.playthrough.id == "legacy" && again.pinSource == PS::PlaythroughFile &&
        again.playthrough.revision == 1);
  CHECK(pinLabels(again.pins, "newworld.zen") == std::vector<std::string>{"late"});
  auto old = MapStorage::planLoad(slotPath(dir, "save_slot_1.sav"));
  CHECK(old.state == St::None && old.pinSource == PS::PlaythroughFile);
  CHECK(pinLabels(old.pins, "newworld.zen") == std::vector<std::string>{"late"});
  }

  // the source .sav of the migration is never written
  CHECK(sha256Hex(readBytes(dir / "save_slot_2.sav")) == seedSha && !fs::exists(dir / "save_slot_2.ogmap"));

  // pins shared: a change (written at once, as GameSession::flushMapShared does) shows in every save
  {
  auto plan = MapStorage::planLoad(slotPath(dir, "save_slot_1.sav"));
  auto p2   = plan.playthrough;
  std::string err;
  CHECK(MapStorage::writePlaythrough(p2, pinsPayload({{"newworld.zen", "shared"}}),
                                     waypointPayload("NewWorld.zen", 5, 6, "go"), "test build", err));
  CHECK(p2.revision == 2);
  auto other = MapStorage::planLoad(slotPath(dir, "save_slot_4.sav"));
  CHECK(pinLabels(other.pins, "newworld.zen") == std::vector<std::string>{"shared"});
  CHECK(other.hasWaypoint);
  MapWaypoint w;
  MapBytes    in(other.waypoint);
  CHECK(w.load(in, err) && w.has() && w.get()->world == "newworld.zen" && w.get()->label == "go");
  }

  // a missing playthrough file: the pins of the loaded save (zip seed)
  {
  fs::remove(dir / "playthrough_legacy.ogmap");
  auto plan = MapStorage::planLoad(slotPath(dir, "save_slot_4.sav"));
  CHECK(plan.state == St::Bound && plan.pinSource == PS::ZipSeed);
  CHECK(pinLabels(plan.pins, "newworld.zen") == std::vector<std::string>{"late"});
  }

  // a damaged playthrough file: zip seed, renamed to .damaged on the next write, never lost
  {
  CHECK(writeBytes(dir / "playthrough_legacy.ogmap", "OGMAP garbage"));
  auto plan = MapStorage::planLoad(slotPath(dir, "save_slot_4.sav"));
  CHECK(plan.pinSource == PS::ZipSeed && plan.playthrough.damaged);
  CHECK(plan.log.find("damaged") != std::string::npos);
  auto        p = plan.playthrough;
  std::string err;
  CHECK(MapStorage::writePlaythrough(p, plan.pins, waypointPayload("", 0, 0, ""), "test build", err));
  CHECK(readBytes(dir / "playthrough_legacy.ogmap.damaged") == "OGMAP garbage");
  auto after = MapStorage::planLoad(slotPath(dir, "save_slot_4.sav"));
  CHECK(after.pinSource == PS::PlaythroughFile && !after.playthrough.damaged);
  }

  // a playthrough file of a newer major: read-only, never overwritten
  {
  std::string newer = MapSidecar::encode({});
  newer[8]          = char(MapSidecar::Major + 1);
  const auto crc    = MapSidecar::crc32(std::string_view(newer).substr(0, 20));
  std::memcpy(newer.data() + 20, &crc, 4);
  CHECK(writeBytes(dir / "playthrough_legacy.ogmap", newer));
  auto plan = MapStorage::planLoad(slotPath(dir, "save_slot_4.sav"));
  CHECK(plan.playthrough.readOnly && plan.pinSource == PS::ZipSeed);
  auto        p = plan.playthrough;
  std::string err;
  CHECK(!MapStorage::writePlaythrough(p, plan.pins, "", "test build", err) && !err.empty());
  CHECK(readBytes(dir / "playthrough_legacy.ogmap") == newer);
  fs::remove(dir / "playthrough_legacy.ogmap");
  }

  // an older build saved over the slot later in the same game: adopt; its pins win if they changed
  {
  MapStorage::Playthrough p3;
  p3.id = MapStorage::newPlaythroughId();
  SaveSpec mine;
  mine.playTime = 1000;
  mine.pins     = pinsPayload({{"newworld.zen", "mine"}});
  CHECK(saveLike(dir, "save_slot_6.sav", mine, p3,
                 {MapSidecar::Section{"mapitems", 1, MapSidecar::KeepIfUnknown, [] {
                                        MapOpenedItems o;
                                        o.add("ItWr_Map_NewWorld");
                                        MapBytes b;
                                        o.save(b);
                                        return b.take();
                                        }()},
                  MapSidecar::Section{"fog", 1, MapSidecar::KeepIfUnknown, "sidecar fog"}}));
  // same pins, later playtime, written by 1.0.5 (no sidecar update)
  SaveSpec theirs = mine;
  theirs.playTime = 1500;
  theirs.fog      = "zip fog";
  CHECK(writeSave(dir / "save_slot_6.sav", theirs));
  auto plan = MapStorage::planLoad(slotPath(dir, "save_slot_6.sav"));
  CHECK(plan.state == St::StaleAdoptable && plan.playthrough.id == p3.id);
  CHECK(plan.pinSource == PS::PlaythroughFile);
  CHECK(plan.apply.count("mapitems") == 1);
  CHECK(plan.apply.count("fog") == 0); // the newer writer's zip entry wins
  // 1.0.5 changed the pins
  theirs.pins = pinsPayload({{"newworld.zen", "changed by 1.0.5"}});
  CHECK(writeSave(dir / "save_slot_6.sav", theirs));
  auto changed = MapStorage::planLoad(slotPath(dir, "save_slot_6.sav"));
  CHECK(changed.pinSource == PS::AdoptedStale &&
        pinLabels(changed.pins, "newworld.zen") == std::vector<std::string>{"changed by 1.0.5"});
  CHECK(changed.log.find("pins=adopted stale") != std::string::npos);

  // another game in the slot (rollback to 1.0.5, new game, saved there): foreign, the sidecar is not used
  SaveSpec foreign;
  foreign.name     = "Other";
  foreign.playTime = 50;
  foreign.pins     = pinsPayload({{"newworld.zen", "foreign"}});
  CHECK(writeSave(dir / "save_slot_6.sav", foreign));
  auto f = MapStorage::planLoad(slotPath(dir, "save_slot_6.sav"));
  CHECK(f.state == St::StaleForeign && f.apply.empty() && f.playthrough.id == "legacy");
  // saving over it keeps the foreign sidecar as .stale
  const auto oldSide = readBytes(dir / "save_slot_6.ogmap");
  auto       p4      = f.playthrough;
  CHECK(saveLike(dir, "save_slot_6.sav", foreign, p4));
  CHECK(readBytes(dir / "save_slot_6.ogmap.stale") == oldSide);
  CHECK(MapStorage::planLoad(slotPath(dir, "save_slot_6.sav")).state == St::Bound);
  }

  // a damaged sidecar: the .sav entries alone, never a crash
  {
  CHECK(writeBytes(dir / "save_slot_1.ogmap", "OGMAP damaged sidecar"));
  auto plan = MapStorage::planLoad(slotPath(dir, "save_slot_1.sav"));
  CHECK(plan.state == St::Unreadable && plan.apply.empty());
  fs::remove(dir / "save_slot_1.ogmap");
  }

  // unknown sections: kept on load, written back on save; unknown without the flag are dropped
  {
  MapStorage::Playthrough p5;
  p5.id = MapStorage::newPlaythroughId();
  SaveSpec s;
  s.pins = pinsPayload({{"newworld.zen", "u"}});
  CHECK(saveLike(dir, "save_slot_10.sav", s, p5, {MapSidecar::Section{"fog", 1, MapSidecar::KeepIfUnknown, "f"}}, {},
                 {MapSidecar::Section{"future", 3, MapSidecar::KeepIfUnknown, "keep me"},
                  MapSidecar::Section{"fog", 2, MapSidecar::KeepIfUnknown, "fog v2"}}));
  auto plan = MapStorage::planLoad(slotPath(dir, "save_slot_10.sav"));
  CHECK(plan.state == St::Bound && plan.apply.count("fog") == 1 && plan.apply["fog"] == "f");
  bool future = false, fogV2 = false;
  for(auto& k : plan.keep) {
    future = future || (k.id == "future" && k.version == 3 && k.payload == "keep me");
    fogV2  = fogV2 || (k.id == "fog" && k.version == 2);
    }
  CHECK(future && !fogV2); // a known id is written by this build, its newer version is not kept twice
  // a newer section version of a known id is not applied but kept
  auto side = MapSidecar::decode(readBytes(dir / "save_slot_10.ogmap"));
  for(auto& sec : side.sections)
    if(sec.id == "fog")
      sec.version = 2;
  side.sections.push_back({"temp", 1, 0, "drop me"});
  CHECK(writeBytes(dir / "save_slot_10.ogmap", MapSidecar::encode(side.sections)));
  auto p2 = MapStorage::planLoad(slotPath(dir, "save_slot_10.sav"));
  CHECK(p2.state == St::Bound && p2.apply.count("fog") == 0);
  bool keptFog = false, keptTemp = false;
  for(auto& k : p2.keep) {
    keptFog  = keptFog || (k.id == "fog" && k.version == 2);
    keptTemp = keptTemp || k.id == "temp";
    }
  CHECK(keptFog && !keptTemp);
  }

  // new game: a new playthrough, nothing written until the first change or save
  {
  const auto before = snapshot(dir);
  auto       plan   = MapStorage::planNewGame(MapStorage::dirOf(slotPath(dir, "x")));
  CHECK(plan.pinSource == PS::Empty && !plan.hasPins && MapStorage::isValidPlaythroughId(plan.playthrough.id) &&
        plan.playthrough.id != "legacy" && plan.playthrough.revision == 0);
  CHECK(snapshot(dir) == before);
  // two saves of the new game share pins, an old save does not see them
  SaveSpec s;
  s.pins = pinsPayload({{"newworld.zen", "new game"}});
  auto pt2 = plan.playthrough;
  CHECK(saveLike(dir, "save_slot_11.sav", s, pt2));
  s.playTime = 2000;
  CHECK(saveLike(dir, "save_slot_12.sav", s, pt2));
  CHECK(pt2.revision == 2);
  auto l11 = MapStorage::planLoad(slotPath(dir, "save_slot_11.sav"));
  auto l12 = MapStorage::planLoad(slotPath(dir, "save_slot_12.sav"));
  CHECK(l11.playthrough.id == plan.playthrough.id && l12.playthrough.id == plan.playthrough.id);
  CHECK(l11.pinSource == PS::PlaythroughFile && l11.pins == l12.pins);
  auto l2 = MapStorage::planLoad(slotPath(dir, "save_slot_2.sav"));
  CHECK(l2.playthrough.id == "legacy");
  CHECK(pinLabels(l2.pins, "newworld.zen") != std::vector<std::string>{"new game"});
  }

  fs::remove_all(dir);
  }

// --- atomic save ---

static void testAtomicSave() {
  const auto dir = tempDir("atomic");
  SaveSpec   s;
  s.pins = pinsPayload({{"newworld.zen", "v1"}});
  MapStorage::Playthrough pt;
  pt.id = MapStorage::newPlaythroughId();
  CHECK(saveLike(dir, "save_slot_1.sav", s, pt));
  const auto savV1  = readBytes(dir / "save_slot_1.sav");
  const auto sideV1 = readBytes(dir / "save_slot_1.ogmap");

  // the new save cannot be read back (write failed half-way): the old slot stays as it was
  CHECK(writeBytes(dir / "save_slot_1.sav.tmp", "PK truncated"));
  MapStorage::SaveRequest req;
  req.savPath = slotPath(dir, "save_slot_1.sav");
  req.tmpPath = req.savPath + ".tmp";
  req.writer  = "test build";
  std::string log;
  CHECK(!MapStorage::commitSave(req, pt, log) && log.find("unchanged") != std::string::npos);
  CHECK(readBytes(dir / "save_slot_1.sav") == savV1 && readBytes(dir / "save_slot_1.ogmap") == sideV1);
  CHECK(!fs::exists(dir / "save_slot_1.sav.tmp") && pt.revision == 1);

  // a leftover .tmp (crash before the rename) is ignored by the load and replaced by the next save
  CHECK(writeBytes(dir / "save_slot_1.sav.tmp", "leftover"));
  CHECK(writeBytes(dir / "save_slot_1.ogmap.tmp", "leftover"));
  auto plan = MapStorage::planLoad(req.savPath);
  CHECK(plan.state == MapStorage::SidecarState::Bound);
  s.playTime = 2000;
  s.pins     = pinsPayload({{"newworld.zen", "v2"}});
  CHECK(saveLike(dir, "save_slot_1.sav", s, pt));
  CHECK(readBytes(dir / "save_slot_1.sav") != savV1 && !fs::exists(dir / "save_slot_1.sav.tmp") &&
        !fs::exists(dir / "save_slot_1.ogmap.tmp"));
  CHECK(!fs::exists(dir / "save_slot_1.ogmap.stale")); // its own sidecar is replaced, not kept as stale
  auto p2 = MapStorage::planLoad(req.savPath);
  CHECK(p2.state == MapStorage::SidecarState::Bound && pinLabels(p2.pins, "newworld.zen") == std::vector<std::string>{"v2"});

  // crash between the two renames: the new .sav with the old sidecar is adopted (same game, later)
  const auto sideV2 = readBytes(dir / "save_slot_1.ogmap");
  s.playTime        = 3000;
  CHECK(saveLike(dir, "save_slot_1.sav", s, pt));
  CHECK(writeBytes(dir / "save_slot_1.ogmap", sideV2));
  CHECK(MapStorage::planLoad(req.savPath).state == MapStorage::SidecarState::StaleAdoptable);

  // an orphan sidecar (its .sav deleted) is ignored and does not break the legacy seed
  CHECK(writeBytes(dir / "save_slot_9.ogmap", sideV1));
  CHECK(MapStorage::planLoad(slotPath(dir, "save_slot_9.sav")).state != MapStorage::SidecarState::Bound);

  // writeFileAtomic replaces whole files only
  std::string err;
  CHECK(MapStorage::writeFileAtomic((dir / "f.bin").string(), "one", err) && readBytes(dir / "f.bin") == "one");
  CHECK(MapStorage::writeFileAtomic((dir / "f.bin").string(), "two!", err) && readBytes(dir / "f.bin") == "two!");
  CHECK(!fs::exists(dir / "f.bin.tmp"));
  CHECK(!MapStorage::writeFileAtomic((dir / "no-dir" / "f.bin").string(), "x", err) && !err.empty());

  fs::remove_all(dir);
  }

// --- stores ---

static void testStores() {
  std::string err;

  // waypoint: one optional entry
  MapWaypoint w;
  const auto  r0 = w.revision();
  CHECK(!w.has() && !w.clear());
  CHECK(w.set("NewWorld.ZEN", 1.5f, -2.f, "Schmied") && w.has() && w.revision() != r0);
  CHECK(w.get()->world == "newworld.zen" && w.get()->x == 1.5f && w.get()->label == "Schmied");
  CHECK(w.set("oldworld.zen", 3.f, 4.f) && w.get()->world == "oldworld.zen" && w.get()->label.empty());
  CHECK(!w.set("", 0.f, 0.f) && !w.set("w", std::nanf(""), 0.f) && !w.set("w", 0.f, INFINITY));
  CHECK(w.get()->world == "oldworld.zen");
  MapBytes wb;
  w.save(wb);
  MapWaypoint w2;
  MapBytes    win(wb.bytes());
  CHECK(w2.load(win, err) && w2.get()->x == 3.f && w2.get()->z == 4.f);
  CHECK(w.clear() && !w.has());
  MapBytes eb;
  w.save(eb);
  CHECK(eb.bytes().size() == 1);
  MapBytes ein(eb.bytes());
  CHECK(w2.load(ein, err) && !w2.has());
  MapBytes cut(wb.bytes().substr(0, 5));
  CHECK(!w2.load(cut, err) && !w2.has());

  // opened map items: upper case, monotonic set
  MapOpenedItems o;
  CHECK(o.add("ItWr_Map_NewWorld_City") && !o.add("ITWR_MAP_NEWWORLD_CITY") && o.count() == 1);
  CHECK(o.contains("itwr_map_newworld_city") && !o.contains("ITWR_MAP_OLDWORLD"));
  CHECK(!o.add("") && !o.add("bad name") && !o.add(std::string(MapOpenedItems::MaxNameSize + 1, 'A')));
  CHECK(o.add("ItWr_Map_OldWorld") && o.items()[1] == "ITWR_MAP_OLDWORLD");
  MapBytes ob;
  o.save(ob);
  MapOpenedItems o2;
  MapBytes       oin(ob.bytes());
  CHECK(o2.load(oin, err) && o2.items() == o.items());
  MapBytes ocut(ob.bytes().substr(0, ob.bytes().size() - 3));
  CHECK(!o2.load(ocut, err) && o2.count() == 1);
  for(int i = 0; i < 300; ++i)
    o.add("ITEM_" + std::to_string(i));
  CHECK(o.count() == MapOpenedItems::MaxItems);

  // hints: ids upper case, normalised targets, monotonic
  CHECK(MapHints::normalizeTarget("zone:city_harbour") == "zone:city_harbour");
  CHECK(MapHints::normalizeTarget("zone:City Harbour").empty());
  CHECK(MapHints::normalizeTarget("npc:vlk_407_hakon") == "npc:VLK_407_HAKON");
  CHECK(MapHints::normalizeTarget("monster:troll@nw_troll_01") == "monster:TROLL@NW_TROLL_01");
  CHECK(MapHints::normalizeTarget("monster:troll").empty() && MapHints::normalizeTarget("monster:@wp").empty());
  CHECK(MapHints::normalizeTarget("item:ItMi_Gold") == "item:ITMI_GOLD");
  CHECK(MapHints::normalizeTarget("wp:nw_city_merchant_path_36") == "wp:NW_CITY_MERCHANT_PATH_36");
  CHECK(MapHints::normalizeTarget("chest:x").empty() && MapHints::normalizeTarget("").empty() &&
        MapHints::normalizeTarget("npc:").empty());
  MapHints h;
  CHECK(h.unlock("hint_lobart_farm", "zone:farm_lobart", "NewWorld.zen", 1000));
  CHECK(!h.unlock("HINT_LOBART_FARM", "zone:farm_lobart", "newworld.zen", 2000) && h.count() == 1);
  CHECK(!h.unlock("bad id!", "zone:farm_lobart", "newworld.zen", 0) && !h.unlock("H2", "nope", "newworld.zen", 0));
  CHECK(h.unlock("H2", "npc:vlk_407_hakon", "newworld.zen", 3000));
  CHECK(h.find("hint_lobart_farm") != nullptr && h.find("HINT_LOBART_FARM")->world == "newworld.zen" &&
        h.find("H2")->target == "npc:VLK_407_HAKON");
  CHECK(h.markSeen("h2") && (h.find("H2")->flags & MapHints::FlagSeen) != 0 && !h.markSeen("H3"));
  MapBytes hb;
  h.save(hb);
  MapHints h2;
  MapBytes hin(hb.bytes());
  CHECK(h2.load(hin, err) && h2.count() == 2 && h2.hints()[1].unlocked == 3000 &&
        (h2.hints()[1].flags & MapHints::FlagSeen) != 0);
  // newer builds' target kinds survive a load / save round trip
  MapBytes fut;
  fut.write(uint32_t(1), std::string("H9"), std::string("door:abc"), std::string("newworld.zen"), int64_t(5), uint8_t(0));
  MapHints h3;
  MapBytes fin(fut.bytes());
  CHECK(h3.load(fin, err) && h3.count() == 1 && h3.hints()[0].target == "door:abc");
  MapBytes hcut(hb.bytes().substr(0, hb.bytes().size() - 1));
  CHECK(!h2.load(hcut, err) && h2.count() == 1);
  }

// --- the real saves of a scratch dir (optional) ---

static void testScratchSaves() {
  const char* env = std::getenv("OG_TEST_SAVE_DIR");
  if(env == nullptr || *env == 0)
    return;
  const fs::path dir(env);
  const auto     before = snapshot(dir);
  size_t         loaded = 0;
  for(auto& e : fs::directory_iterator(dir)) {
    const auto n = e.path().filename().string();
    if(n.rfind("save_slot_", 0) != 0 || e.path().extension() != ".sav")
      continue;
    auto info = MapStorage::readSave(e.path().string());
    CHECK(info.readable && info.parsed);
    auto plan = MapStorage::planLoad(e.path().string());
    std::printf("%s\n", plan.log.c_str());
    ++loaded;
    }
  CHECK(loaded > 0);
  CHECK(snapshot(dir) == before);
  std::printf("scratch saves: %zu loaded, dir unchanged: %s\n", loaded, snapshot(dir) == before ? "yes" : "no");
  }

int runMapStorageTests() {
  testContainer();
  testBinding();
  testLoadRules();
  testAtomicSave();
  testStores();
  testScratchSaves();
  return failures;
  }
