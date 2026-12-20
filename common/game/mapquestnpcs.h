#pragma once

#include <cstddef>
#include <string_view>

// Quest NPCs on the world map (T17, D-023): a tagged NPC (T16) whose display name appears in an open quest of the
// quest log gets a highlighted marker. These are the pure matching rules, no Tempest or game code, so they are
// unit-tested in tests/debuginterface; which quests count and the cache are game code (GameSession).
// Texts and names are cp1252, as the game data: German umlauts and sharp s are letters, folded without a locale.
namespace MapQuestNpcs {

constexpr size_t MinName = 4;

// `name` as a whole word sequence of `text`, case-insensitive: "Lares" does not match "Laresto", "Lord Hagen"
// needs both words in a row (any non-letters between them). Word boundary = any byte that is not a letter.
bool containsName(std::string_view text, std::string_view name);
// generic names such as "Guard" or "Bauer" (German and English), case-insensitive
bool isGenericName(std::string_view name);
// Names worth looking for: at least MinName characters, not generic, and unique among the NPCs of the world
// (`count` = NPCs of the world with that display name).
bool isMatchableName(std::string_view name, size_t count);
bool matches(std::string_view text, std::string_view name, size_t count);

} // namespace MapQuestNpcs
