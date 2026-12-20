#pragma once

#include <Tempest/Point>

#include <cstdint>
#include <exception>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

// Explored map cells per world, stored in the save game as the optional entry "game/mapfog" and in the map
// sidecar (section "fog", D-024). save() and load() take any stream with Serialize's write(...) / read(...).
class MapFog final {
  public:
    static constexpr int32_t CellSize     = 1000;
    static constexpr int32_t RevealRadius = 4;

    static int32_t cellOf(float v);

    bool     reveal(std::string_view world, const Tempest::Vec3& pos, int32_t radiusCells);
    bool     isRevealed(std::string_view world, int32_t cx, int32_t cz) const;
    size_t   count(std::string_view world) const;
    uint64_t revision() const { return rev; }
    void     clear();

    template<class Stream>
    void save(Stream& fout) const {
      fout.write(uint32_t(worlds.size()));
      for(auto& [name, c] : worlds) {
        fout.write(name, uint32_t(c.size()));
        for(auto i : c)
          fout.write(int32_t(i >> 32), int32_t(i & 0xFFFFFFFF));
        }
      }

    // An optional entry: a damaged one keeps the cells read so far. Returns false and the reason then.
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
          auto& c = worlds[key(name)];
          for(uint32_t r = 0; r < size; ++r) {
            int32_t cx = 0, cz = 0;
            fin.read(cx, cz);
            c.insert(pack(cx, cz));
            }
          }
        }
      catch(const std::exception& e) {
        error = e.what();
        return false;
        }
      return true;
      }

  private:
    using Cells = std::unordered_set<uint64_t>;

    static uint64_t    pack(int32_t cx, int32_t cz);
    static std::string key(std::string_view world);
    const Cells*       cells(std::string_view world) const;

    std::unordered_map<std::string, Cells> worlds;
    uint64_t                               rev = 0;
  };
