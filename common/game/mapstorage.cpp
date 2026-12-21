#include "mapstorage.h"

#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES // miniz would #define crc32, which clashes with MapSidecar::crc32
#include <miniz.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <random>
#include <system_error>
#include <tuple>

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

// sections this build reads, all at version 1
static bool isKnownSidecar(const MapSidecar::Section& s) {
  return s.version <= 1 && (s.id == SecBind || s.id == SecFog || s.id == SecZones || s.id == SecNpcs ||
                            s.id == SecChests || s.id == SecMapItems || s.id == SecHints);
  }

static bool isKnownPlaythrough(const MapSidecar::Section& s) {
  return s.version <= 1 && (s.id == SecPt || s.id == SecPins || s.id == SecWaypoint);
  }

static std::vector<MapSidecar::Section> unknownToKeep(const MapSidecar::File& f, bool (*known)(const MapSidecar::Section&)) {
  std::vector<MapSidecar::Section> ret;
  for(auto& s : f.sections)
    if(!known(s) && (s.flags & MapSidecar::KeepIfUnknown) != 0)
      ret.push_back(s);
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

bool exists(const std::string& path) {
  std::error_code ec;
  return fs::is_regular_file(fs::path(path), ec);
  }

bool readFile(const std::string& path, std::string& out) {
  out.clear();
  std::FILE* f = std::fopen(path.c_str(), "rb");
  if(f == nullptr)
    return false;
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
  std::fclose(f);
  return ok;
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
  ok = _commit(_fileno(f)) == 0 && ok;
#else
  ok = ::fsync(fileno(f)) == 0 && ok;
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

SidecarState decideState(const SaveInfo& sav, const MapSidecar::File& sidecar, const Bind* bind) {
  if(sidecar.status == MapSidecar::Status::Missing)
    return SidecarState::None;
  if(sidecar.status != MapSidecar::Status::Ok || bind == nullptr || !sav.readable)
    return SidecarState::Unreadable;
  if(bind->fingerprint == sav.fingerprint)
    return SidecarState::Bound;
  const bool prefix = bind->worlds.size() <= sav.worlds.size() &&
                      std::equal(bind->worlds.begin(), bind->worlds.end(), sav.worlds.begin());
  if(sav.parsed && sav.playTime >= bind->playTime && prefix)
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
  if(!readFile(playthroughPath(dir, id), bytes))
    return ret;
  auto f     = MapSidecar::decode(bytes);
  ret.status = f.status;
  if(f.status != MapSidecar::Status::Ok) {
    ret.damaged = f.status == MapSidecar::Status::Unreadable;
    return ret;
    }
  auto* pt = MapSidecar::find(f, SecPt);
  try {
    if(pt == nullptr || pt->version > 1)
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
  if(auto* s = MapSidecar::find(f, SecPins); s != nullptr && s->version <= 1) {
    ret.hasPins = true;
    ret.pins    = s->payload;
    }
  if(auto* s = MapSidecar::find(f, SecWaypoint); s != nullptr && s->version <= 1) {
    ret.hasWaypoint = true;
    ret.waypoint    = s->payload;
    }
  ret.damaged = f.dropped > 0 || !ret.hasPins;
  ret.keep    = unknownToKeep(f, isKnownPlaythrough);
  return ret;
  }

bool writePlaythrough(Playthrough& pt, std::string_view pins, std::string_view waypoint, std::string_view writer,
                      std::string& error) {
  if(pt.readOnly) {
    error = "playthrough file of a newer build: not written";
    return false;
    }
  if(!isValidPlaythroughId(pt.id)) {
    error = "invalid playthrough id";
    return false;
    }
  const auto path = playthroughPath(pt.dir, pt.id);
  if(pt.damaged && exists(path)) {
    if(!renameFile(path, path + ".damaged", error))
      return false;
    }
  pt.damaged = false;

  MapBytes head;
  head.write(pt.id, writer, unixNow(), pt.revision + 1);
  std::vector<MapSidecar::Section> sec;
  sec.push_back({std::string(SecPt), 1, 0, head.take()});
  sec.push_back({std::string(SecPins), 1, MapSidecar::KeepIfUnknown, std::string(pins)});
  sec.push_back({std::string(SecWaypoint), 1, MapSidecar::KeepIfUnknown, std::string(waypoint)});
  for(auto& k : pt.keep)
    sec.push_back(k);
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
    case PinSource::AdoptedStale:
      return "adopted stale";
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

  std::error_code ec;
  for(fs::directory_iterator it(fs::path(dir.empty() ? std::string(".") : dir), ec), end; !ec && it != end; it.increment(ec)) {
    const std::string n = it->path().filename().string();
    if(n == self || !isSlotFile(n))
      continue;
    if(exists(sidecarPath(dir + n)))
      continue;
    consider(readSave(dir + n), n);
    }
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
  if(readFile(sidecarPath(savPath), bytes))
    sidecar = MapSidecar::decode(bytes);
  else
    sidecar.status = MapSidecar::Status::Missing;
  }
  Bind  bind;
  bool  hasBind = false;
  if(auto* b = MapSidecar::find(sidecar, SecBind))
    hasBind = decodeBind(b->payload, bind);
  p.state = decideState(sav, sidecar, hasBind ? &bind : nullptr);

  const bool bound = p.state == SidecarState::Bound;
  const bool adopt = p.state == SidecarState::StaleAdoptable;
  if(bound || adopt) {
    for(auto& s : sidecar.sections) {
      if(!isKnownSidecar(s) || s.id == SecBind)
        continue;
      const char* entry = zipEntryOf(s.id);
      if(adopt && entry != nullptr && sav.present.count(entry) > 0)
        continue; // the newer writer's entry wins
      p.apply[s.id] = s.payload;
      }
    p.keep = unknownToKeep(sidecar, isKnownSidecar);
    }

  // shared data: the playthrough of the sidecar, else the legacy playthrough
  std::string id = (bound || adopt) && isValidPlaythroughId(bind.playthroughId) ? bind.playthroughId
                                                                                : std::string(LegacyId);
  const bool  legacy = id == LegacyId && !(bound || adopt);
  const auto  pf     = readPlaythrough(dir, id);
  p.playthrough.dir      = dir;
  p.playthrough.id       = id;
  p.playthrough.revision = pf.revision;
  p.playthrough.keep     = pf.keep;
  p.playthrough.damaged  = pf.damaged;
  p.playthrough.readOnly = pf.status == MapSidecar::Status::NewerMajor;

  auto fromFile = [&]() {
    p.pinSource = PinSource::PlaythroughFile;
    p.hasPins   = true;
    p.pins      = pf.pins;
    };
  auto fromZip = [&]() {
    p.pinSource = sav.hasPins ? PinSource::ZipSeed : PinSource::Empty;
    p.hasPins   = sav.hasPins;
    p.pins      = sav.pins;
    };

  if(adopt && sav.hasPins && pinsDigest(sav.pins) != bind.pinsDigest) {
    p.pinSource = PinSource::AdoptedStale;
    p.hasPins   = true;
    p.pins      = sav.pins;
    }
  else if(pf.valid && pf.hasPins) {
    fromFile();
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
  if(pf.valid && pf.hasWaypoint) {
    p.hasWaypoint = true;
    p.waypoint    = pf.waypoint;
    }

  p.log = "mapstorage: load " + fileNameOf(savPath) + ": sidecar=" + stateId(p.state) + " playthrough=" + id +
          " pins=" + pinSourceId(p.pinSource);
  if(p.pinSource == PinSource::LegacySeed)
    p.log += " from " + p.seedSlot;
  if(pf.status == MapSidecar::Status::NewerMajor)
    p.log += "; playthrough file of a newer build, read-only";
  else if(pf.damaged)
    p.log += "; playthrough file damaged, kept as .damaged on the next write";
  if(sidecar.dropped > 0)
    p.log += "; " + std::to_string(sidecar.dropped) + " damaged sidecar section(s) ignored";
  return p;
  }

// --- save ---

bool commitSave(const SaveRequest& req, Playthrough& pt, std::string& log) {
  const auto tmp = readSave(req.tmpPath);
  if(!tmp.readable || !tmp.parsed) {
    log = "mapstorage: the new save " + req.tmpPath + " cannot be read back; " + fileNameOf(req.savPath) +
          " is unchanged";
    removeFile(req.tmpPath);
    return false;
    }
  log = "mapstorage: saved " + fileNameOf(req.savPath) + ": playthrough=" + pt.id;

  std::string err;
  if(writePlaythrough(pt, req.pins, req.waypoint, req.writer, err))
    log += " rev=" + std::to_string(pt.revision);
  else
    log += "; playthrough file not written (" + err + ")";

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

  std::vector<MapSidecar::Section> sec;
  sec.push_back({std::string(SecBind), 1, 0, encodeBind(b)});
  for(auto& s : req.sections)
    sec.push_back(s);
  for(auto& k : req.keep) {
    const bool clash = std::any_of(sec.begin(), sec.end(), [&](const MapSidecar::Section& s) { return s.id == k.id; });
    if(!clash)
      sec.push_back(k);
    }

  // a sidecar that is not bound to the save on disk belongs to another save (older build, other game): keep it
  // as .stale once the new save is in place
  const auto side      = sidecarPath(req.savPath);
  bool       staleSide = false;
  if(exists(side)) {
    std::string bytes;
    readFile(side, bytes);
    const auto f     = MapSidecar::decode(bytes);
    Bind       old;
    auto*      ob    = MapSidecar::find(f, SecBind);
    const bool okOld = ob != nullptr && decodeBind(ob->payload, old);
    const auto cur   = readSave(req.savPath);
    staleSide        = !(f.status == MapSidecar::Status::Ok && okOld && cur.readable && old.fingerprint == cur.fingerprint);
    }

  const auto sideTmp = side + ".tmp";
  const bool sideOk  = writeFileRaw(sideTmp, MapSidecar::encode(sec), err);
  if(!sideOk)
    log += "; sidecar not written (" + err + ")";

  if(!renameFile(req.tmpPath, req.savPath, err)) {
    log = "mapstorage: " + err + "; " + fileNameOf(req.savPath) + " is unchanged";
    removeFile(req.tmpPath);
    removeFile(sideTmp);
    return false;
    }
  if(staleSide) {
    if(renameFile(side, side + ".stale", err))
      log += "; previous sidecar of another save kept as " + fileNameOf(side) + ".stale";
    else
      log += "; " + err;
    }
  if(sideOk && !renameFile(sideTmp, side, err)) {
    log += "; " + err;
    removeFile(sideTmp);
    }
  return true;
  }
}
