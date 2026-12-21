#pragma once

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>
#include <vector>

#include "hinttable.h"

// Hint markers on the map (L15-H3, docs/tech/hints.md "Map markers"): the rules that need no game or Tempest code, so
// they are unit-tested in tests/debuginterface. Positions are resolved by GameSession::mapHintMarkers(), drawing is
// DocumentMenu's. Markers are derived from the per-save hint store; nothing here is persisted.
namespace MapHintMarkers {

enum class Kind : uint8_t {
  Zone,
  Place,
  Npc,
  Monster,
  Item,
  Waypoint,
  };

inline const char* kindId(Kind k) {
  switch(k) {
    case Kind::Zone:     return "zone";
    case Kind::Place:    return "place";
    case Kind::Npc:      return "npc";
    case Kind::Monster:  return "monster";
    case Kind::Item:     return "item";
    case Kind::Waypoint: return "wp";
    }
  return "";
  }

// A target key split into its names; the views point into the key. name: zone id (zone, place) or instance (npc,
// monster, item); extra: place key (place) or waypoint (monster, wp).
struct Target {
  Kind             kind = Kind::Zone;
  std::string_view name;
  std::string_view extra;
  };

inline bool parse(std::string_view key, Target& out) {
  const auto colon = key.find(':');
  if(colon == std::string_view::npos)
    return false;
  const auto kind = key.substr(0, colon);
  const auto rest = key.substr(colon + 1);
  Target     t;
  if(kind == "zone" || kind == "npc" || kind == "item") {
    t.kind = kind == "zone" ? Kind::Zone : kind == "npc" ? Kind::Npc : Kind::Item;
    t.name = rest;
    }
  else if(kind == "wp") {
    t.kind  = Kind::Waypoint;
    t.extra = rest;
    }
  else if(kind == "place" || kind == "monster") {
    const auto sep = rest.find(kind == "place" ? '/' : '@');
    if(sep == std::string_view::npos)
      return false;
    t.kind  = kind == "place" ? Kind::Place : Kind::Monster;
    t.name  = rest.substr(0, sep);
    t.extra = rest.substr(sep + 1);
    if(t.name.empty() || t.extra.empty())
      return false;
    }
  else {
    return false;
    }
  if(t.name.empty() && t.extra.empty())
    return false;
  out = t;
  return true;
  }

// The key of a notable place from its name, as tools/dev/gen-hints.py slug(): lower case, apostrophes removed, every
// other run of characters outside a-z0-9 becomes one '_', none at the ends.
inline std::string slug(std::string_view name) {
  std::string ret;
  bool        gap = false;
  for(char c : name) {
    if(c >= 'A' && c <= 'Z')
      c = char(c - 'A' + 'a');
    if(c == '\'')
      continue;
    if((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
      if(gap && !ret.empty())
        ret.push_back('_');
      gap = false;
      ret.push_back(c);
      }
    else {
      gap = true;
      }
    }
  return ret;
  }

// The targets to mark for one stored record in the displayed world. With the table row(s) of the record's world (and
// any-world rows) all their targets count, else the one stored target. A record of another world shows nothing, except
// the pending hint of an any-world row, which shows the any-world targets here.
inline std::vector<std::string> targetsFor(const HintTable::Hint* hint, std::string_view recordWorld,
                                           std::string_view displayed, std::string_view stored, bool pendingHint) {
  std::vector<std::string> ret;
  const bool               here = recordWorld == displayed;
  if(!here && !(pendingHint && hint != nullptr && HintTable::hasAnyWorldRow(*hint)))
    return ret;
  if(hint != nullptr)
    for(auto& row : hint->rows)
      if(row.world == "*" || (here && row.world == displayed))
        for(auto& k : row.targets)
          if(std::find(ret.begin(), ret.end(), k) == ret.end())
            ret.push_back(k);
  if(ret.empty() && here && !stored.empty())
    ret.emplace_back(stored);
  return ret;
  }

// Union of points and areas in world x/z; the focus of the pending hint fits it.
struct Bounds {
  float x0 = 0, z0 = 0, x1 = 0, z1 = 0;
  bool  empty = true;

  void add(float x, float z) {
    if(!std::isfinite(x) || !std::isfinite(z))
      return;
    x0    = empty ? x : std::min(x0, x);
    x1    = empty ? x : std::max(x1, x);
    z0    = empty ? z : std::min(z0, z);
    z1    = empty ? z : std::max(z1, z);
    empty = false;
    }

  // grows each side around the middle to at least `size`, so a single point can be fitted
  void pad(float size) {
    if(empty)
      return;
    if(x1 - x0 < size) {
      const float c = (x0 + x1) * 0.5f;
      x0            = c - size * 0.5f;
      x1            = c + size * 0.5f;
      }
    if(z1 - z0 < size) {
      const float c = (z0 + z1) * 0.5f;
      z0            = c - size * 0.5f;
      z1            = c + size * 0.5f;
      }
    }
  };

// Drops resolved markers that repeat another one (same kind at the same place), keeping the first. M needs kind, x, z,
// resolved and pending; a dropped pending marker passes its flag on.
template<class M>
void dedupe(std::vector<M>& list) {
  std::vector<M> ret;
  for(auto& m : list) {
    M* same = nullptr;
    if(m.resolved)
      for(auto& r : ret)
        if(r.resolved && r.kind == m.kind && std::fabs(r.x - m.x) < 1.f && std::fabs(r.z - m.z) < 1.f)
          same = &r;
    if(same == nullptr)
      ret.push_back(std::move(m));
    else
      same->pending = same->pending || m.pending;
    }
  list = std::move(ret);
  }

} // namespace MapHintMarkers
