#include "hintruntime.h"

#include <Tempest/Log>
#include <Tempest/TextCodec>

#include <cstdlib>
#include <filesystem>
#include <memory>

#include <zenkit/Stream.hh>

#if defined(__APPLE__)
#include <mach-o/dyld.h>
#elif defined(_WIN32)
#include <windows.h>
#elif defined(__linux__)
#include <unistd.h>
#endif

#include "game/gamesession.h"
#include "utils/fileutil.h"
#include "world/world.h"
#include "commandline.h"
#include "gothic.h"
#include "resources.h"

using namespace Tempest;

static std::filesystem::path executableDir() {
#if defined(__APPLE__)
  uint32_t size = 0;
  _NSGetExecutablePath(nullptr, &size);
  std::string buf(size, '\0');
  if(size == 0 || _NSGetExecutablePath(buf.data(), &size) != 0)
    return {};
  buf.resize(std::char_traits<char>::length(buf.c_str()));
  return std::filesystem::path(buf).parent_path();
#elif defined(_WIN32)
  std::wstring buf(MAX_PATH, L'\0');
  for(;;) {
    const DWORD n = GetModuleFileNameW(nullptr, buf.data(), DWORD(buf.size()));
    if(n == 0)
      return {};
    if(n < buf.size()) {
      buf.resize(n);
      break;
      }
    buf.resize(buf.size() * 2);
    }
  return std::filesystem::path(buf).parent_path();
#elif defined(__linux__)
  std::error_code ec;
  auto            p = std::filesystem::read_symlink("/proc/self/exe", ec);
  return ec ? std::filesystem::path() : p.parent_path();
#else
  return {};
#endif
  }

// OG_HINTS first, else ../Resources/hints.tsv next to the executable (the app bundle layout)
static std::filesystem::path tablePath() {
  if(const char* env = std::getenv("OG_HINTS"); env != nullptr && env[0] != '\0')
    return std::filesystem::path(TextCodec::toUtf16(env));
  auto dir = executableDir();
  if(dir.empty())
    return {};
  return (dir / ".." / "Resources" / "hints.tsv").lexically_normal();
  }

// the GOTHIC.DAT the game loaded, found the way Gothic::loadScript finds it
static std::unique_ptr<zenkit::Read> openGothicDat() {
  std::string_view datFile = Gothic::inst().defaultGameDatFile();
  if(Resources::hasFile(datFile))
    return Resources::getFileBuffer(datFile);

  const size_t segment = datFile.find_last_of("\\/");
  if(segment != std::string::npos && Resources::hasFile(datFile.substr(segment + 1)))
    return Resources::getFileBuffer(datFile.substr(segment + 1));

  const auto lang    = ScriptLang(Gothic::settingsGetI("GAME", "language"));
  auto       gscript = CommandLine::inst().scriptPath();
  auto       path    = FileUtil::caseInsensitiveSegment(gscript, datFile, Dir::FT_File);
  if(!FileUtil::exists(path) && int(lang) >= 0) {
    gscript = CommandLine::inst().scriptPath(lang);
    path    = FileUtil::caseInsensitiveSegment(gscript, datFile, Dir::FT_File);
    }
  if(!FileUtil::exists(path) && int(lang) >= 0) {
    datFile = datFile.substr(segment + 1);
    gscript = CommandLine::inst().scriptPath(lang);
    path    = FileUtil::caseInsensitiveSegment(gscript, datFile, Dir::FT_File);
    }
  if(!FileUtil::exists(path))
    return nullptr;
  return zenkit::Read::from(std::filesystem::path(path));
  }

static std::string gothicDatSha() {
  try {
    auto in = openGothicDat();
    if(in == nullptr)
      return {};
    HintSha256 sha;
    char       buf[64 * 1024];
    for(;;) {
      const size_t n = in->read(buf, sizeof(buf));
      if(n == 0)
        break;
      sha.update(buf, n);
      }
    return sha.hex();
    }
  catch(...) {
    return {};
    }
  }

struct LoadedTable {
  HintRuntime::TableStatus status;
  HintTable                table;
  };

static const LoadedTable& loadedTable() {
  static const LoadedTable ret = []() {
    LoadedTable t;
    const auto  path = tablePath();
    t.status.path    = path.empty() ? std::string("hints.tsv") : TextCodec::toUtf8(path.u16string());
    std::error_code ec;
    if(path.empty() || !std::filesystem::is_regular_file(path, ec)) {
      t.status.reason = "no table";
      }
    else if(const auto sha = gothicDatSha(); sha.empty()) {
      t.status.reason = "GOTHIC.DAT unreadable";
      }
    else {
      auto r          = t.table.load(path.u16string(), sha);
      t.status.loaded = r.ok;
      t.status.reason = r.reason;
      t.status.rows   = r.count;
      }
    if(t.status.loaded)
      Log::i("hints: on, ", t.status.rows, " rows (", t.status.path, ")");
    else
      Log::i("hints: off, ", t.status.reason, " (", t.status.path, ")");
    return t;
    }();
  return ret;
  }

const HintRuntime::TableStatus& HintRuntime::tableStatus() {
  return loadedTable().status;
  }

const HintTable* HintRuntime::table() {
  auto& t = loadedTable();
  return t.status.loaded ? &t.table : nullptr;
  }

bool HintRuntime::autoJump() {
  return Gothic::settingsGetI("GAME", "mapHintAutoJump") != 0;
  }

static std::string upper(std::string_view s) {
  std::string ret(s);
  for(auto& c : ret)
    if(c >= 'a' && c <= 'z')
      c = char(c - 'a' + 'A');
  return ret;
  }

bool HintRuntime::onDialogLine(GameSession& s, std::string_view msg) {
  if(msg.empty() || msg.size() > MapHints::MaxIdSize)
    return false;
  return trigger(s, upper(msg), Source::Dialog);
  }

bool HintRuntime::onLogEntry(GameSession& s, std::string_view text) {
  if(text.empty())
    return false;
  return trigger(s, HintTable::logId(text), Source::Log);
  }

bool HintRuntime::trigger(GameSession& s, std::string_view id, Source source) {
  auto* t = table();
  auto* w = s.world();
  if(t == nullptr || w == nullptr)
    return false;
  auto& store = s.mapHints();
  auto  r     = t->unlock(store, id, source, w->name(), s.time().toInt());
  if(!r.stored)
    return false;
  auto* rec = store.find(id);
  Log::i("hints: unlocked ", id, r.notify ? "" : " (targets known, no banner)");
  if(!r.notify || rec == nullptr)
    return false;

  Pending p;
  p.id      = rec->id;
  p.world   = rec->world;
  p.source  = source;
  p.inWorld = r.inWorld;
  if(auto* h = t->find(rec->id)) {
    for(auto& row : h->rows)
      if(row.world == rec->world || row.world == "*")
        p.targets.insert(p.targets.end(), row.targets.begin(), row.targets.end());
    }
  queue.push_back(std::move(p));
  return true;
  }

void HintRuntime::setMapOpened() {
  if(!queue.empty())
    queue.front().mapOpened = true;
  }

void HintRuntime::pop() {
  if(!queue.empty())
    queue.pop_front();
  }

void HintRuntime::clear() {
  queue.clear();
  }
