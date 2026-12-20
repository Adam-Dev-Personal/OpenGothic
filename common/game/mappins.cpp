#include "mappins.h"

#include <cctype>
#include <cmath>

static const char* const typeIds[] = {"merchant", "teacher", "loot", "quest", "danger", "note"};
static_assert(sizeof(typeIds) / sizeof(typeIds[0]) == size_t(MapPins::Type::Count));

const char* MapPins::typeId(Type t) {
  return t < Type::Count ? typeIds[size_t(t)] : "note";
  }

bool MapPins::typeFromId(std::string_view id, Type& out) {
  for(size_t i = 0; i < size_t(Type::Count); ++i)
    if(id == typeIds[i]) {
      out = Type(i);
      return true;
      }
  return false;
  }

std::string MapPins::key(std::string_view world) {
  std::string ret(world);
  for(auto& c : ret)
    c = char(std::tolower(static_cast<unsigned char>(c)));
  return ret;
  }

bool MapPins::isValid(const Pin& p) {
  return std::isfinite(p.x) && std::isfinite(p.z) && p.type < Type::Count;
  }

auto MapPins::pins(std::string_view world) const -> const std::vector<Pin>& {
  static const std::vector<Pin> empty;
  auto                          it = worlds.find(key(world));
  return it != worlds.end() ? it->second : empty;
  }

auto MapPins::list(std::string_view world, size_t index) -> std::vector<Pin>* {
  auto it = worlds.find(key(world));
  if(it == worlds.end() || index >= it->second.size())
    return nullptr;
  return &it->second;
  }

size_t MapPins::total() const {
  size_t n = 0;
  for(auto& [name, list] : worlds)
    n += list.size();
  return n;
  }

int MapPins::add(std::string_view world, const Pin& pin) {
  if(world.empty() || !isValid(pin))
    return -1;
  auto& l = worlds[key(world)];
  if(l.size() >= MaxPerWorld)
    return -1;
  Pin p   = pin;
  p.label = clampLabel(pin.label);
  l.push_back(std::move(p));
  ++rev;
  return int(l.size() - 1);
  }

bool MapPins::remove(std::string_view world, size_t index) {
  auto l = list(world, index);
  if(l == nullptr)
    return false;
  l->erase(l->begin() + std::ptrdiff_t(index));
  ++rev;
  return true;
  }

bool MapPins::setType(std::string_view world, size_t index, Type t) {
  auto l = list(world, index);
  if(l == nullptr || t >= Type::Count)
    return false;
  (*l)[index].type = t;
  ++rev;
  return true;
  }

bool MapPins::setLabel(std::string_view world, size_t index, std::string_view label) {
  auto l = list(world, index);
  if(l == nullptr)
    return false;
  (*l)[index].label = clampLabel(label);
  ++rev;
  return true;
  }

void MapPins::clear() {
  worlds.clear();
  ++rev;
  }

bool MapPins::isLabelChar(char32_t ch) {
  if((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == ' ' || ch == '.')
    return true;
  // ä ö ü Ä Ö Ü ß
  return ch == 0xE4 || ch == 0xF6 || ch == 0xFC || ch == 0xC4 || ch == 0xD6 || ch == 0xDC || ch == 0xDF;
  }

static void appendUtf8(std::string& s, char32_t ch) {
  if(ch < 0x80) {
    s.push_back(char(ch));
    }
  else if(ch < 0x800) {
    s.push_back(char(0xC0 | (ch >> 6)));
    s.push_back(char(0x80 | (ch & 0x3F)));
    }
  else if(ch < 0x10000) {
    s.push_back(char(0xE0 | (ch >> 12)));
    s.push_back(char(0x80 | ((ch >> 6) & 0x3F)));
    s.push_back(char(0x80 | (ch & 0x3F)));
    }
  else {
    s.push_back(char(0xF0 | (ch >> 18)));
    s.push_back(char(0x80 | ((ch >> 12) & 0x3F)));
    s.push_back(char(0x80 | ((ch >> 6) & 0x3F)));
    s.push_back(char(0x80 | (ch & 0x3F)));
    }
  }

// Next code point of valid UTF-8 at s[i]; advances i. Invalid bytes give U+FFFD and advance by one.
static char32_t nextUtf8(std::string_view s, size_t& i) {
  const auto c0 = uint8_t(s[i]);
  size_t     n  = 0;
  char32_t   ch = 0;
  if(c0 < 0x80) {
    ++i;
    return c0;
    }
  if((c0 & 0xE0) == 0xC0) {
    n  = 1;
    ch = char32_t(c0 & 0x1F);
    }
  else if((c0 & 0xF0) == 0xE0) {
    n  = 2;
    ch = char32_t(c0 & 0x0F);
    }
  else if((c0 & 0xF8) == 0xF0) {
    n  = 3;
    ch = char32_t(c0 & 0x07);
    }
  else {
    ++i;
    return 0xFFFD;
    }
  if(i + n >= s.size()) {
    ++i;
    return 0xFFFD;
    }
  for(size_t k = 1; k <= n; ++k) {
    const auto c = uint8_t(s[i + k]);
    if((c & 0xC0) != 0x80) {
      ++i;
      return 0xFFFD;
      }
    ch = char32_t((ch << 6) | char32_t(c & 0x3F));
    }
  static const char32_t minimum[] = {0, 0x80, 0x800, 0x10000};
  if(ch < minimum[n] || ch > 0x10FFFF || (ch >= 0xD800 && ch <= 0xDFFF)) {
    ++i;
    return 0xFFFD;
    }
  i += n + 1;
  return ch;
  }

size_t MapPins::labelLength(std::string_view label) {
  size_t n = 0;
  for(size_t i = 0; i < label.size();) {
    nextUtf8(label, i);
    ++n;
    }
  return n;
  }

bool MapPins::appendLabelChar(std::string& label, char32_t ch) {
  if(!isLabelChar(ch) || labelLength(label) >= MaxLabel)
    return false;
  appendUtf8(label, ch);
  return true;
  }

void MapPins::popLabelChar(std::string& label) {
  while(!label.empty()) {
    const auto c = uint8_t(label.back());
    label.pop_back();
    if((c & 0xC0) != 0x80)
      break;
    }
  }

std::string MapPins::clampLabel(std::string_view label) {
  std::string ret;
  size_t      n = 0;
  for(size_t i = 0; i < label.size() && n < MaxLabel;) {
    const char32_t ch = nextUtf8(label, i);
    if(ch == 0xFFFD || ch < 0x20 || ch == 0x7F)
      continue;
    appendUtf8(ret, ch);
    ++n;
    }
  return ret;
  }

std::string MapPins::labelToCp1252(std::string_view label) {
  std::string ret;
  for(size_t i = 0; i < label.size();) {
    const char32_t ch = nextUtf8(label, i);
    ret.push_back(ch < 0x100 && (ch >= 0xA0 || ch < 0x80) ? char(uint8_t(ch)) : '?');
    }
  return ret;
  }
