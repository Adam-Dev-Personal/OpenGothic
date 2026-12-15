#include "mapfog.h"

#include <Tempest/Log>

#include <cctype>
#include <cmath>
#include <exception>

#include "serialize.h"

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

void MapFog::save(Serialize& fout) const {
  fout.write(uint32_t(worlds.size()));
  for(auto& [name, c] : worlds) {
    fout.write(name, uint32_t(c.size()));
    for(auto i : c)
      fout.write(int32_t(i >> 32), int32_t(i & 0xFFFFFFFF));
    }
  }

void MapFog::load(Serialize& fin) {
  clear();
  // an optional entry: a damaged one must not break loading the save
  try {
    uint32_t count = 0;
    fin.read(count);
    for(uint32_t i = 0; i < count; ++i) {
      std::string name;
      uint32_t    size = 0;
      fin.read(name, size);
      auto& c = worlds[key(name)];
      for(uint32_t r = 0; r < size; ++r) {
        int32_t cx = 0, cz = 0;
        fin.read(cx, cz);
        c.insert(pack(cx, cz));
        }
      }
    }
  catch(const std::exception& e) {
    Tempest::Log::e("mapfog: ", e.what(), "; keeping the cells read so far");
    }
  }
