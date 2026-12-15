#pragma once

#include <Tempest/Point>

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

class Serialize;

// Explored map cells per world, stored in the save game as the optional entry "game/mapfog"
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

    void     save(Serialize& fout) const;
    void     load(Serialize& fin);

  private:
    using Cells = std::unordered_set<uint64_t>;

    static uint64_t    pack(int32_t cx, int32_t cz);
    static std::string key(std::string_view world);
    const Cells*       cells(std::string_view world) const;

    std::unordered_map<std::string, Cells> worlds;
    uint64_t                               rev = 0;
  };
