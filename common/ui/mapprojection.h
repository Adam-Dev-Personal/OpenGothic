#pragma once

#include <cmath>
#include <cstdint>

// Mapping between a map document's page rectangle (pixels) and the world x/z plane given by
// Doc_SetLevelCoords. No Tempest or game code, so it is unit-tested in tests/debuginterface.
//
// The world rectangle keeps the script's orientation: Gothic II maps pass top > bottom, so its
// height is negative and the page's y axis runs towards smaller world z.
namespace MapProjection {

struct Rect {
  int32_t x = 0, y = 0, w = 0, h = 0;
  };

// Non-zero width and height (either may be negative), as DebugProtocol::isMapBounds.
inline bool isMapBounds(const Rect& world) {
  return world.w != 0 && world.h != 0;
  }

// World x/z -> page pixel; the same math DocumentMenu uses for the hero arrow.
inline bool worldToPage(const Rect& page, const Rect& world, float wx, float wz, float& px, float& py) {
  if(!isMapBounds(world) || page.w <= 0 || page.h <= 0)
    return false;
  const float u = (wx - float(world.x)) / float(world.w);
  const float v = (wz - float(world.y)) / float(world.h);
  px            = float(page.x) + u * float(page.w);
  py            = float(page.y) + v * float(page.h);
  return std::isfinite(px) && std::isfinite(py);
  }

// Page pixel -> world x/z; the inverse of worldToPage.
inline bool pageToWorld(const Rect& page, const Rect& world, float px, float py, float& wx, float& wz) {
  if(!isMapBounds(world) || page.w <= 0 || page.h <= 0)
    return false;
  const float u = (px - float(page.x)) / float(page.w);
  const float v = (py - float(page.y)) / float(page.h);
  wx            = float(world.x) + u * float(world.w);
  wz            = float(world.y) + v * float(world.h);
  return std::isfinite(wx) && std::isfinite(wz);
  }

// Page-relative fraction (0..1 from the top-left corner) -> page pixel.
inline void fractionToPage(const Rect& page, float u, float v, float& px, float& py) {
  px = float(page.x) + u * float(page.w);
  py = float(page.y) + v * float(page.h);
  }

inline bool inPage(const Rect& page, float px, float py) {
  return px >= float(page.x) && py >= float(page.y) && px < float(page.x + page.w) && py < float(page.y + page.h);
  }

// The world rectangle contains x/z, whatever the sign of its width and height.
inline bool inWorld(const Rect& world, float wx, float wz) {
  const float x0 = float(world.w > 0 ? world.x : world.x + world.w);
  const float x1 = float(world.w > 0 ? world.x + world.w : world.x);
  const float z0 = float(world.h > 0 ? world.y : world.y + world.h);
  const float z1 = float(world.h > 0 ? world.y + world.h : world.y);
  return isMapBounds(world) && wx >= x0 && wx <= x1 && wz >= z0 && wz <= z1;
  }

} // namespace MapProjection
