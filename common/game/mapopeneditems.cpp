#include "mapopeneditems.h"

#include <algorithm>

std::string MapOpenedItems::upper(std::string_view s) {
  std::string ret(s);
  for(auto& c : ret)
    if(c >= 'a' && c <= 'z')
      c = char(c - 'a' + 'A');
  return ret;
  }

bool MapOpenedItems::isValidName(std::string_view instance) {
  if(instance.empty() || instance.size() > MaxNameSize)
    return false;
  for(char c : instance)
    if(!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'))
      return false;
  return true;
  }

bool MapOpenedItems::add(std::string_view instance) {
  if(!isValidName(instance) || list.size() >= MaxItems)
    return false;
  auto name = upper(instance);
  if(std::find(list.begin(), list.end(), name) != list.end())
    return false;
  list.push_back(std::move(name));
  ++rev;
  return true;
  }

bool MapOpenedItems::contains(std::string_view instance) const {
  const auto name = upper(instance);
  return std::find(list.begin(), list.end(), name) != list.end();
  }

void MapOpenedItems::clear() {
  list.clear();
  ++rev;
  }
