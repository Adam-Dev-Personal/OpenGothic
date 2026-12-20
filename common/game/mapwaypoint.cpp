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
