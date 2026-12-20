#include "mapzones.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <numeric>

std::string MapZones::key(std::string_view world) {
  std::string ret(world);
  for(auto& c : ret)
    c = char(std::tolower(static_cast<unsigned char>(c)));
  return ret;
  }

const MapZones::Zone* MapZones::find(std::string_view world, std::string_view id) {
  const auto w = key(world);
  for(auto& z : all())
    if(z.world == w && z.id == id)
      return &z;
  return nullptr;
  }

bool MapZones::contains(std::span<const Point> poly, float x, float z) {
  if(poly.size() < 3 || !std::isfinite(x) || !std::isfinite(z))
    return false;
  bool inside = false;
  for(size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
    const Point& a = poly[i];
    const Point& b = poly[j];
    if((a.z > z) != (b.z > z) && x < (b.x - a.x) * (z - a.z) / (b.z - a.z) + a.x)
      inside = !inside;
    }
  return inside;
  }

static float cross(const MapZones::Point& a, const MapZones::Point& b, const MapZones::Point& c) {
  return (b.x - a.x) * (c.z - a.z) - (b.z - a.z) * (c.x - a.x);
  }

static bool inTriangle(const MapZones::Point& p, const MapZones::Point& a, const MapZones::Point& b,
                       const MapZones::Point& c) {
  return cross(a, b, p) >= 0 && cross(b, c, p) >= 0 && cross(c, a, p) >= 0;
  }

static float signedArea(std::span<const MapZones::Point> poly) {
  float a = 0;
  for(size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++)
    a += poly[j].x * poly[i].z - poly[i].x * poly[j].z;
  return a * 0.5f;
  }

float MapZones::area(std::span<const Point> poly) {
  return poly.size() < 3 ? 0.f : std::fabs(signedArea(poly));
  }

std::vector<uint16_t> MapZones::triangulate(std::span<const Point> poly) {
  std::vector<uint16_t> ret;
  if(poly.size() < 3 || poly.size() > 0xFFFF)
    return ret;
  // ear clipping on a counter-clockwise copy of the indices; the outlines have at most 30 points
  std::vector<uint16_t> idx(poly.size());
  std::iota(idx.begin(), idx.end(), uint16_t(0));
  if(signedArea(poly) < 0)
    std::reverse(idx.begin(), idx.end());

  while(idx.size() > 3) {
    const size_t n   = idx.size();
    bool         cut = false;
    for(size_t k = 0; k < n && !cut; ++k) {
      const uint16_t a = idx[(k + n - 1) % n], b = idx[k], c = idx[(k + 1) % n];
      if(cross(poly[a], poly[b], poly[c]) <= 0)
        continue; // reflex or degenerate corner
      bool ear = true;
      for(size_t m = 0; m < n && ear; ++m) {
        const uint16_t p = idx[m];
        if(p != a && p != b && p != c && inTriangle(poly[p], poly[a], poly[b], poly[c]))
          ear = false;
        }
      if(!ear)
        continue;
      ret.insert(ret.end(), {a, b, c});
      idx.erase(idx.begin() + std::ptrdiff_t(k));
      cut = true;
      }
    if(!cut) {
      // not a simple polygon (or only degenerate corners left): a fan keeps it drawable
      for(size_t k = 1; k + 1 < idx.size(); ++k)
        ret.insert(ret.end(), {idx[0], idx[k], idx[k + 1]});
      return ret;
      }
    }
  ret.insert(ret.end(), {idx[0], idx[1], idx[2]});
  return ret;
  }

bool MapZones::isValidId(std::string_view id) {
  if(id.empty() || id.size() > MaxIdLength)
    return false;
  for(char c : id)
    if(!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'))
      return false;
  return true;
  }

bool MapZones::add(std::vector<std::string>& list, std::string_view id) {
  if(!isValidId(id) || list.size() >= MaxPerWorld || std::find(list.begin(), list.end(), id) != list.end())
    return false;
  list.emplace_back(id);
  return true;
  }

size_t MapZones::discover(std::string_view world, float x, float z) {
  if(world.empty())
    return 0;
  const auto w     = key(world);
  size_t     added = 0;
  for(auto& zone : all()) {
    if(zone.world != w || !contains(zone.outline, x, z))
      continue;
    if(add(worlds[w], zone.id))
      ++added;
    }
  if(added > 0)
    ++rev;
  return added;
  }

bool MapZones::discover(std::string_view world, std::string_view id) {
  if(world.empty() || !add(worlds[key(world)], id))
    return false;
  ++rev;
  return true;
  }

bool MapZones::isDiscovered(std::string_view world, std::string_view id) const {
  auto& list = discovered(world);
  return std::find(list.begin(), list.end(), id) != list.end();
  }

auto MapZones::discovered(std::string_view world) const -> const std::vector<std::string>& {
  static const std::vector<std::string> empty;
  auto                                  it = worlds.find(key(world));
  return it != worlds.end() ? it->second : empty;
  }

void MapZones::clear() {
  worlds.clear();
  ++rev;
  }
