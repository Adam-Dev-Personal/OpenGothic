#include "maphints.h"

#include "mappins.h"
#include "mapzones.h"

static bool isNameChar(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
  }

static std::string upperName(std::string_view s) {
  if(s.empty() || s.size() > MapHints::MaxIdSize)
    return {};
  std::string ret(s);
  for(auto& c : ret) {
    if(!isNameChar(c))
      return {};
    if(c >= 'a' && c <= 'z')
      c = char(c - 'a' + 'A');
    }
  return ret;
  }

bool MapHints::isValidId(std::string_view id) {
  if(id.empty() || id.size() > MaxIdSize)
    return false;
  for(char c : id)
    if(!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'))
      return false;
  return true;
  }

std::string MapHints::normalizeTarget(std::string_view target) {
  const auto colon = target.find(':');
  if(colon == std::string_view::npos || target.size() > MaxTargetSize)
    return {};
  const auto kind = target.substr(0, colon);
  const auto rest = target.substr(colon + 1);
  if(kind == "zone")
    return MapZones::isValidId(rest) ? std::string(target) : std::string();
  if(kind == "npc" || kind == "item" || kind == "wp") {
    auto n = upperName(rest);
    return n.empty() ? std::string() : std::string(kind) + ":" + n;
    }
  if(kind == "monster") {
    const auto at = rest.find('@');
    if(at == std::string_view::npos)
      return {};
    auto inst = upperName(rest.substr(0, at));
    auto wp   = upperName(rest.substr(at + 1));
    return inst.empty() || wp.empty() ? std::string() : "monster:" + inst + "@" + wp;
    }
  return {};
  }

std::string MapHints::keepUnknownTarget(std::string_view target) {
  // a kind this build does not know (written by a newer one): keep it verbatim if it looks like a key
  const auto colon = target.find(':');
  if(colon == 0 || colon == std::string_view::npos || colon + 1 >= target.size() || target.size() > MaxTargetSize)
    return {};
  for(size_t i = 0; i < colon; ++i)
    if(target[i] < 'a' || target[i] > 'z')
      return {};
  for(char c : target)
    if(uint8_t(c) < 0x20 || uint8_t(c) >= 0x7f)
      return {};
  return std::string(target);
  }

const MapHints::Hint* MapHints::find(std::string_view id) const {
  const auto key = upperName(id);
  for(auto& h : list)
    if(h.id == key)
      return &h;
  return nullptr;
  }

bool MapHints::insert(Hint h, bool lenient) {
  h.id = upperName(h.id);
  if(!isValidId(h.id) || h.world.empty() || list.size() >= MaxHints || contains(h.id))
    return false;
  auto t = normalizeTarget(h.target);
  if(t.empty() && lenient)
    t = keepUnknownTarget(h.target);
  if(t.empty())
    return false;
  h.target = std::move(t);
  h.world  = MapPins::key(h.world);
  list.push_back(std::move(h));
  ++rev;
  return true;
  }

bool MapHints::unlock(std::string_view id, std::string_view target, std::string_view world, int64_t time) {
  Hint h;
  h.id       = std::string(id);
  h.target   = std::string(target);
  h.world    = std::string(world);
  h.unlocked = time;
  return insert(std::move(h), false);
  }

bool MapHints::markSeen(std::string_view id) {
  const auto key = upperName(id);
  for(auto& h : list)
    if(h.id == key) {
      if(h.flags & FlagSeen)
        return false;
      h.flags = uint8_t(h.flags | FlagSeen);
      ++rev;
      return true;
      }
  return false;
  }

void MapHints::clear() {
  list.clear();
  ++rev;
  }
