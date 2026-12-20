#pragma once

#include <cstdint>
#include <exception>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

// The player's own map pins per world (world x/z), stored in the save game as the optional entry
// "game/mappins". No Tempest or game code: save() and load() take any stream with Serialize's
// write(...) / read(...) interface, so the store is unit-tested in tests/debuginterface.
class MapPins final {
  public:
    enum class Type : uint8_t {
      Merchant,
      Teacher,
      Loot,
      Quest,
      Danger,
      Note,
      Count
      };

    struct Pin {
      float       x    = 0;
      float       z    = 0;
      Type        type = Type::Note;
      std::string label; // UTF-8, at most MaxLabel characters
      };

    static constexpr size_t MaxPerWorld = 200;
    static constexpr size_t MaxLabel    = 24;

    // stable ids for the debug interface and the docs: merchant, teacher, loot, quest, danger, note
    static const char* typeId(Type t);
    static bool        typeFromId(std::string_view id, Type& out);

    // index of the new pin, or -1 if the world is full or the position is not finite
    int      add(std::string_view world, const Pin& pin);
    bool     remove(std::string_view world, size_t index);
    bool     setType(std::string_view world, size_t index, Type t);
    bool     setLabel(std::string_view world, size_t index, std::string_view label);
    auto     pins(std::string_view world) const -> const std::vector<Pin>&;
    size_t   count(std::string_view world) const { return pins(world).size(); }
    size_t   total() const; // pins of all worlds
    bool     isFull(std::string_view world) const { return count(world) >= MaxPerWorld; }
    uint64_t revision() const { return rev; }
    void     clear();

    static std::string key(std::string_view world);

    // Label editing: UTF-8 text, at most MaxLabel characters from a-z, A-Z, 0-9, space, '.' and the
    // German umlauts / sharp s (they are in the Gothic fonts). False if the character is refused.
    static bool   isLabelChar(char32_t ch);
    static bool   appendLabelChar(std::string& label, char32_t ch);
    static void   popLabelChar(std::string& label);
    static size_t labelLength(std::string_view label);
    // Valid UTF-8 cut to MaxLabel characters; control characters and invalid bytes are dropped.
    static std::string clampLabel(std::string_view label);
    // Windows-1252 bytes for the Gothic fonts; characters outside Latin-1 become '?'.
    static std::string labelToCp1252(std::string_view label);

    template<class Stream>
    void save(Stream& fout) const {
      fout.write(uint32_t(worlds.size()));
      for(auto& [name, list] : worlds) {
        fout.write(name, uint32_t(list.size()));
        for(auto& p : list)
          fout.write(p.x, p.z, uint8_t(p.type), p.label);
        }
      }

    // An optional entry: a damaged one keeps the pins read so far. Returns false and the reason then.
    template<class Stream>
    bool load(Stream& fin, std::string& error) {
      clear();
      try {
        uint32_t count = 0;
        fin.read(count);
        for(uint32_t i = 0; i < count; ++i) {
          std::string name;
          uint32_t    size = 0;
          fin.read(name, size);
          auto& list = worlds[key(name)];
          for(uint32_t r = 0; r < size; ++r) {
            Pin     p;
            uint8_t type = 0;
            fin.read(p.x, p.z, type, p.label);
            p.type  = type < uint8_t(Type::Count) ? Type(type) : Type::Note;
            p.label = clampLabel(p.label);
            if(list.size() < MaxPerWorld && isValid(p))
              list.push_back(std::move(p));
            }
          }
        }
      catch(const std::exception& e) {
        error = e.what();
        ++rev;
        return false;
        }
      ++rev;
      return true;
      }

  private:
    static bool isValid(const Pin& p);
    auto        list(std::string_view world, size_t index) -> std::vector<Pin>*;

    std::unordered_map<std::string, std::vector<Pin>> worlds;
    uint64_t                                          rev = 0;
  };
