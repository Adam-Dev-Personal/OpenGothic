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

// Whether a stored hint is on the map (L25-T1): one of the tracked quest (cp1252 name, empty = none), or the pending
// hint the map was opened for, that one time.
inline bool isShown(const HintTable::Hint* hint, std::string_view trackedQuest, bool openedFor) {
  return openedFor || (hint != nullptr && !trackedQuest.empty() && HintTable::belongsTo(*hint, trackedQuest));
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

// A zone drawn as a highlighted area (L15-T7b): one per zone, whatever number of hints point at it.
struct Area {
  std::string              zone;
  std::vector<std::string> hints;           // ids of the hints that show it
  bool                     pending = false; // one of them is pending
  };

// The areas of resolved markers, in marker order; call before dedupe(), which drops the other hints of a spot. A zone
// marker gives no area when the same hint has a more precise resolved marker (any other kind, unless `approx`) inside
// that zone. M needs id, kind, zone, x, z, resolved, approx and pending; inside(zone, x, z) tests the zone's outline.
template<class M, class Inside>
std::vector<Area> areas(const std::vector<M>& list, Inside inside) {
  std::vector<Area> ret;
  for(auto& m : list) {
    if(m.kind != Kind::Zone || !m.resolved || m.zone.empty())
      continue;
    const bool precise = std::any_of(list.begin(), list.end(), [&](const M& o) {
      return o.id == m.id && o.kind != Kind::Zone && o.resolved && !o.approx && inside(m.zone, o.x, o.z);
      });
    if(precise)
      continue;
    auto it = std::find_if(ret.begin(), ret.end(), [&](const Area& a) { return a.zone == m.zone; });
    if(it == ret.end()) {
      ret.push_back(Area{std::string(m.zone), {}, false});
      it = ret.end() - 1;
      }
    if(std::find(it->hints.begin(), it->hints.end(), m.id) == it->hints.end())
      it->hints.emplace_back(m.id);
    it->pending = it->pending || m.pending;
    }
  return ret;
  }

// What the map fits when it opens for the pending hint: its resolved markers and the outlines of their zones.
// outline(zone) returns a range of points with x and z, empty for an unknown zone.
template<class M, class Outline>
Bounds focusBounds(const std::vector<M>& list, Outline outline) {
  Bounds ret;
  for(auto& m : list) {
    if(!m.pending || !m.resolved)
      continue;
    ret.add(m.x, m.z);
    if(!m.zone.empty())
      for(auto& pt : outline(m.zone))
        ret.add(pt.x, pt.z);
    }
  return ret;
  }

} // namespace MapHintMarkers
