#include "mapquestnpcs.h"

// Generic display names many NPCs share; folded (lower case cp1252). Single words, and the multi-word titles the
// German and English game data use. Names shorter than MinName (Ork, Orc, Man) are rejected anyway.
static constexpr std::string_view genericNames[] = {
    // German (octal \344 = \xE4 before hex digits: a hex escape would swallow the following 'c')
    "arbeiter", "bandit", "bauer", "b\xE4uerin", "bettler", "buddler", "b\xFCrger", "b\xFCrgerin", "dieb", "diener",
    "drachenj\xE4ger", "feuermagier", "fischer", "frau", "fremder", "gardist", "gast", "handwerker", "h\xE4ndler",
    "j\xE4ger", "junge", "kind", "knecht", "koch", "lehrling", "leibw\344chter", "magd", "magier", "mann", "matrose",
    "miliz", "milizsoldat", "novize", "paladin", "pirat", "ritter", "schatten", "schmied", "schmuggler", "sch\xFCrfer",
    "schwarzmagier", "seemann", "sklave", "soldat", "s\xF6ldner", "stadtwache", "templer", "torwache", "wache",
    "waldl\xE4ufer", "wassermagier", "w\344chter", "wirt",
    // English (bandit and paladin are in both)
    "apprentice", "beggar", "blacksmith", "bodyguard", "child", "citizen", "city guard", "cook", "craftsman", "digger",
    "dragon hunter", "farmer", "farmhand", "fire mage", "fisherman", "gate guard", "girl", "guard", "guest", "hunter",
    "innkeeper", "knight", "laborer", "landlord", "mage", "magician", "mercenary", "merchant", "militia", "militiaman",
    "novice", "peasant", "pirate", "ranger", "sailor", "servant", "shadow", "slave", "smith", "smuggler", "soldier",
    "stranger", "templar", "thief", "trader", "warrior", "watchman", "water mage", "woman", "worker"};

// letters: ASCII and the cp1252 umlauts and sharp s of the German game data
static bool isLetter(unsigned char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == 0xC4 || c == 0xD6 || c == 0xDC || c == 0xE4 ||
         c == 0xF6 || c == 0xFC || c == 0xDF;
  }

// lower case without a locale: tolower() of bytes above 127 depends on the C locale
static unsigned char fold(unsigned char c) {
  if((c >= 'A' && c <= 'Z') || c == 0xC4 || c == 0xD6 || c == 0xDC)
    return static_cast<unsigned char>(c + 0x20);
  return c;
  }

static bool equalFolded(std::string_view a, std::string_view b) {
  if(a.size() != b.size())
    return false;
  for(size_t i = 0; i < a.size(); ++i)
    if(fold(static_cast<unsigned char>(a[i])) != fold(static_cast<unsigned char>(b[i])))
      return false;
  return true;
  }

// the next run of letters of `s` at or after `pos`; `pos` moves behind it. False if there is none.
static bool nextWord(std::string_view s, size_t& pos, std::string_view& word) {
  while(pos < s.size() && !isLetter(static_cast<unsigned char>(s[pos])))
    ++pos;
  if(pos >= s.size())
    return false;
  const size_t begin = pos;
  while(pos < s.size() && isLetter(static_cast<unsigned char>(s[pos])))
    ++pos;
  word = s.substr(begin, pos - begin);
  return true;
  }

bool MapQuestNpcs::containsName(std::string_view text, std::string_view name) {
  size_t           np = 0;
  std::string_view first;
  if(!nextWord(name, np, first))
    return false;
  const size_t     rest = np;
  size_t           tp   = 0;
  std::string_view word;
  while(nextWord(text, tp, word)) {
    if(!equalFolded(word, first))
      continue;
    // the remaining words of the name must follow in the text
    size_t           n = rest, t = tp;
    std::string_view nw, tw;
    bool             ok = true;
    while(ok && nextWord(name, n, nw))
      ok = nextWord(text, t, tw) && equalFolded(tw, nw);
    if(ok)
      return true;
    }
  return false;
  }

bool MapQuestNpcs::isGenericName(std::string_view name) {
  for(auto g : genericNames)
    if(equalFolded(name, g))
      return true;
  return false;
  }

bool MapQuestNpcs::isMatchableName(std::string_view name, size_t count) {
  return name.size() >= MinName && count <= 1 && !isGenericName(name);
  }

bool MapQuestNpcs::matches(std::string_view text, std::string_view name, size_t count) {
  return isMatchableName(name, count) && containsName(text, name);
  }
