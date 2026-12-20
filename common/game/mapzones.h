#pragma once

#include <cstdint>
#include <exception>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

// World map zones (T15, D-020): named areas of a world with an outline in world x/z, and the zones the hero
// has discovered per world, stored in the save game as the optional entry "game/mapzones". The zone table is
// generated (mapzonedata.cpp, by tools/dev/gen-map-zones.py). No Tempest or game code: save() and load() take
// any stream with Serialize's write(...) / read(...) interface, so the store is unit-tested in
// tests/debuginterface.
class MapZones final {
  public:
    struct Point {
      float x = 0;
      float z = 0;
      };

    // a notable location inside a zone, shown on the map once the zone is discovered
    struct Place {
      std::string_view nameDe; // UTF-8
      std::string_view nameEn;
      Point            pos;
      };

    struct Zone {
      std::string_view       world;   // lower case, as MapPins::key(World::name())
      std::string_view       id;      // stable, saved
      std::string_view       nameDe;  // UTF-8, shown on the map
      std::string_view       nameEn;
      Point                  label;   // label position, inside the outline
      std::span<const Point> outline; // counter-clockwise, 6 to 30 points
      std::span<const Place> places;
      };

    static constexpr size_t MaxPerWorld = 256;
    static constexpr size_t MaxIdLength = 64;

    // the generated zone table of all worlds
    static std::span<const Zone> all();
    static const Zone*           find(std::string_view world, std::string_view id);
    static std::string           key(std::string_view world);

    // Point in polygon (even-odd rule); false for fewer than 3 points and non-finite positions.
    static bool  contains(std::span<const Point> poly, float x, float z);
    static float area(std::span<const Point> poly); // absolute
    // Triangles of a simple polygon (ear clipping), as index triples into poly; n - 2 triangles.
    static std::vector<uint16_t> triangulate(std::span<const Point> poly);

    // Marks the zones of `world` that contain x/z as discovered; returns how many were new.
    size_t   discover(std::string_view world, float x, float z);
    bool     discover(std::string_view world, std::string_view id);
    bool     isDiscovered(std::string_view world, std::string_view id) const;
    auto     discovered(std::string_view world) const -> const std::vector<std::string>&;
    size_t   count(std::string_view world) const { return discovered(world).size(); }
    uint64_t revision() const { return rev; }
    void     clear();

    // ids: lower-case letters, digits and '_', at most MaxIdLength characters
    static bool isValidId(std::string_view id);

    template<class Stream>
    void save(Stream& fout) const {
      fout.write(uint32_t(worlds.size()));
      for(auto& [name, list] : worlds) {
        fout.write(name, uint32_t(list.size()));
        for(auto& id : list)
          fout.write(id);
        }
      }

    // An optional entry: a damaged one keeps the zones read so far. Returns false and the reason then.
    // Ids that are not in the zone table are kept (a later table may know them), invalid ones are dropped.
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
            std::string id;
            fin.read(id);
            add(list, id);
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
    static bool add(std::vector<std::string>& list, std::string_view id);

    std::unordered_map<std::string, std::vector<std::string>> worlds;
    uint64_t                                                  rev = 0;
  };
