#pragma once

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <string_view>

#include "game/mapzones.h"

// Gothic II map items per world and which of them cover a map zone (L15-T4, D-028). No Tempest or game code, so
// it is unit-tested in tests/debuginterface.
namespace MapItemRects {

// Map items from their use functions (Doc_SetLevelCoords: left, top, right, bottom). Most mission maps are the
// whole world with marks; only the city map covers a smaller region. The first entry of each world is the map the
// map view shows.
struct Item {
  std::string_view world, item;
  bool             whole;
  int32_t          left, top, right, bottom;
  };

inline constexpr Item worldMapItems[] = {
  {"newworld.zen",   "ItWr_Map_NewWorld",                 true,  0, 0, 0, 0},
  {"newworld.zen",   "ItWr_Map_NewWorld_Ornaments_Addon", true,  0, 0, 0, 0},
  {"newworld.zen",   "ItWr_Map_NewWorld_Dexter",          true,  0, 0, 0, 0},
  {"newworld.zen",   "ItWr_Map_Shrine_MIS",               true,  0, 0, 0, 0},
  {"newworld.zen",   "ItWr_Map_Caves_MIS",                true,  0, 0, 0, 0},
  {"newworld.zen",   "ItWr_Map_OrcElite_MIS",             true,  0, 0, 0, 0},
  {"newworld.zen",   "ItWr_ShatteredGolem_MIS",           true,  0, 0, 0, 0},
  {"newworld.zen",   "ItWr_Map_NewWorld_City",            false, -6900, 11800, 21600, -9400},
  {"oldworld.zen",   "ItWr_Map_OldWorld",                 true,  0, 0, 0, 0},
  {"oldworld.zen",   "ItWr_Map_OldWorld_Oremines_MIS",    true,  0, 0, 0, 0},
  {"addonworld.zen", "ItWr_Map_AddonWorld",               true,  0, 0, 0, 0},
  {"addonworld.zen", "ItWr_Addon_TreasureMap",            true,  0, 0, 0, 0},
  };

// World bounding box of a zone outline (min x, min z, max x, max z); false for an empty outline.
inline bool zoneBounds(const MapZones::Zone& zone, float& x0, float& z0, float& x1, float& z1) {
  if(zone.outline.empty())
    return false;
  x0 = x1 = zone.outline[0].x;
  z0 = z1 = zone.outline[0].z;
  for(auto& p : zone.outline) {
    x0 = std::min(x0, p.x);
    x1 = std::max(x1, p.x);
    z0 = std::min(z0, p.z);
    z1 = std::max(z1, p.z);
    }
  return true;
  }

// Whether the item's rectangle (partial maps only) contains the whole bounding box of the zone.
inline bool covers(const Item& item, const MapZones::Zone& zone) {
  float x0 = 0, z0 = 0, x1 = 0, z1 = 0;
  if(item.whole || !zoneBounds(zone, x0, z0, x1, z1))
    return false;
  const float ix0 = float(std::min(item.left, item.right)), ix1 = float(std::max(item.left, item.right));
  const float iz0 = float(std::min(item.top, item.bottom)), iz1 = float(std::max(item.top, item.bottom));
  return x0 >= ix0 && x1 <= ix1 && z0 >= iz0 && z1 <= iz1;
  }

// The partial map item of the zone's world that covers the zone, nullptr if none (whole-world items never count).
inline const Item* forZone(const MapZones::Zone& zone) {
  for(auto& m : worldMapItems)
    if(m.world == zone.world && covers(m, zone))
      return &m;
  return nullptr;
  }

// The item of a world by instance name (case-insensitive, as MapOpenedItems stores them upper-case); an empty
// world matches every world.
inline const Item* find(std::string_view world, std::string_view instance) {
  auto ieq = [](std::string_view a, std::string_view b) {
    if(a.size() != b.size())
      return false;
    for(size_t i = 0; i < a.size(); ++i)
      if(std::toupper(static_cast<unsigned char>(a[i])) != std::toupper(static_cast<unsigned char>(b[i])))
        return false;
    return true;
    };
  for(auto& m : worldMapItems)
    if((world.empty() || m.world == world) && ieq(m.item, instance))
      return &m;
  return nullptr;
  }

} // namespace MapItemRects
