#include "mapnpcs.h"

#include <algorithm>
#include <cctype>

static const char* const kindIds[] = {"enemy", "friendly", "trader", "trainer", "trader_trainer"};
static_assert(sizeof(kindIds) / sizeof(kindIds[0]) == size_t(MapNpcs::Kind::Count));

const char* MapNpcs::kindId(Kind k) {
  return k < Kind::Count ? kindIds[size_t(k)] : "friendly";
  }

bool MapNpcs::kindFromId(std::string_view id, Kind& out) {
  for(size_t i = 0; i < size_t(Kind::Count); ++i)
    if(id == kindIds[i]) {
      out = Kind(i);
      return true;
      }
  return false;
  }

MapNpcs::Kind MapNpcs::merge(Kind had, Kind seen) {
  if(had >= Kind::Count)
    had = Kind::Friendly;
  if(seen >= Kind::Count)
    seen = Kind::Friendly;
  if((isTrader(had) || isTrader(seen)) && (isTrainer(had) || isTrainer(seen)))
    return Kind::TraderTrainer;
  return std::max(had, seen);
  }

MapNpcs::Kind MapNpcs::classify(const DialogFacts& facts) {
  if(facts.trade && facts.teach)
    return Kind::TraderTrainer;
  if(facts.trade)
    return Kind::Trader;
  if(facts.teach)
    return Kind::Trainer;
  return facts.hostile ? Kind::Enemy : Kind::Friendly;
  }

bool MapNpcs::isTeachInfo(std::string_view infoInstance) {
  const std::string name = normalizeName(infoInstance);
  for(std::string_view word : {"TEACH", "LEARN", "LERN", "LEHREN", "BEIBRINGEN", "TRAIN"})
    if(name.find(word) != std::string::npos)
      return true;
  return false;
  }

std::string MapNpcs::key(std::string_view world) {
  std::string ret(world);
  for(auto& c : ret)
    c = char(std::tolower(static_cast<unsigned char>(c)));
  return ret;
  }

bool MapNpcs::isValidName(std::string_view instance) {
  if(instance.empty() || instance.size() > MaxName)
    return false;
  for(char c : instance)
    if(!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'))
      return false;
  return true;
  }

std::string MapNpcs::normalizeName(std::string_view instance) {
  std::string ret(instance);
  for(auto& c : ret)
    c = char(std::toupper(static_cast<unsigned char>(c)));
  return ret;
  }

bool MapNpcs::add(std::vector<Tag>& list, std::string_view instance, Kind kind) {
  if(!isValidName(instance) || kind >= Kind::Count)
    return false;
  const std::string name = normalizeName(instance);
  auto it = std::find_if(list.begin(), list.end(), [&name](const Tag& t) { return t.instance == name; });
  if(it != list.end()) {
    const Kind k = merge(it->kind, kind);
    if(k == it->kind)
      return false;
    it->kind = k;
    return true;
    }
  if(list.size() >= MaxPerWorld)
    return false;
  list.push_back(Tag{name, kind});
  return true;
  }

bool MapNpcs::tag(std::string_view world, std::string_view instance, Kind kind) {
  if(world.empty() || !isValidName(instance))
    return false;
  if(!add(worlds[key(world)], instance, kind))
    return false;
  ++rev;
  return true;
  }

auto MapNpcs::find(std::string_view world, std::string_view instance) const -> const Tag* {
  const std::string name = normalizeName(instance);
  for(auto& t : tags(world))
    if(t.instance == name)
      return &t;
  return nullptr;
  }

auto MapNpcs::tags(std::string_view world) const -> const std::vector<Tag>& {
  static const std::vector<Tag> empty;
  auto                          it = worlds.find(key(world));
  return it != worlds.end() ? it->second : empty;
  }

void MapNpcs::clear() {
  worlds.clear();
  ++rev;
  }
