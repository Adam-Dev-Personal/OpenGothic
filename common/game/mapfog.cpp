#include "mapfog.h"

#include <cctype>
#include <cmath>

int32_t MapFog::cellOf(float v) {
  return int32_t(std::floor(v / float(CellSize)));
  }

uint64_t MapFog::pack(int32_t cx, int32_t cz) {
  return (uint64_t(uint32_t(cx)) << 32) | uint64_t(uint32_t(cz));
  }

std::string MapFog::key(std::string_view world) {
  std::string ret(world);
  for(auto& c : ret)
    c = char(std::tolower(c));
  return ret;
  }

auto MapFog::cells(std::string_view world) const -> const Cells* {
  auto it = worlds.find(key(world));
  return it != worlds.end() ? &it->second : nullptr;
  }

bool MapFog::reveal(std::string_view world, const Tempest::Vec3& pos, int32_t radiusCells) {
  if(world.empty() || !std::isfinite(pos.x) || !std::isfinite(pos.z))
    return false;
  auto&         c     = worlds[key(world)];
  const int32_t cx    = cellOf(pos.x);
  const int32_t cz    = cellOf(pos.z);
  const int32_t r2    = radiusCells * radiusCells + radiusCells;
  bool          added = false;
  for(int32_t dz = -radiusCells; dz <= radiusCells; ++dz)
    for(int32_t dx = -radiusCells; dx <= radiusCells; ++dx)
      if(dx * dx + dz * dz <= r2)
        added |= c.insert(pack(cx + dx, cz + dz)).second;
  if(added)
    ++rev;
  return added;
  }

bool MapFog::isRevealed(std::string_view world, int32_t cx, int32_t cz) const {
  auto c = cells(world);
  return c != nullptr && c->count(pack(cx, cz)) > 0;
  }

size_t MapFog::count(std::string_view world) const {
  auto c = cells(world);
  return c != nullptr ? c->size() : 0;
  }

void MapFog::clear() {
  worlds.clear();
  ++rev;
  }
