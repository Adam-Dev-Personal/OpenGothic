// Unit tests of the map sidecar storage (L15-T2, D-024): container, binding, load rules, saving, the stores of
// the sidecar and the playthrough file. Works on synthetic save games in a temp dir; with OG_TEST_SAVE_DIR set it
// also loads every save_slot_<n>.sav of that dir (use a scratch copy, never a real save dir) and checks that the
// dir stays byte-identical.

#include "mapstoragetests.h"

#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES // miniz would #define crc32, which clashes with MapSidecar::crc32
#include <miniz.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <set>
#include <map>
#include <random>
#include <string>
#include <vector>

#include "game/maphints.h"
#include "game/mapopeneditems.h"
#include "game/mappins.h"
#include "game/mapsidecar.h"
#include "game/mapstorage.h"
#include "game/maptrackedquest.h"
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
  int32_t                  year = 0, mon = 0, mday = 0, hour = 0, min = 0; // local pcTime, now by default
  std::vector<std::string> worlds = {"newworld"};
  std::string              pins; // game/mappins payload, empty: no entry
  std::string              fog;  // game/mapfog payload, empty: no entry

  SaveSpec() {
    const std::time_t now = std::time(nullptr);
    const std::tm*    t   = std::localtime(&now);
    year = t->tm_year;
    mon  = t->tm_mon;
    mday = t->tm_mday;
    hour = t->tm_hour;
    min  = t->tm_min;
    }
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

static bool writeSave(const fs::path& path, const SaveSpec& s, mz_uint level = mz_uint(MZ_DEFAULT_LEVEL)) {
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
    ok = ok && mz_zip_writer_add_mem(&zip, n.c_str(), d.data(), d.size(), level);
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
                     std::vector<MapSidecar::Section> keep = {}, std::string* warning = nullptr) {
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
  return MapStorage::commitSave(req, pt, log, warning);
  }

// labels of a world as a set (order-free checks of merged pins)
static std::set<std::string> labelSet(const std::string& payload, std::string_view world) {
  auto v = pinLabels(payload, world);
  return std::set<std::string>(v.begin(), v.end());
  }

// the section ids of a sidecar file, in order
static std::vector<std::string> sectionIds(const fs::path& path) {
  std::vector<std::string> ret;
  for(auto& s : MapSidecar::decode(readBytes(path)).sections)
    ret.push_back(s.id);
  return ret;
  }

static bool uniqueIds(const std::vector<std::string>& ids) {
  return std::set<std::string>(ids.begin(), ids.end()).size() == ids.size();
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
  s.year = 126;
  s.hour = 12;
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
  // stricter adopt: the save must be written after the sidecar (local pcTime against its unix time, a day of slack)
  sav.parsed  = true;
  bd.unixTime = uint64_t(std::time(nullptr));
  sav.pcTime[5] = 100; // 2000-01-01
  sav.pcTime[3] = 1;
  CHECK(MapStorage::decideState(sav, ok, &bd) == St::StaleForeign);
  {
  const std::time_t now = std::time(nullptr);
  const std::tm     t   = *std::localtime(&now);
  const int32_t     tm[9] = {t.tm_sec, t.tm_min, t.tm_hour, t.tm_mday, t.tm_mon, t.tm_year, 0, 0, 0};
  std::memcpy(sav.pcTime, tm, sizeof(tm));
  }
  CHECK(MapStorage::decideState(sav, ok, &bd) == St::StaleAdoptable);
  sav.pcTime[5] -= 1; // a year before the sidecar: an old .sav put back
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
  a.hour        = 12;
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

  // the legacy playthrough file lost while saves use it: the union of all old and legacy-bound saves, with the
  // original pins of slot 4 from its legacypins section (saved over once from the legacy seed)
  {
  fs::remove(dir / "playthrough_legacy.ogmap");
  auto plan = MapStorage::planLoad(slotPath(dir, "save_slot_4.sav"));
  CHECK(plan.state == St::Bound && plan.pinSource == PS::LegacyUnion && plan.seedCount == 3);
  CHECK(labelSet(plan.pins, "newworld.zen") == (std::set<std::string>{"late", "early", "loaded"}));
  CHECK(labelSet(plan.pins, "oldworld.zen") == (std::set<std::string>{"late old"}));
  CHECK(plan.log.find("pins=legacy union of 3 saves") != std::string::npos);
  // an old save sees the same
  auto old = MapStorage::planLoad(slotPath(dir, "save_slot_1.sav"));
  CHECK(old.state == St::None && old.pinSource == PS::LegacyUnion &&
        labelSet(old.pins, "newworld.zen") == labelSet(plan.pins, "newworld.zen"));
  }

  // a damaged playthrough file: the union as well, renamed to .damaged on the next write, never lost
  {
  CHECK(writeBytes(dir / "playthrough_legacy.ogmap", "OGMAP garbage"));
  auto plan = MapStorage::planLoad(slotPath(dir, "save_slot_4.sav"));
  CHECK(plan.pinSource == PS::LegacyUnion && plan.playthrough.damaged);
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
  CHECK(plan.playthrough.readOnly && plan.pinSource == PS::LegacyUnion);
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
  theirs.pins = pinsPayload({{"newworld.zen", "mine"}, {"newworld.zen", "changed by 1.0.5"}});
  CHECK(writeSave(dir / "save_slot_6.sav", theirs));
  const auto fileBefore = readBytes(dir / ("playthrough_" + p3.id + ".ogmap"));
  auto       changed    = MapStorage::planLoad(slotPath(dir, "save_slot_6.sav"));
  // never replaced: the union of the shared set and the save's pins, the file kept as .bak on the first write
  CHECK(changed.pinSource == PS::AdoptedStale && changed.playthrough.backup &&
        labelSet(changed.pins, "newworld.zen") == (std::set<std::string>{"mine", "changed by 1.0.5"}));
  CHECK(changed.log.find("pins=adopted stale") != std::string::npos && changed.log.find(".bak") != std::string::npos);
  CHECK(!fs::exists(dir / ("playthrough_" + p3.id + ".ogmap.bak"))); // a load never writes
  {
  auto        pa = changed.playthrough;
  std::string err;
  CHECK(MapStorage::writePlaythrough(pa, changed.pins, "", "test build", err));
  CHECK(readBytes(dir / ("playthrough_" + p3.id + ".ogmap.bak")) == fileBefore && !pa.backup);
  CHECK(MapStorage::writePlaythrough(pa, changed.pins, "", "test build", err));
  CHECK(!fs::exists(dir / ("playthrough_" + p3.id + ".ogmap.bak.2"))); // once, not on every write
  }
  // a .sav put back from before the sidecar (older pcTime) is not adopted
  SaveSpec restored = theirs;
  restored.year -= 1;
  CHECK(writeSave(dir / "save_slot_6.sav", restored));
  CHECK(MapStorage::planLoad(slotPath(dir, "save_slot_6.sav")).state == St::StaleForeign);

  // another game in the slot (rollback to 1.0.5, new game, saved there): foreign, the sidecar is not used
  SaveSpec foreign;
  foreign.name     = "Other";
  foreign.playTime = 50;
  foreign.pins     = pinsPayload({{"newworld.zen", "foreign"}});
  CHECK(writeSave(dir / "save_slot_6.sav", foreign));
  auto f = MapStorage::planLoad(slotPath(dir, "save_slot_6.sav"));
  // never mapped to legacy: the save's own pins under a new playthrough id
  CHECK(f.state == St::StaleForeign && f.apply.empty() && f.playthrough.id != "legacy" &&
        f.playthrough.id != p3.id && MapStorage::isValidPlaythroughId(f.playthrough.id));
  CHECK(f.pinSource == PS::ZipSeed && pinLabels(f.pins, "newworld.zen") == std::vector<std::string>{"foreign"});
  CHECK(f.log.find("(new playthrough)") != std::string::npos);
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
  CHECK(plan.state == St::Unreadable && plan.apply.empty() && plan.playthrough.id != "legacy");
  CHECK(plan.pinSource == PS::ZipSeed && pinLabels(plan.pins, "newworld.zen") == std::vector<std::string>{"early"});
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
    fogV2  = fogV2 || (k.id == "fog~v2" && k.version == 2 && k.payload == "fog v2");
    }
  // a newer version of a known id survives under its own id, next to the version this build writes
  CHECK(future && fogV2);
  CHECK(uniqueIds(sectionIds(dir / "save_slot_10.ogmap")));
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
    keptFog  = keptFog || (k.id == "fog~v2" && k.version == 2);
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

    // waypoint reached (D111 #7): 15 m = 1500 units, x/z only, own world only
  {
    MapWaypoint r;
    CHECK(!r.isReached("newworld.zen", 0.f, 0.f)); // none set
    CHECK(r.set("NewWorld.ZEN", 1000.f, 2000.f, "x"));
    CHECK(MapWaypoint::ReachedRadius == 1500.f);
    CHECK(r.isReached("newworld.zen", 1000.f, 2000.f));
    CHECK(r.isReached("NEWWORLD.ZEN", 2500.f, 2000.f));  // exactly the radius
    CHECK(r.isReached("newworld.zen", 1000.f, 500.f));   // exactly, z
    CHECK(r.isReached("newworld.zen", 2499.f, 2000.f));  // just inside
    CHECK(!r.isReached("newworld.zen", 2501.f, 2000.f)); // just outside
    CHECK(!r.isReached("newworld.zen", 2200.f, 3200.f)); // diagonal, 1612 away
    CHECK(r.isReached("newworld.zen", 2000.f, 2900.f));  // diagonal, 1030 away
    CHECK(!r.isReached("oldworld.zen", 1000.f, 2000.f)); // other world, never
    CHECK(!r.isReached("", 1000.f, 2000.f));
    CHECK(!r.isReached("newworld.zen", std::nanf(""), 0.f));
    CHECK(r.isReached("newworld.zen", 1000.f, 2000.f, 0.f) && !r.isReached("newworld.zen", 1001.f, 2000.f, 0.f));
    // set replaces the old one
    CHECK(r.set("oldworld.zen", -500.f, 0.f));
    CHECK(r.get()->world == "oldworld.zen" && !r.isReached("newworld.zen", 1000.f, 2000.f));
    CHECK(r.isReached("oldworld.zen", -500.f, 0.f));
    CHECK(r.clear() && !r.isReached("oldworld.zen", -500.f, 0.f));
    }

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

  // tracked quest (L25-T1): raw cp1252 name, one at most, empty = none
  MapTrackedQuest q;
  CHECK(q.name().empty() && q.set("") && q.revision() == 0);
  CHECK(q.set("The T\xFCrm Keeper") && q.revision() == 1 && q.set("The T\xFCrm Keeper") && q.revision() == 1);
  CHECK(!q.set(std::string(MapTrackedQuest::MaxNameSize + 1, 'A')) && q.name() == "The T\xFCrm Keeper");
  MapBytes qb;
  q.save(qb);
  MapTrackedQuest q2;
  MapBytes        qin(qb.bytes());
  CHECK(q2.set("other") && q2.load(qin, err) && q2.name() == q.name());
  MapBytes qcut(qb.bytes().substr(0, qb.bytes().size() - 3));
  CHECK(!q2.load(qcut, err) && q2.name().empty());
  CHECK(q.set("") && q.name().empty() && q.revision() == 2);
  MapBytes qe;
  q.save(qe);
  MapBytes qein(qe.bytes());
  CHECK(q2.set("other") && q2.load(qein, err) && q2.name().empty());

  // or a note topic (L32-T1): one of both, and never taken for a quest of the same name
  using Kind = MapTrackedQuest::Kind;
  MapTrackedQuest n;
  CHECK(n.set("Glimmer Traders") && n.kind() == Kind::Quest && n.name(Kind::Note).empty());
  MapBytes nq;
  n.save(nq);
  CHECK(n.set("Glimmer Traders", Kind::Note) && n.revision() == 2);
  CHECK(n.name(Kind::Note) == "Glimmer Traders" && n.name(Kind::Quest).empty());
  MapBytes nb;
  n.save(nb);
  CHECK(nb.bytes() == nq.bytes() + '\x01'); // a quest is stored as before
  MapBytes nin(nb.bytes()), nqin(nq.bytes());
  CHECK(q2.load(nin, err) && q2.kind() == Kind::Note && q2.name() == "Glimmer Traders");
  CHECK(q2.load(nqin, err) && q2.kind() == Kind::Quest && q2.name() == "Glimmer Traders");
  MapBytes nbad(nq.bytes() + '\x02');
  CHECK(!q2.load(nbad, err) && q2.name().empty() && q2.kind() == Kind::Quest);
  CHECK(n.set("", Kind::Note) && n.kind() == Kind::Quest && n.name().empty());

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

// --- review fixes of PR #25 ---

static void testReviewFixes() {
  using PS = MapStorage::PinSource;
  using St = MapStorage::SidecarState;
  std::string err;

  // pin union: all of a, then what b adds; same world in any case, same pin once; damaged input: what was read
  {
  const auto a = pinsPayload({{"newworld.zen", "a1"}, {"newworld.zen", "a2"}});
  MapBytes   b;
  b.write(uint32_t(2), std::string("NewWorld.zen"), uint32_t(2), 100.f, -100.f, uint8_t(MapPins::Type::Note),
          std::string("a1"), 7.f, 8.f, uint8_t(MapPins::Type::Note), std::string("b1"), std::string("oldworld.zen"),
          uint32_t(1), 1.f, 2.f, uint8_t(MapPins::Type::Note), std::string("o1"));
  const auto m = MapStorage::mergePins(a, b.bytes());
  CHECK(pinLabels(m, "newworld.zen") == (std::vector<std::string>{"a1", "a2", "b1"}));
  CHECK(pinLabels(m, "oldworld.zen") == std::vector<std::string>{"o1"});
  CHECK(MapStorage::mergePins(a, a) == MapStorage::mergePins(a, ""));
  CHECK(MapStorage::pinsDigest(MapStorage::mergePins("", a)) == MapStorage::pinsDigest(a));
  CHECK(pinLabels(MapStorage::mergePins(a, b.bytes().substr(0, 40)), "newworld.zen") ==
        (std::vector<std::string>{"a1", "a2"}));
  CHECK(MapStorage::pinsDigest(MapStorage::mergePins("", "")) == MapStorage::pinsDigest(""));
  }

  // files: missing vs. unreadable, sync, generations
  {
  const auto dir = tempDir("files");
  std::string out;
  CHECK(MapStorage::readFileEx((dir / "none").string(), out) == MapStorage::ReadResult::Missing);
  fs::create_directories(dir / "adir");
  CHECK(MapStorage::readFileEx((dir / "adir").string(), out) == MapStorage::ReadResult::Error);
  CHECK(writeBytes(dir / "f", "data") && MapStorage::syncFile((dir / "f").string()));
  CHECK(!MapStorage::syncFile((dir / "none").string()));
  CHECK(MapStorage::syncDir(MapStorage::dirOf((dir / "f").string())));
  // .stale / .damaged / .bak: up to 3 generations, the newest without a number
  for(int i = 1; i <= 4; ++i) {
    CHECK(writeBytes(dir / "s.ogmap", "gen" + std::to_string(i)));
    CHECK(MapStorage::keepAside((dir / "s.ogmap").string(), ".stale", i % 2 == 0, err));
    }
  CHECK(readBytes(dir / "s.ogmap.stale") == "gen4" && readBytes(dir / "s.ogmap.stale.2") == "gen3" &&
        readBytes(dir / "s.ogmap.stale.3") == "gen2" && !fs::exists(dir / "s.ogmap.stale.4"));
  CHECK(fs::exists(dir / "s.ogmap")); // copy=true for gen4 keeps the file
  // rotation: path.1 (newest) .. path.3
  for(int i = 1; i <= 4; ++i) {
    CHECK(writeBytes(dir / "p.ogmap", "rev" + std::to_string(i)));
    CHECK(MapStorage::rotateGenerations((dir / "p.ogmap").string(), err));
    }
  CHECK(readBytes(dir / "p.ogmap.1") == "rev4" && readBytes(dir / "p.ogmap.2") == "rev3" &&
        readBytes(dir / "p.ogmap.3") == "rev2" && !fs::exists(dir / "p.ogmap.4") && readBytes(dir / "p.ogmap") == "rev4");
  CHECK(MapStorage::rotateGenerations((dir / "nothing.ogmap").string(), err) && !fs::exists(dir / "nothing.ogmap.1"));
  fs::remove_all(dir);
  }

  // playthrough generations: rotated on the first write of a session, then at most every 10 minutes
  {
  const auto dir = tempDir("rotate");
  MapStorage::Playthrough pt;
  pt.dir        = MapStorage::dirOf((dir / "x").string());
  pt.id         = "abc";
  const auto pf = dir / "playthrough_abc.ogmap";
  CHECK(MapStorage::writePlaythrough(pt, pinsPayload({{"newworld.zen", "r1"}}), "", "test build", err));
  CHECK(!fs::exists(dir / "playthrough_abc.ogmap.1")); // nothing to keep yet
  CHECK(MapStorage::writePlaythrough(pt, pinsPayload({{"newworld.zen", "r2"}}), "", "test build", err));
  CHECK(!fs::exists(dir / "playthrough_abc.ogmap.1")); // same session, within 10 minutes
  const auto r2 = readBytes(pf);
  // a new session: the first write keeps the file as it was
  MapStorage::Playthrough s2 = pt;
  s2.rotated                 = 0;
  CHECK(MapStorage::writePlaythrough(s2, pinsPayload({{"newworld.zen", "deleted by mistake"}}), "", "test build", err));
  CHECK(readBytes(dir / "playthrough_abc.ogmap.1") == r2);
  for(int i = 0; i < 5; ++i)
    CHECK(MapStorage::writePlaythrough(s2, pinsPayload({{"newworld.zen", "w"}}), "", "test build", err));
  CHECK(readBytes(dir / "playthrough_abc.ogmap.1") == r2 && !fs::exists(dir / "playthrough_abc.ogmap.2"));
  // 10 minutes later: one more generation
  const auto before = readBytes(pf);
  s2.rotated -= MapStorage::RotateSeconds;
  CHECK(MapStorage::writePlaythrough(s2, pinsPayload({{"newworld.zen", "w2"}}), "", "test build", err));
  CHECK(readBytes(dir / "playthrough_abc.ogmap.1") == before && readBytes(dir / "playthrough_abc.ogmap.2") == r2);
  // getting a pin back: copy a generation into place (game closed); the load sees it
  fs::copy_file(dir / "playthrough_abc.ogmap.2", pf, fs::copy_options::overwrite_existing);
  SaveSpec s;
  s.pins = pinsPayload({{"newworld.zen", "zip"}});
  CHECK(writeSave(dir / "save_slot_1.sav", s));
  MapStorage::Bind b;
  b.fingerprint   = MapStorage::readSave((dir / "save_slot_1.sav").string()).fingerprint;
  b.playTime      = s.playTime;
  b.worlds        = s.worlds;
  b.unixTime      = uint64_t(std::time(nullptr));
  b.playthroughId = "abc";
  b.playthroughRevision = 2; // the save was written at the revision of the restored generation
  b.pinsDigest    = MapStorage::pinsDigest(s.pins);
  CHECK(writeBytes(dir / "save_slot_1.ogmap", MapSidecar::encode({{"bind", 1, 0, MapStorage::encodeBind(b)}})));
  auto plan = MapStorage::planLoad((dir / "save_slot_1.sav").string());
  CHECK(plan.state == St::Bound && plan.pinSource == PS::PlaythroughFile &&
        pinLabels(plan.pins, "newworld.zen") == std::vector<std::string>{"r2"});
  fs::remove_all(dir);
  }

  // a playthrough file older than the save (backup put back): union with the save's pins, the file kept as .bak
  {
  const auto dir = tempDir("older");
  MapStorage::Playthrough pt;
  pt.id = MapStorage::newPlaythroughId();
  SaveSpec s;
  s.pins = pinsPayload({{"newworld.zen", "first"}});
  CHECK(saveLike(dir, "save_slot_1.sav", s, pt));
  const auto pf  = dir / ("playthrough_" + pt.id + ".ogmap");
  const auto old = readBytes(pf); // revision 1
  s.pins         = pinsPayload({{"newworld.zen", "first"}, {"newworld.zen", "second"}});
  s.playTime     = 2000;
  CHECK(saveLike(dir, "save_slot_2.sav", s, pt));
  CHECK(pt.revision == 2);
  CHECK(writeBytes(pf, old)); // install-release.sh rollback with --with-saves, or a copy by hand
  auto plan = MapStorage::planLoad(slotPath(dir, "save_slot_2.sav"));
  CHECK(plan.state == St::Bound && plan.pinSource == PS::OlderFile && plan.playthrough.backup);
  CHECK(labelSet(plan.pins, "newworld.zen") == (std::set<std::string>{"first", "second"}));
  CHECK(plan.playthrough.revision == 2 && plan.log.find("pins=older file merged") != std::string::npos);
  CHECK(readBytes(pf) == old && !fs::exists(dir / ("playthrough_" + pt.id + ".ogmap.bak")));
  auto p = plan.playthrough;
  CHECK(MapStorage::writePlaythrough(p, plan.pins, "", "test build", err));
  CHECK(readBytes(dir / ("playthrough_" + pt.id + ".ogmap.bak")) == old && p.revision == 3);
  auto again = MapStorage::planLoad(slotPath(dir, "save_slot_2.sav"));
  CHECK(again.pinSource == PS::PlaythroughFile && !again.playthrough.backup);
  // the older save of the playthrough reads the file as usual
  CHECK(MapStorage::planLoad(slotPath(dir, "save_slot_1.sav")).pinSource == PS::PlaythroughFile);
  // a missing file of a bound save: zip pins, and the next write goes past the save's revision
  fs::remove(pf);
  auto gone = MapStorage::planLoad(slotPath(dir, "save_slot_2.sav"));
  CHECK(gone.pinSource == PS::ZipSeed && gone.playthrough.revision == 2);
  fs::remove_all(dir);
  }

  // sections keyed by id and version; a sidecar with a damaged section is copied to .damaged before a save
  {
  const auto dir = tempDir("sections");
  MapStorage::Playthrough pt;
  pt.id = MapStorage::newPlaythroughId();
  pt.keep = {MapSidecar::Section{"pins", 2, MapSidecar::KeepIfUnknown, "pins v2"}};
  SaveSpec s;
  s.pins = pinsPayload({{"newworld.zen", "p"}});
  CHECK(saveLike(dir, "save_slot_1.sav", s, pt,
                 {MapSidecar::Section{"hints", 1, MapSidecar::KeepIfUnknown, "hints v1"},
                  MapSidecar::Section{"mapitems", 1, MapSidecar::KeepIfUnknown, "items v1"},
                  MapSidecar::Section{"tracked", 1, MapSidecar::KeepIfUnknown, "tracked v1"}},
                 {}, {MapSidecar::Section{"hints", 2, MapSidecar::KeepIfUnknown, "hints v2"}}));
  const auto ptIds = sectionIds(dir / ("playthrough_" + pt.id + ".ogmap"));
  CHECK(uniqueIds(ptIds) && std::count(ptIds.begin(), ptIds.end(), "pins~v2") == 1);
  const auto sideIds = sectionIds(dir / "save_slot_1.ogmap");
  CHECK(uniqueIds(sideIds) && std::count(sideIds.begin(), sideIds.end(), "hints~v2") == 1);
  auto plan = MapStorage::planLoad(slotPath(dir, "save_slot_1.sav"));
  CHECK(plan.pinSource == PS::PlaythroughFile && !plan.playthrough.damaged && plan.apply["hints"] == "hints v1" &&
        plan.apply["tracked"] == "tracked v1");
  // a playthrough file with pins of a newer version only: not damaged, its pins kept
  {
  const auto pfPath = dir / ("playthrough_" + pt.id + ".ogmap");
  const auto all    = readBytes(pfPath);
  std::vector<MapSidecar::Section> secs;
  for(auto& x : MapSidecar::decode(all).sections)
    if(x.id != "pins")
      secs.push_back(x);
  CHECK(writeBytes(pfPath, MapSidecar::encode(secs)));
  auto np   = MapStorage::planLoad(slotPath(dir, "save_slot_1.sav"));
  bool kept = false;
  for(auto& k : np.playthrough.keep)
    kept = kept || (k.id == "pins~v2" && k.payload == "pins v2");
  CHECK(!np.playthrough.damaged && np.pinSource == PS::ZipSeed && kept);
  CHECK(writeBytes(pfPath, all));
  }
  // flip one payload byte of the hints section: dropped at load, the file copied to .damaged at the next save
  auto bytes = readBytes(dir / "save_slot_1.ogmap");
  const auto at = bytes.find("hints v1");
  CHECK(at != std::string::npos);
  bytes[at] = 'H';
  CHECK(writeBytes(dir / "save_slot_1.ogmap", bytes));
  auto damaged = MapStorage::planLoad(slotPath(dir, "save_slot_1.sav"));
  CHECK(damaged.state == St::Bound && damaged.apply.count("hints") == 0 &&
        damaged.log.find("1 damaged sidecar section") != std::string::npos);
  auto pd = damaged.playthrough;
  s.playTime = 3000;
  CHECK(saveLike(dir, "save_slot_1.sav", s, pd, {}, {}, damaged.keep));
  CHECK(readBytes(dir / "save_slot_1.ogmap.damaged") == bytes);
  fs::remove_all(dir);
  }

  // a sidecar write that fails: reported, the save in place, the old sidecar never moved or overwritten
  {
  const auto dir = tempDir("sidefail");
  MapStorage::Playthrough pt;
  pt.id = MapStorage::newPlaythroughId();
  SaveSpec s;
  s.pins = pinsPayload({{"newworld.zen", "x"}});
  CHECK(saveLike(dir, "save_slot_1.sav", s, pt));
  const auto side = readBytes(dir / "save_slot_1.ogmap");
  fs::create_directories(dir / "save_slot_1.ogmap.tmp"); // the sidecar's temp file cannot be created
  std::string warning;
  s.playTime = 5000;
  CHECK(saveLike(dir, "save_slot_1.sav", s, pt, {}, {}, {}, &warning));
  CHECK(warning.find("sidecar not written") != std::string::npos);
  CHECK(readBytes(dir / "save_slot_1.ogmap") == side);
  CHECK(MapStorage::readSave(slotPath(dir, "save_slot_1.sav")).playTime == 5000);
  // another game in the slot: its sidecar is not moved to .stale when the new one cannot be written
  SaveSpec other;
  other.playTime = 10;
  other.name     = "Other";
  MapStorage::Playthrough p2;
  p2.id = MapStorage::newPlaythroughId();
  warning.clear();
  CHECK(saveLike(dir, "save_slot_1.sav", other, p2, {}, {}, {}, &warning));
  CHECK(!warning.empty() && readBytes(dir / "save_slot_1.ogmap") == side && !fs::exists(dir / "save_slot_1.ogmap.stale"));
  // the next load: the save's own pins under a new playthrough, never legacy
  auto plan = MapStorage::planLoad(slotPath(dir, "save_slot_1.sav"));
  CHECK(plan.state == St::StaleForeign && plan.playthrough.id != "legacy" && plan.pinSource == PS::Empty);
  // all fine again: no warning
  fs::remove(dir / "save_slot_1.ogmap.tmp");
  warning = "x";
  CHECK(saveLike(dir, "save_slot_1.sav", other, p2, {}, {}, {}, &warning) && warning.empty());
  CHECK(readBytes(dir / "save_slot_1.ogmap.stale") == side);
  fs::remove_all(dir);
  }

  // durability: a new save with a broken entry (CRC) never replaces the slot
  {
  const auto dir = tempDir("validate");
  MapStorage::Playthrough pt;
  pt.id = MapStorage::newPlaythroughId();
  SaveSpec s;
  CHECK(saveLike(dir, "save_slot_1.sav", s, pt));
  const auto good = readBytes(dir / "save_slot_1.sav");
  CHECK(writeSave(dir / "save_slot_1.sav.tmp", s, 0)); // stored: the entry bytes are in the file as they are
  CHECK(MapStorage::validateSave(slotPath(dir, "save_slot_1.sav.tmp")));
  auto       tmp = readBytes(dir / "save_slot_1.sav.tmp");
  const auto at  = tmp.find("session data");
  CHECK(at != std::string::npos);
  tmp[at] = 'S';
  CHECK(writeBytes(dir / "save_slot_1.sav.tmp", tmp));
  CHECK(MapStorage::readSave(slotPath(dir, "save_slot_1.sav.tmp")).readable); // the header alone looks fine
  CHECK(!MapStorage::validateSave(slotPath(dir, "save_slot_1.sav.tmp")));
  MapStorage::SaveRequest req;
  req.savPath = slotPath(dir, "save_slot_1.sav");
  req.tmpPath = req.savPath + ".tmp";
  std::string log;
  CHECK(!MapStorage::commitSave(req, pt, log) && log.find("unchanged") != std::string::npos);
  CHECK(readBytes(dir / "save_slot_1.sav") == good && !fs::exists(dir / "save_slot_1.sav.tmp"));
  fs::remove_all(dir);
  }

  // legacy pins: the first save of a slot without a sidecar keeps the slot's own pins; they stay with the slot
  {
  const auto dir = tempDir("legacypins");
  SaveSpec   own;
  own.playTime = 100;
  own.pins     = pinsPayload({{"newworld.zen", "only in slot 20"}});
  SaveSpec best;
  best.playTime = 900;
  best.pins     = pinsPayload({{"newworld.zen", "best"}});
  CHECK(writeSave(dir / "save_slot_20.sav", own));
  CHECK(writeSave(dir / "save_slot_2.sav", best));
  auto plan = MapStorage::planLoad(slotPath(dir, "save_slot_20.sav"));
  CHECK(plan.pinSource == PS::LegacySeed && plan.seedSlot == "save_slot_2.sav");
  auto     pt   = plan.playthrough;
  SaveSpec next = own;
  next.pins     = plan.pins; // the session shows the legacy pins: slot 20's own pin is not in them
  CHECK(saveLike(dir, "save_slot_20.sav", next, pt, {}, {}, plan.keep));
  auto lp = [&]() {
    auto f = MapSidecar::decode(readBytes(dir / "save_slot_20.ogmap"));
    auto* s = MapSidecar::find(f, "legacypins");
    return s == nullptr ? std::string("none") : s->payload;
    };
  CHECK(pinLabels(lp(), "newworld.zen") == std::vector<std::string>{"only in slot 20"});
  // saved again from a session of this slot, and from another session: still there
  auto again = MapStorage::planLoad(slotPath(dir, "save_slot_20.sav"));
  next.playTime = 200;
  CHECK(saveLike(dir, "save_slot_20.sav", next, pt, {}, {}, again.keep));
  CHECK(pinLabels(lp(), "newworld.zen") == std::vector<std::string>{"only in slot 20"});
  next.playTime = 300;
  CHECK(saveLike(dir, "save_slot_20.sav", next, pt));
  CHECK(pinLabels(lp(), "newworld.zen") == std::vector<std::string>{"only in slot 20"});
  CHECK(uniqueIds(sectionIds(dir / "save_slot_20.ogmap")));
  // playthrough_legacy damaged: the union brings it back
  CHECK(writeBytes(dir / "playthrough_legacy.ogmap", "OGMAP garbage"));
  auto un = MapStorage::planLoad(slotPath(dir, "save_slot_20.sav"));
  CHECK(un.pinSource == PS::LegacyUnion &&
        labelSet(un.pins, "newworld.zen") == (std::set<std::string>{"best", "only in slot 20"}));
  fs::remove_all(dir);
  }

#if !defined(_WIN32)
  // a file that exists but cannot be read is never treated as missing (skipped when run as root)
  {
  const auto dir = tempDir("eacces");
  MapStorage::Playthrough pt;
  pt.id = MapStorage::newPlaythroughId();
  SaveSpec s;
  s.pins = pinsPayload({{"newworld.zen", "p"}});
  CHECK(saveLike(dir, "save_slot_1.sav", s, pt));
  const auto side = dir / "save_slot_1.ogmap";
  const auto sideBytes = readBytes(side);
  fs::permissions(side, fs::perms::none);
  std::string probe;
  if(MapStorage::readFileEx(side.string(), probe) == MapStorage::ReadResult::Error) {
    auto plan = MapStorage::planLoad(slotPath(dir, "save_slot_1.sav"));
    CHECK(plan.state == St::Unreadable && plan.playthrough.id != pt.id && plan.playthrough.id != "legacy");
    // a save keeps it as .stale (a rename needs no read permission), never overwrites it
    auto p2 = plan.playthrough;
    CHECK(saveLike(dir, "save_slot_1.sav", s, p2));
    CHECK(fs::exists(dir / "save_slot_1.ogmap.stale"));
    fs::permissions(dir / "save_slot_1.ogmap.stale", fs::perms::owner_read | fs::perms::owner_write);
    CHECK(readBytes(dir / "save_slot_1.ogmap.stale") == sideBytes);
    // an unreadable playthrough file: moved to .damaged on the next write
    const auto pf = dir / ("playthrough_" + pt.id + ".ogmap");
    fs::permissions(pf, fs::perms::none);
    MapStorage::Playthrough q = pt;
    q.damaged                 = true;
    CHECK(MapStorage::writePlaythrough(q, s.pins, "", "test build", err));
    CHECK(fs::exists(dir / ("playthrough_" + pt.id + ".ogmap.damaged")));
    fs::permissions(dir / ("playthrough_" + pt.id + ".ogmap.damaged"), fs::perms::owner_read | fs::perms::owner_write);
    }
  else {
    std::printf("eacces checks skipped (running as root?)\n");
    }
  fs::permissions(side, fs::perms::owner_read | fs::perms::owner_write, fs::perm_options::replace);
  fs::remove_all(dir);
  }
#endif
  }

// n pins in one world, labels <prefix><i>, x from x0 on (distinct positions)
static std::string manyPins(const char* world, const char* prefix, int n, float x0) {
  MapPins pins;
  for(int i = 0; i < n; ++i) {
    MapPins::Pin p;
    p.x     = x0 + float(i);
    p.z     = 1;
    p.type  = MapPins::Type::Note;
    p.label = prefix + std::to_string(i);
    pins.add(world, p);
    }
  MapBytes b;
  pins.save(b);
  return b.take();
  }

static std::string legacyPinsOf(const fs::path& side) {
  auto  f = MapSidecar::decode(readBytes(side));
  auto* s = MapSidecar::find(f, "legacypins");
  return s == nullptr ? std::string() : s->payload;
  }

static size_t playthroughFiles(const fs::path& dir) {
  size_t n = 0;
  for(auto& e : fs::directory_iterator(dir)) {
    const auto name = e.path().filename().string();
    if(name.rfind("playthrough_", 0) == 0 && e.path().extension() == ".ogmap")
      ++n;
    }
  return n;
  }

// review round 2 (PR #25): M1-M3, L1-L5
static void testReviewRound2() {
  using PS = MapStorage::PinSource;
  using St = MapStorage::SidecarState;
  std::string err;

  // L1 + normalized compare: at most 200 pins per world, a's first, the rest counted and handed back; pins compared
  // as MapPins::load reads them
  {
  const auto a = manyPins("newworld.zen", "a", 150, 0);
  const auto b = manyPins("newworld.zen", "b", 100, 1000);
  size_t      dropped = 0;
  std::string overflow;
  const auto  m = MapStorage::mergePins(a, b, &dropped, &overflow);
  CHECK(pinLabels(m, "newworld.zen").size() == 200 && dropped == 50);
  CHECK(labelSet(m, "newworld.zen").count("a149") == 1 && labelSet(m, "newworld.zen").count("b49") == 1 &&
        labelSet(m, "newworld.zen").count("b50") == 0);
  CHECK(pinLabels(overflow, "newworld.zen").size() == 50 && labelSet(overflow, "newworld.zen").count("b50") == 1);
  CHECK(MapStorage::mergePins(a, a, &dropped, &overflow) == MapStorage::mergePins(a, "") && dropped == 0 &&
        overflow.empty());
  // the legacypins store has no limit
  CHECK(pinLabels(MapStorage::unionPins(a, b), "newworld.zen").size() == 200); // MapPins::load caps the read
  CHECK(MapStorage::pinOverlap(MapStorage::unionPins(a, b), "").a == 250);
  // an unknown type is a note, a long label is clamped, a pin off the map is dropped: as load does
  MapBytes raw;
  raw.write(uint32_t(1), std::string("NEWWORLD.ZEN"), uint32_t(3), 100.f, -100.f, uint8_t(99), std::string("x"),
            0.f, 0.f, uint8_t(MapPins::Type::Note), std::string("a label far longer than twenty-four"),
            std::nanf(""), 0.f, uint8_t(MapPins::Type::Note), std::string("nan"));
  const auto norm = pinsPayload({{"newworld.zen", "x"}}); // x 100, z -100, note
  const auto o    = MapStorage::pinOverlap(norm, raw.bytes());
  CHECK(o.a == 1 && o.b == 2 && o.shared == 1);
  CHECK(pinLabels(MapStorage::mergePins(norm, raw.bytes()), "newworld.zen") ==
        (std::vector<std::string>{"x", MapPins::clampLabel("a label far longer than twenty-four")}));
  }

  // M2: a failing copy (a directory in the way of the temp file) never costs a generation
  {
  const auto dir = tempDir("genfail");
  for(int i = 1; i <= 4; ++i) {
    CHECK(writeBytes(dir / "p.ogmap", "rev" + std::to_string(i)));
    CHECK(MapStorage::rotateGenerations((dir / "p.ogmap").string(), err));
    }
  CHECK(writeBytes(dir / "p.ogmap", "rev5"));
  fs::create_directories(dir / "p.ogmap.1.tmp");
  for(int i = 0; i < 3; ++i) // every retry of a full disk
    CHECK(!MapStorage::rotateGenerations((dir / "p.ogmap").string(), err));
  CHECK(readBytes(dir / "p.ogmap.1") == "rev4" && readBytes(dir / "p.ogmap.2") == "rev3" &&
        readBytes(dir / "p.ogmap.3") == "rev2" && readBytes(dir / "p.ogmap") == "rev5");
  CHECK(fs::is_directory(dir / "p.ogmap.1.tmp")); // only the temp file is cleaned up, never anything else
  fs::remove(dir / "p.ogmap.1.tmp");
  CHECK(MapStorage::rotateGenerations((dir / "p.ogmap").string(), err));
  CHECK(readBytes(dir / "p.ogmap.1") == "rev5" && readBytes(dir / "p.ogmap.2") == "rev4" &&
        readBytes(dir / "p.ogmap.3") == "rev3" && !fs::exists(dir / "p.ogmap.1.tmp"));

  // keepAside, copy and rename
  for(int i = 1; i <= 3; ++i) {
    CHECK(writeBytes(dir / "s.ogmap", "gen" + std::to_string(i)));
    CHECK(MapStorage::keepAside((dir / "s.ogmap").string(), ".bak", true, err));
    }
  CHECK(writeBytes(dir / "s.ogmap", "gen4"));
  fs::create_directories(dir / "s.ogmap.bak.tmp");
  for(int i = 0; i < 3; ++i) {
    CHECK(!MapStorage::keepAside((dir / "s.ogmap").string(), ".bak", true, err));
    CHECK(!MapStorage::keepAside((dir / "s.ogmap").string(), ".bak", false, err));
    }
  CHECK(readBytes(dir / "s.ogmap.bak") == "gen3" && readBytes(dir / "s.ogmap.bak.2") == "gen2" &&
        readBytes(dir / "s.ogmap.bak.3") == "gen1" && readBytes(dir / "s.ogmap") == "gen4");
  fs::remove(dir / "s.ogmap.bak.tmp");
  CHECK(MapStorage::keepAside((dir / "s.ogmap").string(), ".bak", false, err));
  CHECK(readBytes(dir / "s.ogmap.bak") == "gen4" && readBytes(dir / "s.ogmap.bak.3") == "gen2" &&
        !fs::exists(dir / "s.ogmap"));

  // writePlaythrough: the failed rotation warns, the write goes on, the generations stay
  MapStorage::Playthrough pt;
  pt.dir = MapStorage::dirOf((dir / "x").string());
  pt.id  = "rot";
  const auto pins = pinsPayload({{"newworld.zen", "p"}});
  CHECK(MapStorage::writePlaythrough(pt, pins, "", "test build", err));
  pt.rotated = 0;
  CHECK(MapStorage::writePlaythrough(pt, pins, "", "test build", err));
  const auto gen1 = readBytes(dir / "playthrough_rot.ogmap.1");
  fs::create_directories(dir / "playthrough_rot.ogmap.1.tmp");
  for(int i = 0; i < 3; ++i) {
    pt.rotated = 0;
    CHECK(MapStorage::writePlaythrough(pt, pins, "", "test build", err) && !pt.warning.empty());
    }
  CHECK(readBytes(dir / "playthrough_rot.ogmap.1") == gen1 && !gen1.empty());
  fs::remove_all(dir);
  }

  // M1 + L2: adoptable by the header, but no pin in common with the playthrough file: another game. A new id from
  // the save's fingerprint, its own pins, the playthrough file left alone
  {
  const auto dir = tempDir("disjoint");
  MapStorage::Playthrough p1;
  p1.id = MapStorage::newPlaythroughId();
  SaveSpec mine;
  mine.pins = pinsPayload({{"newworld.zen", "m1"}, {"newworld.zen", "m2"}});
  CHECK(saveLike(dir, "save_slot_1.sav", mine, p1));
  const auto fileBefore = readBytes(dir / ("playthrough_" + p1.id + ".ogmap"));
  SaveSpec   theirs     = mine;
  theirs.playTime       = 5000;
  theirs.pins           = pinsPayload({{"newworld.zen", "other"}});
  CHECK(writeSave(dir / "save_slot_1.sav", theirs));
  const auto fp   = MapStorage::readSave(slotPath(dir, "save_slot_1.sav")).fingerprint;
  auto       plan = MapStorage::planLoad(slotPath(dir, "save_slot_1.sav"));
  CHECK(plan.state == St::StaleForeign && plan.apply.empty() && !plan.playthrough.backup);
  CHECK(plan.playthrough.id == MapStorage::playthroughIdOf(fp) && plan.playthrough.id != p1.id &&
        plan.playthrough.id.size() == 16 && MapStorage::isValidPlaythroughId(plan.playthrough.id));
  CHECK(plan.pinSource == PS::ZipSeed && labelSet(plan.pins, "newworld.zen") == std::set<std::string>{"other"});
  CHECK(plan.log.find("no pin in common") != std::string::npos);
  // the same plan on every load: no orphan files
  CHECK(MapStorage::planLoad(slotPath(dir, "save_slot_1.sav")).playthrough.id == plan.playthrough.id);
  auto pt = plan.playthrough;
  CHECK(saveLike(dir, "save_slot_1.sav", theirs, pt, {}, {}, plan.keep));
  CHECK(readBytes(dir / ("playthrough_" + p1.id + ".ogmap")) == fileBefore &&
        !fs::exists(dir / ("playthrough_" + p1.id + ".ogmap.bak")));
  CHECK(fs::exists(dir / "save_slot_1.ogmap.stale"));

  // one pin in common (the type compared as load reads it): the same game, adopted with the union
  MapStorage::Playthrough p2;
  p2.id = MapStorage::newPlaythroughId();
  CHECK(saveLike(dir, "save_slot_2.sav", mine, p2));
  MapBytes raw;
  raw.write(uint32_t(1), std::string("newworld.zen"), uint32_t(2), 100.f, -100.f, uint8_t(77), std::string("m1"),
            900.f, 900.f, uint8_t(MapPins::Type::Note), std::string("new"));
  SaveSpec mixed = theirs;
  mixed.pins     = raw.bytes();
  CHECK(writeSave(dir / "save_slot_2.sav", mixed));
  auto ad = MapStorage::planLoad(slotPath(dir, "save_slot_2.sav"));
  CHECK(ad.state == St::StaleAdoptable && ad.pinSource == PS::AdoptedStale && ad.playthrough.id == p2.id &&
        labelSet(ad.pins, "newworld.zen") == (std::set<std::string>{"m1", "m2", "new"}));

  // L2: a foreign slot loaded, saved elsewhere, loaded again: the same playthrough file, its pins shared
  CHECK(writeBytes(dir / "save_slot_3.ogmap", "OGMAP damaged"));
  SaveSpec s3;
  s3.name = "Three";
  s3.pins = pinsPayload({{"newworld.zen", "seed"}});
  CHECK(writeSave(dir / "save_slot_3.sav", s3));
  auto a3 = MapStorage::planLoad(slotPath(dir, "save_slot_3.sav"));
  CHECK(a3.state == St::Unreadable && a3.pinSource == PS::ZipSeed && a3.log.find("(new playthrough)") != std::string::npos);
  const size_t before = playthroughFiles(dir);
  auto         q      = a3.playthrough;
  SaveSpec     s4     = s3;
  s4.pins             = pinsPayload({{"newworld.zen", "later"}}); // "seed" deleted in that session
  CHECK(saveLike(dir, "save_slot_4.sav", s4, q, {}, {}, a3.keep));
  auto b3 = MapStorage::planLoad(slotPath(dir, "save_slot_3.sav"));
  CHECK(b3.playthrough.id == a3.playthrough.id && b3.pinSource == PS::PlaythroughFile &&
        labelSet(b3.pins, "newworld.zen") == std::set<std::string>{"later"} && b3.playthrough.revision == q.revision);
  CHECK(b3.log.find("(playthrough of this save)") != std::string::npos);
  CHECK(playthroughFiles(dir) == before + 1);
  CHECK(MapStorage::planLoad(slotPath(dir, "save_slot_3.sav")).playthrough.id == a3.playthrough.id);
  CHECK(playthroughFiles(dir) == before + 1);
  fs::remove_all(dir);
  }

  // L1 in a load: the union over the limit keeps the file's pins, the save's rest goes to the next legacypins
  {
  const auto dir = tempDir("overflow");
  MapStorage::Playthrough p1;
  p1.id = MapStorage::newPlaythroughId();
  SaveSpec mine;
  mine.pins = manyPins("newworld.zen", "f", 150, 0);
  CHECK(saveLike(dir, "save_slot_1.sav", mine, p1));
  SaveSpec theirs = mine;
  theirs.playTime = 5000;
  theirs.pins     = MapStorage::unionPins(manyPins("newworld.zen", "f", 1, 0), manyPins("newworld.zen", "z", 100, 1000));
  CHECK(writeSave(dir / "save_slot_1.sav", theirs));
  auto plan = MapStorage::planLoad(slotPath(dir, "save_slot_1.sav"));
  CHECK(plan.pinSource == PS::AdoptedStale && plan.pinsDropped == 50 && pinLabels(plan.pins, "newworld.zen").size() == 200);
  CHECK(labelSet(plan.pins, "newworld.zen").count("f149") == 1 && plan.log.find("left out") != std::string::npos);
  auto        pt = plan.playthrough;
  SaveSpec    next = theirs;
  next.pins        = plan.pins;
  next.playTime    = 6000;
  CHECK(saveLike(dir, "save_slot_1.sav", next, pt, {}, {}, plan.keep));
  const auto lp = legacyPinsOf(dir / "save_slot_1.ogmap");
  CHECK(MapStorage::pinOverlap(lp, manyPins("newworld.zen", "z", 100, 1000)).shared >= 50);
  // every pin of either side is somewhere: the playthrough file, its .bak or the slot's legacypins
  CHECK(readBytes(dir / ("playthrough_" + p1.id + ".ogmap.bak")).size() > 0);
  fs::remove_all(dir);
  }

  // M3 + L3: 1.0.5 saves pin P into slot 3; the new build loads slot 4 and saves into slot 3: P is kept in the
  // legacypins of slot 3, and the legacy union finds it there although slot 3 belongs to another playthrough
  {
  const auto dir = tempDir("m3");
  MapStorage::Playthrough p1;
  p1.id = MapStorage::newPlaythroughId();
  SaveSpec s3;
  s3.pins = pinsPayload({{"newworld.zen", "three"}});
  CHECK(saveLike(dir, "save_slot_3.sav", s3, p1));
  SaveSpec old = s3;
  old.name     = "1.0.5";
  old.playTime = 4000;
  old.pins     = pinsPayload({{"newworld.zen", "three"}, {"newworld.zen", "P"}});
  CHECK(writeSave(dir / "save_slot_3.sav", old));
  MapStorage::Playthrough p2;
  p2.id = MapStorage::newPlaythroughId();
  SaveSpec s4;
  s4.name = "Four";
  s4.pins = pinsPayload({{"newworld.zen", "four"}});
  CHECK(saveLike(dir, "save_slot_4.sav", s4, p2));
  auto plan = MapStorage::planLoad(slotPath(dir, "save_slot_4.sav"));
  CHECK(plan.state == St::Bound && plan.playthrough.id == p2.id);
  auto pt = plan.playthrough;
  CHECK(saveLike(dir, "save_slot_3.sav", s4, pt, {}, {}, plan.keep));
  CHECK(labelSet(legacyPinsOf(dir / "save_slot_3.ogmap"), "newworld.zen").count("P") == 1);
  CHECK(fs::exists(dir / "save_slot_3.ogmap.stale"));
  // the pins the stale sidecar recorded are no legacy pins: a slot saved over without a change adds nothing
  MapStorage::Playthrough p3;
  p3.id = MapStorage::newPlaythroughId();
  SaveSpec s5;
  s5.pins = pinsPayload({{"newworld.zen", "five"}});
  CHECK(saveLike(dir, "save_slot_5.sav", s5, p3));
  SaveSpec s5b = s5;
  s5b.name     = "Five again"; // another header, the same pins
  CHECK(writeSave(dir / "save_slot_5.sav", s5b));
  auto pt4 = plan.playthrough;
  CHECK(saveLike(dir, "save_slot_5.sav", s4, pt4, {}, {}, plan.keep));
  CHECK(legacyPinsOf(dir / "save_slot_5.ogmap").empty());
  // recoverable: playthrough_legacy lost while a legacy save exists, the union reads slot 3's legacypins
  SaveSpec plain;
  plain.name = "Old";
  plain.pins = pinsPayload({{"newworld.zen", "plain"}});
  CHECK(writeSave(dir / "save_slot_9.sav", plain));
  CHECK(writeBytes(dir / "playthrough_legacy.ogmap", "OGMAP garbage"));
  auto un = MapStorage::planLoad(slotPath(dir, "save_slot_9.sav"));
  CHECK(un.pinSource == PS::LegacyUnion && labelSet(un.pins, "newworld.zen").count("P") == 1 &&
        labelSet(un.pins, "newworld.zen").count("plain") == 1);
  fs::remove_all(dir);
  }

  // L4: playthrough_legacy rebuilt from the union starts at the highest revision the legacy saves name
  {
  const auto dir = tempDir("l4");
  SaveSpec   s1;
  s1.pins = pinsPayload({{"newworld.zen", "l1"}});
  CHECK(writeSave(dir / "save_slot_1.sav", s1));
  auto plan = MapStorage::planLoad(slotPath(dir, "save_slot_1.sav"));
  CHECK(plan.pinSource == PS::LegacySeed && plan.playthrough.id == "legacy");
  auto pt = plan.playthrough;
  for(int i = 0; i < 3; ++i) {
    s1.playTime += 10;
    CHECK(saveLike(dir, "save_slot_1.sav", s1, pt, {}, {}, plan.keep));
    }
  CHECK(saveLike(dir, "save_slot_2.sav", s1, pt, {}, {}, plan.keep));
  CHECK(pt.revision == 4);
  CHECK(writeBytes(dir / "playthrough_legacy.ogmap", "OGMAP garbage"));
  SaveSpec s7;
  s7.name = "Seven";
  s7.pins = pinsPayload({{"newworld.zen", "l7"}});
  CHECK(writeSave(dir / "save_slot_7.sav", s7));
  auto un = MapStorage::planLoad(slotPath(dir, "save_slot_7.sav"));
  CHECK(un.pinSource == PS::LegacyUnion && un.playthrough.revision == 4);
  auto q = un.playthrough;
  CHECK(MapStorage::writePlaythrough(q, un.pins, "", "test build", err) && q.revision == 5);
  // the legacy saves now read the rebuilt file, no "older file" merge and no .bak
  auto l1 = MapStorage::planLoad(slotPath(dir, "save_slot_2.sav"));
  CHECK(l1.pinSource == PS::PlaythroughFile && !l1.playthrough.backup);
  fs::remove_all(dir);
  }

  // L5: union ping-pong. A pin deleted on this build comes back from a stale slot until that slot is saved again;
  // after that the slot is bound and the deletion holds
  {
  const auto dir = tempDir("pingpong");
  MapStorage::Playthrough p1;
  p1.id = MapStorage::newPlaythroughId();
  SaveSpec s;
  s.pins = pinsPayload({{"newworld.zen", "a"}, {"newworld.zen", "b"}});
  CHECK(saveLike(dir, "save_slot_1.sav", s, p1));
  SaveSpec del = s;
  del.pins     = pinsPayload({{"newworld.zen", "a"}}); // b deleted
  CHECK(saveLike(dir, "save_slot_2.sav", del, p1));
  SaveSpec old = s;
  old.playTime = 3000;
  old.pins     = pinsPayload({{"newworld.zen", "a"}, {"newworld.zen", "b"}, {"newworld.zen", "c"}}); // 1.0.5
  CHECK(writeSave(dir / "save_slot_1.sav", old));
  auto plan = MapStorage::planLoad(slotPath(dir, "save_slot_1.sav"));
  CHECK(plan.pinSource == PS::AdoptedStale && labelSet(plan.pins, "newworld.zen").count("b") == 1); // the limit
  auto     pt   = plan.playthrough;
  SaveSpec next = old;
  next.pins     = plan.pins;
  next.playTime = 3100;
  CHECK(saveLike(dir, "save_slot_1.sav", next, pt, {}, {}, plan.keep)); // the slot is bound again
  SaveSpec del2 = next;
  del2.pins     = pinsPayload({{"newworld.zen", "a"}, {"newworld.zen", "c"}}); // b deleted again
  CHECK(saveLike(dir, "save_slot_2.sav", del2, pt));
  auto again = MapStorage::planLoad(slotPath(dir, "save_slot_1.sav"));
  CHECK(again.state == St::Bound && again.pinSource == PS::PlaythroughFile &&
        labelSet(again.pins, "newworld.zen") == (std::set<std::string>{"a", "c"}));
  fs::remove_all(dir);
  }

  // a legacypins block of a newer build is kept under its own id, never read or merged as version 1
  {
  const auto dir = tempDir("lpv2");
  MapStorage::Playthrough pt;
  pt.id = MapStorage::newPlaythroughId();
  SaveSpec s;
  s.pins          = pinsPayload({{"newworld.zen", "x"}});
  const auto lpv1 = pinsPayload({{"newworld.zen", "old"}});
  CHECK(saveLike(dir, "save_slot_1.sav", s, pt, {}, {},
                 {MapSidecar::Section{"legacypins", 2, MapSidecar::KeepIfUnknown, "future payload"},
                  MapSidecar::Section{"legacypins", 1, MapSidecar::KeepIfUnknown, lpv1}}));
  auto f  = MapSidecar::decode(readBytes(dir / "save_slot_1.ogmap"));
  auto v1 = MapSidecar::find(f, "legacypins");
  auto v2 = MapSidecar::find(f, "legacypins~v2");
  CHECK(v1 != nullptr && v1->version == 1 && labelSet(v1->payload, "newworld.zen") == std::set<std::string>{"old"});
  CHECK(v2 != nullptr && v2->version == 2 && v2->payload == "future payload");
  CHECK(uniqueIds(sectionIds(dir / "save_slot_1.ogmap")));
  // and through a load and a save again
  auto plan = MapStorage::planLoad(slotPath(dir, "save_slot_1.sav"));
  CHECK(saveLike(dir, "save_slot_1.sav", s, pt, {}, {}, plan.keep));
  f  = MapSidecar::decode(readBytes(dir / "save_slot_1.ogmap"));
  v1 = MapSidecar::find(f, "legacypins");
  v2 = MapSidecar::find(f, "legacypins~v2");
  CHECK(v1 != nullptr && labelSet(v1->payload, "newworld.zen") == std::set<std::string>{"old"});
  CHECK(v2 != nullptr && v2->payload == "future payload" && uniqueIds(sectionIds(dir / "save_slot_1.ogmap")));
  // the slot's own sidecar holding one (another save's): kept as well
  CHECK(writeBytes(dir / "save_slot_2.ogmap",
                   MapSidecar::encode({{"legacypins", 2, MapSidecar::KeepIfUnknown, "future 2"}})));
  CHECK(saveLike(dir, "save_slot_2.sav", s, pt));
  f  = MapSidecar::decode(readBytes(dir / "save_slot_2.ogmap"));
  v2 = MapSidecar::find(f, "legacypins~v2");
  CHECK(v2 != nullptr && v2->payload == "future 2" && MapSidecar::find(f, "legacypins") == nullptr);
  fs::remove_all(dir);
  }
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
    CHECK(MapStorage::validateSave(e.path().string())); // the commitSave read-back accepts real saves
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
  testReviewFixes();
  testReviewRound2();
  testScratchSaves();
  return failures;
  }
