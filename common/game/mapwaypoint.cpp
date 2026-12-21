#include "mapwaypoint.h"

#include <cmath>

#include "mappins.h"

bool MapWaypoint::set(std::string_view world, float x, float z, std::string_view label) {
  if(world.empty() || !std::isfinite(x) || !std::isfinite(z))
    return false;
  wp = Waypoint{MapPins::key(world), x, z, MapPins::clampLabel(label)};
  ++rev;
  return true;
  }

bool MapWaypoint::clear() {
  if(!wp)
    return false;
  wp.reset();
  ++rev;
  return true;
  }

bool MapWaypoint::isReached(std::string_view world, float hx, float hz, float radius) const {
  if(!wp || !std::isfinite(hx) || !std::isfinite(hz) || !(radius >= 0))
    return false;
  if(wp->world != MapPins::key(world))
    return false;
  const double dx = double(hx) - double(wp->x);
  const double dz = double(hz) - double(wp->z);
  return dx * dx + dz * dz <= double(radius) * double(radius);
  }
