#include "mapstorage.h"
#include "mappins.h"

#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES // miniz would #define crc32, which clashes with MapSidecar::crc32
#include <miniz.h>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <random>
#include <system_error>
#include <tuple>

#include <fcntl.h>
#if defined(_WIN32)
#include <io.h>
#else
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace MapStorage {

static const char saveTag[] = "OpenGothic/Save"; // SaveGameHeader::tag, incl. the terminating zero

static uint64_t unixNow() {
  using namespace std::chrono;
  return uint64_t(duration_cast<seconds>(system_clock::now().time_since_epoch()).count());
  }

static std::string hex64(uint64_t v) {
  static const char digits[] = "0123456789abcdef";
  std::string       ret(16, '0');
  for(size_t i = 0; i < 16; ++i)
    ret[15 - i] = digits[(v >> (i * 4)) & 0xF];
  return ret;
  }

const char* zipEntryOf(std::string_view section) {
  if(section == SecFog)
    return "game/mapfog";
  if(section == SecZones)
    return "game/mapzones";
  if(section == SecNpcs)
    return "game/mapnpcs";
  if(section == SecChests)
    return "game/mapchests";
  if(section == SecPins)
    return "game/mappins";
  return nullptr;
  }

std::string versionedId(std::string_view id, uint16_t version) {
  return std::string(id) + "~v" + std::to_string(version);
  }

// the ids this build writes, all at version 1
static bool isSidecarId(std::string_view id) {
  return id == SecBind || id == SecFog || id == SecZones || id == SecNpcs || id == SecChests || id == SecMapItems ||
         id == SecHints || id == SecTracked;
  }

static bool isPlaythroughId(std::string_view id) {
  return id == SecPt || id == SecPins || id == SecWaypoint;
  }

static bool isKnownSidecar(const MapSidecar::Section& s) {
  return s.version <= 1 && isSidecarId(s.id);
  }

// the first section with that id at a version this build reads
static const MapSidecar::Section* findKnown(const MapSidecar::File& f, std::string_view id) {
  for(auto& s : f.sections)
    if(s.id == id && s.version <= 1)
      return &s;
  return nullptr;
  }

// appends s unless a section with its id is there already: a file never holds one id twice
static void addUnique(std::vector<MapSidecar::Section>& out, MapSidecar::Section s) {
  const bool dup = std::any_of(out.begin(), out.end(), [&](const MapSidecar::Section& o) { return o.id == s.id; });
  if(!dup)
    out.push_back(std::move(s));
  }

// the sections this build does not write but keeps (KeepIfUnknown): unknown ids as they are, a known id at a
// newer version under versionedId(), so it survives next to the version this build writes
static std::vector<MapSidecar::Section> unknownToKeep(const MapSidecar::File& f, bool (*knownId)(std::string_view)) {
  std::vector<MapSidecar::Section> ret;
  for(auto& s : f.sections) {
    const bool known = knownId(s.id);
    if((known && s.version <= 1) || (s.flags & MapSidecar::KeepIfUnknown) == 0)
      continue;
    MapSidecar::Section k = s;
    if(known)
      k.id = versionedId(s.id, s.version);
    addUnique(ret, std::move(k));
    }
  return ret;
  }

// --- paths and files ---

std::string dirOf(std::string_view savPath) {
  const auto p = savPath.find_last_of("/\\");
  return p == std::string_view::npos ? std::string() : std::string(savPath.substr(0, p + 1));
  }

std::string fileNameOf(std::string_view path) {
  const auto p = path.find_last_of("/\\");
  return std::string(p == std::string_view::npos ? path : path.substr(p + 1));
  }

std::string sidecarPath(std::string_view savPath) {
  if(savPath.size() >= 4 && savPath.substr(savPath.size() - 4) == ".sav")
    return std::string(savPath.substr(0, savPath.size() - 4)) + ".ogmap";
  return std::string(savPath) + ".ogmap";
  }

std::string playthroughPath(std::string_view dir, std::string_view id) {
  return std::string(dir) + "playthrough_" + std::string(id) + ".ogmap";
  }

bool isValidPlaythroughId(std::string_view id) {
  if(id.empty() || id.size() > 32)
    return false;
  for(char c : id)
    if(!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z')))
      return false;
  return true;
  }

std::string newPlaythroughId() {
  std::random_device rd;
  uint64_t           v = (uint64_t(rd()) << 32) ^ uint64_t(rd());
  v ^= uint64_t(std::chrono::steady_clock::now().time_since_epoch().count()) * 0x9E3779B97F4A7C15ull;
  v ^= uint64_t(std::chrono::system_clock::now().time_since_epoch().count());
  return hex64(v);
  }

std::string playthroughIdOf(uint64_t fingerprint) {
  return fingerprint == 0 ? newPlaythroughId() : hex64(fingerprint);
  }

bool exists(const std::string& path) {
  std::error_code ec;
  return fs::is_regular_file(fs::path(path), ec);
  }

ReadResult readFileEx(const std::string& path, std::string& out) {
  out.clear();
  errno        = 0;
  std::FILE* f = std::fopen(path.c_str(), "rb");
  if(f == nullptr)
    return errno == ENOENT ? ReadResult::Missing : ReadResult::Error;
  char buf[16 * 1024];
  bool ok = true;
  while(true) {
    const size_t n = std::fread(buf, 1, sizeof(buf), f);
    out.append(buf, n);
    if(n < sizeof(buf)) {
      ok = std::ferror(f) == 0;
      break;
      }
    }
  ok = std::fclose(f) == 0 && ok;
  if(!ok)
    out.clear();
  return ok ? ReadResult::Ok : ReadResult::Error;
  }

bool readFile(const std::string& path, std::string& out) {
  return readFileEx(path, out) == ReadResult::Ok;
  }

// flushes a file to the disk; plain fsync on macOS leaves it in the drive cache, F_FULLFSYNC does not
static bool syncFd(int fd) {
#if defined(_WIN32)
  return _commit(fd) == 0;
#else
#if defined(__APPLE__)
  if(::fcntl(fd, F_FULLFSYNC) == 0)
    return true;
#endif
  return ::fsync(fd) == 0;
#endif
  }

bool syncFile(const std::string& path) {
#if defined(_WIN32)
  const int fd = _open(path.c_str(), _O_RDWR | _O_BINARY);
  if(fd < 0)
    return false;
  const bool ok = syncFd(fd);
  return _close(fd) == 0 && ok;
#else
  const int fd = ::open(path.c_str(), O_RDONLY);
  if(fd < 0)
    return false;
  const bool ok = syncFd(fd);
  return ::close(fd) == 0 && ok;
#endif
  }

bool syncDir(const std::string& dir) {
#if defined(_WIN32)
  (void)dir; // NTFS journals the rename; there is no dir handle to flush
  return true;
#else
  const int fd = ::open(dir.empty() ? "." : dir.c_str(), O_RDONLY);
  if(fd < 0)
    return false;
  const bool ok = syncFd(fd);
  return ::close(fd) == 0 && ok;
#endif
  }

static bool writeFileRaw(const std::string& path, std::string_view data, std::string& error) {
  std::FILE* f = std::fopen(path.c_str(), "wb");
  if(f == nullptr) {
    error = "cannot create " + path;
    return false;
    }
  bool ok = std::fwrite(data.data(), 1, data.size(), f) == data.size();
  ok      = std::fflush(f) == 0 && ok;
#if defined(_WIN32)
  ok = syncFd(_fileno(f)) && ok;
#else
  ok = syncFd(fileno(f)) && ok;
#endif
  ok = std::fclose(f) == 0 && ok;
  if(!ok) {
    error = "cannot write " + path;
    removeFile(path);
    }
  return ok;
  }

bool writeFileAtomic(const std::string& path, std::string_view data, std::string& error) {
  const std::string tmp = path + ".tmp";
  if(!writeFileRaw(tmp, data, error))
    return false;
  if(!renameFile(tmp, path, error)) {
    removeFile(tmp);
    return false;
    }
  syncDir(dirOf(path)); // the rename itself; the data is on the disk already
  return true;
  }

bool copyFile(const std::string& from, const std::string& to, std::string& error) {
  std::string data;
  if(readFileEx(from, data) != ReadResult::Ok) {
    error = "cannot read " + from;
    return false;
    }
  return writeFileAtomic(to, data, error);
  }

// base.<first> .. base.<Generations-1> move up by one, base.<Generations> is dropped
static bool shiftGenerations(const std::string& base, int first, std::string& error) {
  removeFile(base + "." + std::to_string(Generations));
  for(int i = Generations - 1; i >= first; --i) {
    const auto from = base + "." + std::to_string(i);
    if(exists(from) && !renameFile(from, base + "." + std::to_string(i + 1), error))
      return false;
    }
  return true;
  }

// the copy is complete on the disk before any generation moves: a full disk costs no old copy
static bool copyToStage(const std::string& from, const std::string& stage, std::string& error) {
  std::string data;
  if(readFileEx(from, data) != ReadResult::Ok) {
    error = "cannot read " + from;
    return false;
    }
  return writeFileRaw(stage, data, error);
  }

bool keepAside(const std::string& path, std::string_view suffix, bool copy, std::string& error) {
  const std::string base  = path + std::string(suffix);
  const std::string stage = base + ".tmp";
  if(copy ? !copyToStage(path, stage, error) : !renameFile(path, stage, error))
    return false;
  if(!shiftGenerations(base, 2, error) || (exists(base) && !renameFile(base, base + ".2", error)) ||
     !renameFile(stage, base, error)) {
    if(copy) {
      removeFile(stage);
      }
    else {
      std::string ignored;
      renameFile(stage, path, ignored); // the bytes go back where they were
      }
    return false;
    }
  syncDir(dirOf(base));
  return true;
  }

bool rotateGenerations(const std::string& path, std::string& error) {
  if(!exists(path))
    return true;
  const std::string stage = path + ".1.tmp";
  if(!copyToStage(path, stage, error))
    return false;
  if(!shiftGenerations(path, 1, error) || !renameFile(stage, path + ".1", error)) {
    removeFile(stage);
    return false;
    }
  syncDir(dirOf(path));
  return true;
  }

bool renameFile(const std::string& from, const std::string& to, std::string& error) {
  std::error_code ec;
  fs::rename(fs::path(from), fs::path(to), ec);
  if(ec) {
    error = "cannot rename " + from + " to " + to + ": " + ec.message();
    return false;
    }
  return true;
  }

void removeFile(const std::string& path) {
  std::error_code ec;
  fs::remove(fs::path(path), ec);
  }

// --- save games ---

namespace {
struct ZipFile {
  std::FILE*     file = nullptr;
  mz_zip_archive zip  = {};
  bool           open = false;

  static size_t readFunc(void* opaque, mz_uint64 ofs, void* buf, size_t n) {
    auto* f = static_cast<std::FILE*>(opaque);
#if defined(_WIN32)
    if(_fseeki64(f, int64_t(ofs), SEEK_SET) != 0)
      return 0;
#else
    if(fseeko(f, off_t(ofs), SEEK_SET) != 0)
      return 0;
#endif
    return std::fread(buf, 1, n, f);
    }

  explicit ZipFile(const std::string& path) {
    file = std::fopen(path.c_str(), "rb");
    if(file == nullptr)
      return;
    std::error_code ec;
    const auto      size = fs::file_size(fs::path(path), ec);
    if(ec)
      return;
    zip.m_pRead      = readFunc;
    zip.m_pIO_opaque = file;
    zip.m_zip_type   = MZ_ZIP_TYPE_USER;
    open             = mz_zip_reader_init(&zip, size, 0) != 0;
    }
  ~ZipFile() {
    if(open)
      mz_zip_reader_end(&zip);
    if(file != nullptr)
      std::fclose(file);
    }

  // as Serialize::setEntry: an entry counts only if it exists and is not empty
  bool has(const char* name) {
    mz_uint32 id = 0;
    if(!mz_zip_reader_locate_file_v2(&zip, name, nullptr, 0, &id))
      return false;
    mz_zip_archive_file_stat st = {};
    return mz_zip_reader_file_stat(&zip, id, &st) && st.m_uncomp_size > 0;
    }

  bool get(const char* name, std::string& out) {
    out.clear();
    size_t size = 0;
    void*  p    = mz_zip_reader_extract_file_to_heap(&zip, name, &size, 0);
    if(p == nullptr)
      return false;
    out.assign(static_cast<const char*>(p), size);
    mz_free(p);
    return !out.empty();
    }
  };
}

bool parseHeader(std::string_view header, SaveInfo& out) {
  out.parsed = false;
  try {
    MapBytes in{std::string(header)};
    if(in.readRaw(sizeof(saveTag)) != std::string(saveTag, sizeof(saveTag)))
      return false;
    in.read(out.version, out.name, out.world);
    if(out.version <= 38)
      return false; // std::tm of the writing compiler, size unknown
    for(auto& v : out.pcTime)
      in.read(v);
    int64_t wrldTime  = 0;
    uint8_t isGothic2 = 0;
    in.read(wrldTime, out.playTime, isGothic2);
    uint16_t wss = 0;
    in.read(wss);
    out.worlds.resize(wss);
    for(auto& w : out.worlds)
      in.read(w);
    out.parsed = true;
    }
  catch(const std::exception&) {
    out.worlds.clear();
    }
  return out.parsed;
  }

bool validateSave(const std::string& savPath) {
  ZipFile z(savPath);
  return z.open && mz_zip_validate_archive(&z.zip, 0) != 0;
  }

SaveInfo readSave(const std::string& savPath) {
  SaveInfo ret;
  ZipFile  z(savPath);
  if(!z.open)
    return ret;
  std::string header;
  if(!z.get("header", header))
    return ret;
  ret.readable    = true;
  ret.fingerprint = MapSidecar::fnv1a64(header);
  parseHeader(header, ret);
  for(auto sec : {SecFog, SecPins, SecZones, SecNpcs, SecChests}) {
    const char* e = zipEntryOf(sec);
    if(z.has(e))
      ret.present.insert(e);
    }
  if(ret.present.count("game/mappins") > 0)
    ret.hasPins = z.get("game/mappins", ret.pins);
  return ret;
  }

uint64_t pinsDigest(std::string_view pins) {
  std::map<std::string, std::string> worlds; // lower-case world -> its records
  try {
    MapBytes in{std::string(pins)};
    uint32_t count = 0;
    if(!pins.empty())
      in.read(count);
    for(uint32_t i = 0; i < count; ++i) {
      std::string name;
      uint32_t    n = 0;
      in.read(name, n);
      for(auto& c : name)
        if(c >= 'A' && c <= 'Z')
          c = char(c - 'A' + 'a');
      MapBytes rec;
      for(uint32_t r = 0; r < n; ++r) {
        float       x = 0, z = 0;
        uint8_t     type = 0;
        std::string label;
        in.read(x, z, type, label);
        rec.write(x, z, type, label);
        }
      if(n > 0)
        worlds[name] += rec.bytes();
      }
    }
  catch(const std::exception&) {
    return MapSidecar::fnv1a64(pins);
    }
  MapBytes canon;
  for(auto& [name, rec] : worlds) {
    canon.write(name);
    canon.writeRaw(rec);
    }
  return MapSidecar::fnv1a64(canon.bytes());
  }

namespace {
struct PinRec {
  float       x = 0, z = 0;
  uint8_t     type = 0;
  std::string label;

  bool operator==(const PinRec& o) const {
    // bitwise: the same pin read from two files has the same bytes
    return std::memcmp(&x, &o.x, sizeof(x)) == 0 && std::memcmp(&z, &o.z, sizeof(z)) == 0 && type == o.type &&
           label == o.label;
    }
  };
struct PinWorld {
  std::string         name;
  std::vector<PinRec> pins;
  };
}

// pins as MapPins::load reads them: an unknown type is a note, the label is clamped, a pin off the map is dropped.
// A world's pins past maxPerWorld go to over instead (nullptr: they are counted only).
static void addPins(std::string_view payload, std::map<std::string, PinWorld>& worlds, size_t maxPerWorld,
                    size_t& dropped, std::map<std::string, PinWorld>* over) {
  try {
    MapBytes in{std::string(payload)};
    uint32_t count = 0;
    if(!payload.empty())
      in.read(count);
    for(uint32_t i = 0; i < count; ++i) {
      std::string name;
      uint32_t    n = 0;
      in.read(name, n);
      const auto key = MapPins::key(name);
      auto&      w   = worlds[key];
      if(w.name.empty())
        w.name = name;
      for(uint32_t r = 0; r < n; ++r) {
        PinRec p;
        in.read(p.x, p.z, p.type, p.label);
        if(!std::isfinite(p.x) || !std::isfinite(p.z))
          continue;
        if(p.type >= uint8_t(MapPins::Type::Count))
          p.type = uint8_t(MapPins::Type::Note);
        p.label = MapPins::clampLabel(p.label);
        if(std::find(w.pins.begin(), w.pins.end(), p) != w.pins.end())
          continue;
        if(w.pins.size() < maxPerWorld) {
          w.pins.push_back(std::move(p));
          continue;
          }
        if(over != nullptr) {
          auto& o = (*over)[key];
          if(o.name.empty())
            o.name = name;
          if(std::find(o.pins.begin(), o.pins.end(), p) != o.pins.end())
            continue;
          o.pins.push_back(std::move(p));
          }
        ++dropped;
        }
      }
    }
  catch(const std::exception&) {
    // damaged: keep the pins read so far
    }
  }

static std::string writePins(const std::map<std::string, PinWorld>& worlds) {
  uint32_t used = 0;
  for(auto& [key, w] : worlds)
    if(!w.pins.empty())
      ++used;
  MapBytes out;
  out.write(used);
  for(auto& [key, w] : worlds) {
    if(w.pins.empty())
      continue;
    out.write(w.name, uint32_t(w.pins.size()));
    for(auto& p : w.pins)
      out.write(p.x, p.z, p.type, p.label);
    }
  return out.take();
  }

std::string mergePins(std::string_view a, std::string_view b, size_t* dropped, std::string* overflow) {
  std::map<std::string, PinWorld> worlds, over;
  size_t                          n = 0;
  addPins(a, worlds, MapPins::MaxPerWorld, n, &over);
  addPins(b, worlds, MapPins::MaxPerWorld, n, &over);
  if(dropped != nullptr)
    *dropped = n;
  if(overflow != nullptr)
    *overflow = n > 0 ? writePins(over) : std::string();
  return writePins(worlds);
  }

std::string unionPins(std::string_view a, std::string_view b) {
  std::map<std::string, PinWorld> worlds;
  size_t                          n = 0;
  addPins(a, worlds, size_t(-1), n, nullptr);
  addPins(b, worlds, size_t(-1), n, nullptr);
  return writePins(worlds);
  }

PinOverlap pinOverlap(std::string_view a, std::string_view b) {
  std::map<std::string, PinWorld> wa, wb;
  size_t                          over = 0;
  addPins(a, wa, size_t(-1), over, nullptr);
  addPins(b, wb, size_t(-1), over, nullptr);
  PinOverlap ret;
  for(auto& [key, w] : wa)
    ret.a += w.pins.size();
  for(auto& [key, w] : wb) {
    ret.b += w.pins.size();
    auto it = wa.find(key);
    if(it == wa.end())
      continue;
    for(auto& p : w.pins)
      if(std::find(it->second.pins.begin(), it->second.pins.end(), p) != it->second.pins.end())
        ++ret.shared;
    }
  return ret;
  }

// --- binding ---

std::string encodeBind(const Bind& b) {
  MapBytes out;
  out.write(b.fingerprint, b.playTime, b.name, b.world, uint32_t(b.worlds.size()));
  for(auto& w : b.worlds)
    out.write(w);
  out.write(b.writer, b.unixTime, b.slot, b.playthroughId, b.playthroughRevision, b.pinsDigest);
  return out.take();
  }

bool decodeBind(std::string_view payload, Bind& out) {
  try {
    MapBytes in{std::string(payload)};
    uint32_t n = 0;
    in.read(out.fingerprint, out.playTime, out.name, out.world, n);
    if(n > 1024)
      return false;
    out.worlds.resize(n);
    for(auto& w : out.worlds)
      in.read(w);
    in.read(out.writer, out.unixTime, out.slot, out.playthroughId, out.playthroughRevision, out.pinsDigest);
    // newer minor versions append fields: ignore the rest
    return true;
    }
  catch(const std::exception&) {
    return false;
    }
  }

const char* stateId(SidecarState s) {
  switch(s) {
    case SidecarState::Bound:
      return "bound";
    case SidecarState::None:
      return "none";
    case SidecarState::StaleAdoptable:
      return "stale-adoptable";
    case SidecarState::StaleForeign:
      return "stale-foreign";
    case SidecarState::Unreadable:
      return "unreadable";
    }
  return "unreadable";
  }

// the save was written after the sidecar (its local pcTime against the sidecar's unix time); a day of slack
// for time zones and clock changes. Unknown times pass: the other checks decide.
static bool savedAfter(const SaveInfo& sav, uint64_t unixTime) {
  if(unixTime == 0)
    return true;
  std::tm t           = {};
  t.tm_sec            = sav.pcTime[0];
  t.tm_min            = sav.pcTime[1];
  t.tm_hour           = sav.pcTime[2];
  t.tm_mday           = sav.pcTime[3];
  t.tm_mon            = sav.pcTime[4];
  t.tm_year           = sav.pcTime[5];
  t.tm_isdst          = -1;
  const std::time_t v = std::mktime(&t);
  if(v == std::time_t(-1))
    return true;
  return int64_t(v) + 24 * 3600 >= int64_t(unixTime);
  }

SidecarState decideState(const SaveInfo& sav, const MapSidecar::File& sidecar, const Bind* bind) {
  if(sidecar.status == MapSidecar::Status::Missing)
    return SidecarState::None;
  if(sidecar.status != MapSidecar::Status::Ok || bind == nullptr || !sav.readable)
    return SidecarState::Unreadable;
  if(bind->fingerprint == sav.fingerprint)
    return SidecarState::Bound;
  const bool prefix = bind->worlds.size() <= sav.worlds.size() &&
                      std::equal(bind->worlds.begin(), bind->worlds.end(), sav.worlds.begin());
  if(sav.parsed && sav.playTime >= bind->playTime && prefix && savedAfter(sav, bind->unixTime))
    return SidecarState::StaleAdoptable;
  return SidecarState::StaleForeign;
  }

// --- playthrough file ---

namespace {
struct PlaythroughFile {
  MapSidecar::Status               status = MapSidecar::Status::Missing;
  bool                             valid  = false; // Ok and its "pt" section names the id
  bool                             damaged = false;
  uint32_t                         revision = 0;
  bool                             hasPins = false, hasWaypoint = false;
  std::string                      pins, waypoint;
  std::vector<MapSidecar::Section> keep;
  };
}

static PlaythroughFile readPlaythrough(std::string_view dir, std::string_view id) {
  PlaythroughFile ret;
  std::string     bytes;
  switch(readFileEx(playthroughPath(dir, id), bytes)) {
    case ReadResult::Missing:
      return ret;
    case ReadResult::Error:
      // exists but cannot be read: never treated as missing, moved to .damaged before a write
      ret.status  = MapSidecar::Status::Unreadable;
      ret.damaged = true;
      return ret;
    case ReadResult::Ok:
      break;
    }
  auto f     = MapSidecar::decode(bytes);
  ret.status = f.status;
  if(f.status != MapSidecar::Status::Ok) {
    ret.damaged = f.status == MapSidecar::Status::Unreadable;
    return ret;
    }
  auto* pt = findKnown(f, SecPt);
  try {
    if(pt == nullptr)
      throw std::runtime_error("no pt section");
    MapBytes    in{pt->payload};
    std::string fid, writer;
    uint64_t    time = 0;
    in.read(fid, writer, time, ret.revision);
    if(fid != id)
      throw std::runtime_error("id mismatch");
    }
  catch(const std::exception&) {
    ret.damaged = true;
    return ret;
    }
  ret.valid = true;
  if(auto* s = findKnown(f, SecPins)) {
    ret.hasPins = true;
    ret.pins    = s->payload;
    }
  if(auto* s = findKnown(f, SecWaypoint)) {
    ret.hasWaypoint = true;
    ret.waypoint    = s->payload;
    }
  ret.keep = unknownToKeep(f, isPlaythroughId);
  // pins of a newer version only (a newer build): not damaged, they are kept
  const bool newerPins = std::any_of(ret.keep.begin(), ret.keep.end(), [](const MapSidecar::Section& s) {
    return s.id.rfind(std::string(SecPins) + "~v", 0) == 0;
    });
  ret.damaged = f.dropped > 0 || (!ret.hasPins && !newerPins);
  return ret;
  }

bool writePlaythrough(Playthrough& pt, std::string_view pins, std::string_view waypoint, std::string_view writer,
                      std::string& error) {
  pt.warning.clear();
  if(pt.readOnly) {
    error = "playthrough file of a newer build: not written";
    return false;
    }
  if(!isValidPlaythroughId(pt.id)) {
    error = "invalid playthrough id";
    return false;
    }
  const auto path = playthroughPath(pt.dir, pt.id);
  const auto now  = unixNow();
  if(pt.damaged && exists(path)) {
    // a rename keeps the bytes even if the file cannot be read
    if(!keepAside(path, ".damaged", false, error))
      return false;
    }
  pt.damaged = false;
  if(exists(path)) {
    if(pt.backup) {
      // pins were merged into it at load: the file as it was stays as .bak; no copy, no write
      if(!keepAside(path, ".bak", true, error))
        return false;
      }
    if(pt.rotated == 0 || now < pt.rotated || now - pt.rotated >= RotateSeconds) {
      std::string err;
      if(rotateGenerations(path, err))
        pt.rotated = now;
      else
        pt.warning = "generations not rotated: " + err;
      }
    }
  else if(pt.rotated == 0) {
    pt.rotated = now; // nothing to keep yet
    }
  pt.backup = false;

  MapBytes head;
  head.write(pt.id, writer, now, pt.revision + 1);
  std::vector<MapSidecar::Section> sec;
  sec.push_back({std::string(SecPt), 1, 0, head.take()});
  sec.push_back({std::string(SecPins), 1, MapSidecar::KeepIfUnknown, std::string(pins)});
  sec.push_back({std::string(SecWaypoint), 1, MapSidecar::KeepIfUnknown, std::string(waypoint)});
  for(auto k : pt.keep) {
    if(isPlaythroughId(k.id) && k.version > 1)
      k.id = versionedId(k.id, k.version); // never two sections with one id
    addUnique(sec, std::move(k));
    }
  if(!writeFileAtomic(path, MapSidecar::encode(sec), error))
    return false;
  ++pt.revision;
  return true;
  }

// --- load ---

const char* pinSourceId(PinSource s) {
  switch(s) {
    case PinSource::PlaythroughFile:
      return "playthrough file";
    case PinSource::ZipSeed:
      return "zip seed";
    case PinSource::LegacySeed:
      return "legacy seed";
    case PinSource::LegacyUnion:
      return "legacy union";
    case PinSource::AdoptedStale:
      return "adopted stale";
    case PinSource::OlderFile:
      return "older file merged";
    case PinSource::Empty:
      return "empty";
    }
  return "empty";
  }

static bool isSlotFile(const std::string& name) {
  static const std::string_view pre = "save_slot_", post = ".sav";
  if(name.size() <= pre.size() + post.size() || name.compare(0, pre.size(), pre) != 0 ||
     name.compare(name.size() - post.size(), post.size(), post) != 0)
    return false;
  for(size_t i = pre.size(); i < name.size() - post.size(); ++i)
    if(name[i] < '0' || name[i] > '9')
      return false;
  return true;
  }

// the slot saves of the dir other than self
template<class F>
static void forEachSlot(const std::string& dir, const std::string& self, F f) {
  std::error_code ec;
  for(fs::directory_iterator it(fs::path(dir.empty() ? std::string(".") : dir), ec), end; !ec && it != end; it.increment(ec)) {
    const std::string n = it->path().filename().string();
    if(n != self && isSlotFile(n))
      f(n);
    }
  }

// the sidecar-less save (or the loaded one) with pins and the highest playtime; tie: newer pcTime, then name
static bool legacySeed(const std::string& savPath, const SaveInfo& loaded, std::string& pins, std::string& slot) {
  const std::string dir    = dirOf(savPath);
  const std::string self   = fileNameOf(savPath);
  bool              found  = false;
  auto              rank   = [](const SaveInfo& s, const std::string& name) {
    return std::make_tuple(s.playTime, s.pcTime[5], s.pcTime[4], s.pcTime[3], s.pcTime[2], s.pcTime[1], s.pcTime[0],
                                          name);
    };
  decltype(rank(loaded, self)) best;
  auto consider = [&](const SaveInfo& s, const std::string& name) {
    if(!s.parsed || !s.hasPins)
      return;
    auto r = rank(s, name);
    if(!found || r > best) {
      found = true;
      best  = r;
      pins  = s.pins;
      slot  = name;
      }
    };
  consider(loaded, self);
  forEachSlot(dir, self, [&](const std::string& n) {
    if(!exists(sidecarPath(dir + n)))
      consider(readSave(dir + n), n);
    });
  return found;
  }

// What a save gives to the legacy playthrough: a sidecar-less save its game/mappins, a save bound to "legacy"
// its game/mappins, and every readable sidecar its legacypins section (the pins of older saves of that slot,
// whichever playthrough wrote over them). bound: the sidecar names "legacy"; rev: then its playthrough revision.
static bool legacyContribution(const std::string& path, const SaveInfo& s, std::string& pins, bool& bound,
                               uint32_t& rev) {
  bound = false;
  rev   = 0;
  pins.clear();
  std::string bytes;
  switch(readFileEx(sidecarPath(path), bytes)) {
    case ReadResult::Missing:
      pins = s.hasPins ? s.pins : std::string();
      return s.hasPins;
    case ReadResult::Error:
      return false;
    case ReadResult::Ok:
      break;
    }
  const auto f = MapSidecar::decode(bytes);
  Bind       b;
  auto*      bs = findKnown(f, SecBind);
  bound         = bs != nullptr && decodeBind(bs->payload, b) && b.playthroughId == LegacyId;
  bool any      = false;
  if(bound) {
    rev = b.playthroughRevision;
    if(b.fingerprint == s.fingerprint && s.readable && s.hasPins) {
      pins = s.pins;
      any  = true;
      }
    }
  if(auto* lp = findKnown(f, SecLegacyPins)) {
    pins = unionPins(pins, lp->payload);
    any  = true;
    }
  return any;
  }

// playthrough_legacy damaged or lost while saves use it: the union of every legacy save's pins; maxRev: the
// highest revision a legacy-bound save names
static size_t legacyUnion(const std::string& savPath, const SaveInfo& loaded, std::string& pins, uint32_t& maxRev,
                          size_t& dropped) {
  const std::string dir   = dirOf(savPath);
  const std::string self  = fileNameOf(savPath);
  size_t            n     = 0;
  std::string       p;
  pins.clear();
  maxRev  = 0;
  dropped = 0;
  auto add = [&](const std::string& path, const SaveInfo& s) {
    bool     bound = false;
    uint32_t rev   = 0;
    if(legacyContribution(path, s, p, bound, rev) && !p.empty()) {
      size_t over = 0;
      pins        = mergePins(pins, p, &over);
      dropped += over;
      ++n;
      }
    if(bound)
      maxRev = std::max(maxRev, rev);
    };
  add(savPath, loaded);
  forEachSlot(dir, self, [&](const std::string& name) { add(dir + name, readSave(dir + name)); });
  return n;
  }

// any save of the dir bound to the legacy playthrough: then playthrough_legacy.ogmap existed
static bool legacyBoundExists(const std::string& savPath) {
  const std::string dir   = dirOf(savPath);
  bool              found = false;
  forEachSlot(dir, std::string(), [&](const std::string& name) {
    if(found || !exists(sidecarPath(dir + name)))
      return;
    std::string p;
    bool        bound = false;
    uint32_t    rev   = 0;
    legacyContribution(dir + name, SaveInfo(), p, bound, rev);
    found = bound;
    });
  return found;
  }

LoadPlan planNewGame(std::string_view dir) {
  LoadPlan p;
  p.playthrough.dir = std::string(dir);
  p.playthrough.id  = newPlaythroughId();
  p.pinSource       = PinSource::Empty;
  p.log             = "mapstorage: new game: playthrough=" + p.playthrough.id + " pins=empty";
  return p;
  }

LoadPlan planLoad(const std::string& savPath) {
  LoadPlan p;
  const auto sav  = readSave(savPath);
  const auto dir  = dirOf(savPath);

  MapSidecar::File sidecar;
  {
  std::string bytes;
  switch(readFileEx(sidecarPath(savPath), bytes)) {
    case ReadResult::Ok:
      sidecar = MapSidecar::decode(bytes);
      break;
    case ReadResult::Missing:
      sidecar.status = MapSidecar::Status::Missing;
      break;
    case ReadResult::Error:
      sidecar.status = MapSidecar::Status::Unreadable; // exists: never treated as missing
      break;
    }
  }
  Bind  bind;
  bool  hasBind = false;
  if(auto* b = findKnown(sidecar, SecBind))
    hasBind = decodeBind(b->payload, bind);
  p.state = decideState(sav, sidecar, hasBind ? &bind : nullptr);

  // adoptable by the header, but its pins share none with the playthrough file: another game after all (a copy
  // of another player's slot); its pins never go into that file
  const bool      named    = isValidPlaythroughId(bind.playthroughId);
  bool            disjoint = false;
  PlaythroughFile pf;
  if((p.state == SidecarState::Bound || p.state == SidecarState::StaleAdoptable) && named)
    pf = readPlaythrough(dir, bind.playthroughId);
  if(p.state == SidecarState::StaleAdoptable && named && pf.valid && pf.hasPins && sav.hasPins &&
     pinsDigest(sav.pins) != bind.pinsDigest) {
    const auto o = pinOverlap(pf.pins, sav.pins);
    if(o.a > 0 && o.b > 0 && o.shared == 0) {
      p.state  = SidecarState::StaleForeign;
      disjoint = true;
      }
    }

  const bool bound = p.state == SidecarState::Bound;
  const bool adopt = p.state == SidecarState::StaleAdoptable;
  if(bound || adopt) {
    for(auto& s : sidecar.sections) {
      if(!isKnownSidecar(s) || s.id == SecBind || p.apply.count(s.id) > 0)
        continue;
      const char* entry = zipEntryOf(s.id);
      if(adopt && entry != nullptr && sav.present.count(entry) > 0)
        continue; // the newer writer's entry wins
      p.apply[s.id] = s.payload;
      }
    p.keep = unknownToKeep(sidecar, isSidecarId);
    }

  // shared data: the playthrough of the sidecar; old saves (no sidecar): the legacy playthrough; a sidecar that
  // cannot be used (unreadable, another game): the playthrough of this save, its id from the save's fingerprint
  // (a new one seeded with the save's own pins the first time, the same file on every later load)
  const bool  linked = (bound || adopt) && named;
  const bool  legacy = !linked && p.state == SidecarState::None;
  const bool  fresh  = !linked && !legacy;
  std::string id     = linked ? bind.playthroughId : legacy ? std::string(LegacyId) : playthroughIdOf(sav.fingerprint);
  if(!linked)
    pf = readPlaythrough(dir, id);
  p.playthrough.dir      = dir;
  p.playthrough.id       = id;
  p.playthrough.revision = linked ? std::max(pf.revision, bind.playthroughRevision) : pf.revision;
  p.playthrough.keep     = pf.keep;
  p.playthrough.damaged  = pf.damaged;
  p.playthrough.readOnly = pf.status == MapSidecar::Status::NewerMajor;

  const bool fileOk = pf.valid && pf.hasPins;
  auto fromZip = [&]() {
    p.pinSource = sav.hasPins ? PinSource::ZipSeed : PinSource::Empty;
    p.hasPins   = sav.hasPins;
    p.pins      = sav.pins;
    };

  // a union over the limit: the file's pins come first (and stay in the .bak), the save's pins left out go into
  // the legacypins of the next save's sidecar
  std::string overflow;
  if(adopt && sav.hasPins && pinsDigest(sav.pins) != bind.pinsDigest) {
    // another writer changed the pins: never replace the shared set, add to it (a wrong extra pin costs a click,
    // a lost one cannot be undone); the file as it was is kept as .bak
    p.pinSource          = PinSource::AdoptedStale;
    p.hasPins            = true;
    p.pins = mergePins(fileOk ? std::string_view(pf.pins) : std::string_view(), sav.pins, &p.pinsDropped, &overflow);
    p.playthrough.backup = pf.valid;
    }
  else if(fileOk && linked && pf.revision < bind.playthroughRevision) {
    // the file is older than this save (a backup put back): add the save's pins, keep the file as .bak
    p.pinSource          = PinSource::OlderFile;
    p.hasPins            = true;
    p.pins =
        mergePins(pf.pins, sav.hasPins ? std::string_view(sav.pins) : std::string_view(), &p.pinsDropped, &overflow);
    p.playthrough.backup = true;
    }
  else if(fileOk) {
    p.pinSource = PinSource::PlaythroughFile;
    p.hasPins   = true;
    p.pins      = pf.pins;
    }
  else if(id == LegacyId && (pf.status != MapSidecar::Status::Missing || linked || legacyBoundExists(savPath))) {
    // playthrough_legacy damaged or lost while saves use it: all their pins, at the revision they know of
    std::string pins;
    uint32_t    maxRev     = 0;
    p.seedCount            = legacyUnion(savPath, sav, pins, maxRev, p.pinsDropped);
    p.pinSource            = p.seedCount > 0 ? PinSource::LegacyUnion : PinSource::Empty;
    p.hasPins              = p.seedCount > 0;
    p.pins                 = std::move(pins);
    p.playthrough.revision = std::max(p.playthrough.revision, maxRev);
    }
  else if(legacy) {
    std::string pins, slot;
    if(legacySeed(savPath, sav, pins, slot)) {
      p.pinSource = PinSource::LegacySeed;
      p.seedSlot  = slot;
      p.hasPins   = true;
      p.pins      = std::move(pins);
      }
    }
  else {
    fromZip();
    }
  if(!overflow.empty()) {
    auto it = std::find_if(p.keep.begin(), p.keep.end(), [](const MapSidecar::Section& k) {
      return k.id == SecLegacyPins && k.version <= 1;
      });
    if(it != p.keep.end())
      it->payload = unionPins(it->payload, overflow);
    else
      p.keep.push_back({std::string(SecLegacyPins), 1, MapSidecar::KeepIfUnknown, std::move(overflow)});
    }
  if(pf.valid && pf.hasWaypoint) {
    p.hasWaypoint = true;
    p.waypoint    = pf.waypoint;
    }

  p.log = "mapstorage: load " + fileNameOf(savPath) + ": sidecar=" + stateId(p.state) + " playthrough=" + id +
          " pins=" + pinSourceId(p.pinSource);
  if(p.pinSource == PinSource::LegacySeed)
    p.log += " from " + p.seedSlot;
  if(p.pinSource == PinSource::LegacyUnion)
    p.log += " of " + std::to_string(p.seedCount) + " saves";
  if(fresh)
    p.log += pf.status == MapSidecar::Status::Missing ? " (new playthrough)" : " (playthrough of this save)";
  if(disjoint)
    p.log += "; no pin in common with playthrough " + bind.playthroughId + ": another game, that file is left alone";
  if(p.pinsDropped > 0)
    p.log += "; " + std::to_string(p.pinsDropped) + " merged pin(s) over " + std::to_string(MapPins::MaxPerWorld) +
             " per world left out" +
             (p.pinSource == PinSource::LegacyUnion ? " (they stay in their saves)"
                                                    : " (kept in the next save's legacypins)");
  if(p.playthrough.backup)
    p.log += "; the playthrough file is kept as .bak on the next write";
  if(pf.status == MapSidecar::Status::NewerMajor)
    p.log += "; playthrough file of a newer build, read-only";
  else if(pf.damaged)
    p.log += "; playthrough file damaged, kept as .damaged on the next write";
  if(sidecar.dropped > 0)
    p.log += "; " + std::to_string(sidecar.dropped) + " damaged sidecar section(s) ignored";
  return p;
  }

// --- save ---

bool commitSave(const SaveRequest& req, Playthrough& pt, std::string& log, std::string* warning) {
  auto fail = [&](const std::string& why) {
    log = "mapstorage: " + why + "; " + fileNameOf(req.savPath) + " is unchanged";
    removeFile(req.tmpPath);
    return false;
    };
  // the new save on the disk and complete before it replaces the old one
  if(!syncFile(req.tmpPath))
    return fail("the new save " + req.tmpPath + " cannot be flushed to the disk");
  const auto tmp = readSave(req.tmpPath);
  if(!tmp.readable || !tmp.parsed || !validateSave(req.tmpPath))
    return fail("the new save " + req.tmpPath + " cannot be read back");
  log = "mapstorage: saved " + fileNameOf(req.savPath) + ": playthrough=" + pt.id;

  std::string warn, err;
  auto        addWarn = [&](const std::string& w) {
    warn += (warn.empty() ? "" : "; ") + w;
    log += "; " + w;
    };
  if(writePlaythrough(pt, req.pins, req.waypoint, req.writer, err)) {
    log += " rev=" + std::to_string(pt.revision);
    if(!pt.warning.empty())
      addWarn(pt.warning);
    }
  else {
    addWarn("playthrough file not written (" + err + ")");
    }

  Bind b;
  b.fingerprint         = tmp.fingerprint;
  b.playTime            = tmp.playTime;
  b.name                = tmp.name;
  b.world               = tmp.world;
  b.worlds              = tmp.worlds;
  b.writer              = req.writer;
  b.unixTime            = unixNow();
  b.slot                = fileNameOf(req.savPath);
  b.playthroughId       = pt.id;
  b.playthroughRevision = pt.revision;
  b.pinsDigest          = pinsDigest(tmp.hasPins ? std::string_view(tmp.pins) : std::string_view());

  // the sidecar in the slot now: bound to the save it replaces (written over), damaged (copied to .damaged
  // first), or of another save (kept as .stale); none: the slot's pins so far go into legacypins
  const auto  side      = sidecarPath(req.savPath);
  bool        staleSide = false, damagedSide = false, hasLegacy = false;
  std::string legacyPins;
  std::vector<MapSidecar::Section> legacyNewer;
  const auto  cur = readSave(req.savPath);
  if(exists(side)) {
    std::string      bytes;
    MapSidecar::File f;
    if(readFileEx(side, bytes) == ReadResult::Ok)
      f = MapSidecar::decode(bytes);
    else
      f.status = MapSidecar::Status::Unreadable;
    Bind       old;
    auto*      ob    = findKnown(f, SecBind);
    const bool okOld = ob != nullptr && decodeBind(ob->payload, old);
    staleSide        = !(f.status == MapSidecar::Status::Ok && okOld && cur.readable && old.fingerprint == cur.fingerprint);
    damagedSide      = !staleSide && f.dropped > 0;
    if(auto* lp = findKnown(f, SecLegacyPins)) {
      hasLegacy  = true;
      legacyPins = lp->payload;
      }
    for(auto& o : f.sections)
      if(o.id == SecLegacyPins && o.version > 1)
        legacyNewer.push_back({versionedId(o.id, o.version), o.version, o.flags, o.payload}); // a newer build's
    // the sidecar of another save (stale, foreign, unreadable): the slot's pins may be an older build's, written
    // after that sidecar. Unless they are the pins the sidecar recorded, they go into legacypins too.
    if(staleSide && cur.readable && cur.hasPins && (!okOld || pinsDigest(cur.pins) != old.pinsDigest)) {
      hasLegacy  = true;
      legacyPins = unionPins(legacyPins, cur.pins);
      }
    }
  else if(cur.readable && cur.hasPins) {
    hasLegacy  = true;
    legacyPins = cur.pins;
    }

  std::vector<MapSidecar::Section> sec;
  sec.push_back({std::string(SecBind), 1, 0, encodeBind(b)});
  for(auto& s : req.sections)
    addUnique(sec, s);
  for(auto k : req.keep) {
    if(k.id == SecLegacyPins && k.version <= 1) {
      hasLegacy  = true;
      legacyPins = unionPins(legacyPins, k.payload);
      continue;
      }
    if((isSidecarId(k.id) || k.id == SecLegacyPins) && k.version > 1)
      k.id = versionedId(k.id, k.version); // never two sections with one id; a newer legacypins is never read as v1
    addUnique(sec, std::move(k));
    }
  if(hasLegacy)
    addUnique(sec, {std::string(SecLegacyPins), 1, MapSidecar::KeepIfUnknown, legacyPins});
  for(auto& k : legacyNewer)
    addUnique(sec, std::move(k));

  bool writeSide = true;
  if(damagedSide && !keepAside(side, ".damaged", true, err)) {
    writeSide = false; // never overwrite it without the copy
    addWarn("sidecar not written, its damaged copy failed (" + err + ")");
    }
  const auto sideTmp = side + ".tmp";
  bool       sideOk  = writeSide && writeFileRaw(sideTmp, MapSidecar::encode(sec), err);
  if(writeSide && !sideOk)
    addWarn("sidecar not written (" + err + ")");

  if(!renameFile(req.tmpPath, req.savPath, err)) {
    removeFile(sideTmp);
    return fail(err);
    }
  if(sideOk && staleSide) {
    if(keepAside(side, ".stale", false, err)) {
      log += "; previous sidecar of another save kept as " + fileNameOf(side) + ".stale";
      }
    else {
      sideOk = false; // the old one stays in place
      removeFile(sideTmp);
      addWarn("sidecar not written, the previous one cannot be kept as .stale (" + err + ")");
      }
    }
  if(sideOk && !renameFile(sideTmp, side, err)) {
    removeFile(sideTmp);
    addWarn("sidecar not written (" + err + ")");
    }
  syncDir(dirOf(req.savPath));
  if(warning != nullptr)
    *warning = warn;
  return true;
  }
}
