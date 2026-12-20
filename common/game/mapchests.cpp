#include "mapchests.h"

#include <algorithm>
#include <cctype>
#include <cmath>

std::string MapChests::key(std::string_view world) {
  std::string ret(world);
  for(auto& c : ret)
    c = char(std::tolower(static_cast<unsigned char>(c)));
  return ret;
  }

bool MapChests::isValidId(std::string_view id) {
  if(id.empty() || id.size() > MaxIdLength)
    return false;
  for(char c : id)
    if(c < 0x20 || c > 0x7e)
      return false;
  return true;
  }

std::string MapChests::makeId(std::string_view vobName, float x, float y, float z, bool nameUnique) {
  if(nameUnique && !vobName.empty()) {
    auto id = "name:" + key(vobName);
    if(isValidId(id))
      return id;
    }
  auto r = [](float v) { return std::isfinite(v) ? std::to_string(long(std::lround(v))) : std::string("0"); };
  return "pos:" + r(x) + ":" + r(y) + ":" + r(z);
  }

bool MapChests::add(const std::string& world, std::string_view id, float x, float z) {
  if(world.empty() || !isValidId(id) || !std::isfinite(x) || !std::isfinite(z))
    return false;
  auto& list = worlds[world];
  if(list.size() >= MaxPerWorld ||
     std::find_if(list.begin(), list.end(), [&](const Chest& c) { return c.id == id; }) != list.end())
    return false;
  list.push_back(Chest{std::string(id), x, z});
  return true;
  }

bool MapChests::touch(std::string_view world, std::string_view id, float x, float z) {
  if(!add(key(world), id, x, z))
    return false;
  ++rev;
  return true;
  }

bool MapChests::isTouched(std::string_view world, std::string_view id) const {
  auto& list = chests(world);
  return std::find_if(list.begin(), list.end(), [&](const Chest& c) { return c.id == id; }) != list.end();
  }

auto MapChests::chests(std::string_view world) const -> const std::vector<Chest>& {
  static const std::vector<Chest> empty;
  auto                            it = worlds.find(key(world));
  return it != worlds.end() ? it->second : empty;
  }

void MapChests::clear() {
  worlds.clear();
  ++rev;
  }
