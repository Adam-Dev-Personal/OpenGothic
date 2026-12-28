#pragma once

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

#include "hinttable.h"
#include "maphintmarkers.h"

// Note topics of the journal on the map (L32-T1, docs/tech/map.md "General information"): which people and places the
// entries of a topic are about, from the "#note" lines of the hint table. The entries are the ones the player has, so
// nothing shows before it is learned. No Tempest or game code (unit-tested in tests/debuginterface).
namespace MapNoteTopics {

// The linked entries of a topic (cp1252 texts of the quest log), each once, in the order learned.
inline std::vector<const HintTable::Hint*> linked(const HintTable* table, const std::vector<std::string>& entries) {
  std::vector<const HintTable::Hint*> ret;
  if(table == nullptr)
    return ret;
  for(auto& e : entries)
    if(const auto* n = table->findNote(HintTable::logId(e));
       n != nullptr && std::find(ret.begin(), ret.end(), n) == ret.end())
      ret.push_back(n);
  return ret;
  }

// Targets of a linked entry in a world (lower case key, as MapPins::key)
inline std::vector<std::string> targets(const HintTable::Hint& note, std::string_view world) {
  return MapHintMarkers::targetsFor(&note, world, world, {}, false);
  }

struct Count {
  size_t entries     = 0; // learned entries with a target; a topic without any is not listed
  size_t entriesHere = 0; // of those, with a target in the world
  };

inline Count count(const HintTable* table, const std::vector<std::string>& entries, std::string_view world) {
  Count ret;
  for(auto* n : linked(table, entries)) {
    ++ret.entries;
    if(!targets(*n, world).empty())
      ++ret.entriesHere;
    }
  return ret;
  }

} // namespace MapNoteTopics
