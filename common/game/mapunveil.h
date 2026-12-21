#pragma once

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "game/mapitemrects.h"
#include "game/mapopeneditems.h"

// Opened map items unveil the friendly NPCs of their area (L15-T5, D-029). The result is derived state: the
// opened items (MapOpenedItems, stored per save) x the NPCs of the current world; nothing is stored. No Tempest
// or game code, so it is unit-tested in tests/debuginterface.
namespace MapUnveil {

// what the game tells about one NPC; all facts are read live
struct Facts {
  bool isPlayer  = false;
  bool isHuman   = false; // Npc::isHuman: guild below the human separator
  bool isMonster = false; // Npc::isMonster: monsters and orcs
  bool isDead    = false;
  bool hostile   = false; // Npc::isEnemy(hero): the engine's attitude check
  };

// Living, human, non-hostile NPCs other than the hero. Neutral NPCs count, unconscious or down ones too.
inline bool eligible(const Facts& f) {
  return !f.isPlayer && f.isHuman && !f.isMonster && !f.isDead && !f.hostile;
  }

// The map items of `world` (lower-case world file name, e.g. "newworld.zen") that are in `opened`.
inline std::vector<const MapItemRects::Item*> itemsFor(std::string_view world, const MapOpenedItems& opened) {
  std::vector<const MapItemRects::Item*> ret;
  auto lower = [](std::string_view s) {
    std::string r(s);
    for(auto& c : r)
      c = char(std::tolower(static_cast<unsigned char>(c)));
    return r;
    };
  const std::string w = lower(world);
  for(auto& m : MapItemRects::worldMapItems)
    if(lower(m.world) == w && opened.contains(MapOpenedItems::upper(m.item)))
      ret.push_back(&m);
  return ret;
  }

// Whether the world position is inside the item's area: a whole-world item covers everything, a partial one its
// rectangle (corners in any order, edges included). Only x and z count.
inline bool covers(const MapItemRects::Item& item, float x, float z) {
  if(item.whole)
    return true;
  const float x0 = float(std::min(item.left, item.right)), x1 = float(std::max(item.left, item.right));
  const float z0 = float(std::min(item.top, item.bottom)), z1 = float(std::max(item.top, item.bottom));
  return x >= x0 && x <= x1 && z >= z0 && z <= z1;
  }

// Union of the items: inside any of them.
inline bool coveredByAny(const std::vector<const MapItemRects::Item*>& items, float x, float z) {
  for(auto m : items)
    if(covers(*m, x, z))
      return true;
  return false;
  }

} // namespace MapUnveil
