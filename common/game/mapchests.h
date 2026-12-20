#pragma once

#include <cstdint>
#include <exception>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

// Chests on the world map (T18, D-022): the containers the hero has interacted with, per world, stored in the
// save game as the optional entry "game/mapchests". The entry only says which chests were touched and where
// they stand; whether a chest is still locked or still holds items is read live from the container when the
// map is drawn (the world save already holds it). No Tempest or game code: save() and load() take any stream
// with Serialize's write(...) / read(...) interface, so the store is unit-tested in tests/debuginterface.
class MapChests final {
  public:
    struct Chest {
      std::string id;
      float       x = 0; // world position when it was touched
      float       z = 0;
      };

    static constexpr size_t MaxPerWorld = 512;
    static constexpr size_t MaxIdLength = 64;

    static std::string key(std::string_view world); // lower case, as MapZones::key

    // A touched chest is shown while it is still locked or still holds items.
    static bool isVisible(bool locked, size_t items) { return locked || items > 0; }

    // Stable id of a container: its vob name (lower case) when it has one that no other container of the world
    // shares, else its position "pos:x:y:z" (rounded). Never the mobsi index: that changes between builds.
    static std::string makeId(std::string_view vobName, float x, float y, float z, bool nameUnique);
    // ids: 1 to MaxIdLength printable ASCII characters
    static bool        isValidId(std::string_view id);

    // Marks a chest as touched; true if it was new. Idempotent per id. False for invalid ids and positions,
    // an unknown world name and a world that already holds MaxPerWorld chests.
    bool     touch(std::string_view world, std::string_view id, float x, float z);
    bool     isTouched(std::string_view world, std::string_view id) const;
    auto     chests(std::string_view world) const -> const std::vector<Chest>&;
    size_t   count(std::string_view world) const { return chests(world).size(); }
    uint64_t revision() const { return rev; }
    void     clear();

    template<class Stream>
    void save(Stream& fout) const {
      fout.write(uint32_t(worlds.size()));
      for(auto& [name, list] : worlds) {
        fout.write(name, uint32_t(list.size()));
        for(auto& c : list)
          fout.write(c.id, c.x, c.z);
        }
      }

    // An optional entry: a damaged one keeps the chests read so far. Returns false and the reason then.
    // Invalid and duplicate entries are dropped.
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
          const auto w = key(name);
          for(uint32_t r = 0; r < size; ++r) {
            Chest c;
            fin.read(c.id, c.x, c.z);
            add(w, c.id, c.x, c.z);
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
    bool add(const std::string& world, std::string_view id, float x, float z);

    std::unordered_map<std::string, std::vector<Chest>> worlds;
    uint64_t                                            rev = 0;
  };
