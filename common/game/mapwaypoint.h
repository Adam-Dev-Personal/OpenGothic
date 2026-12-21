#pragma once

#include <cstdint>
#include <exception>
#include <optional>
#include <string>
#include <string_view>

// The one active map waypoint (L15, D111 #7), shared by all saves of a playthrough: stored in
// playthrough_<id>.ogmap (section "waypoint"), never in the save game. No Tempest or game code: save() and
// load() take any stream with Serialize's write(...) / read(...) interface (unit-tested in tests/debuginterface).
class MapWaypoint final {
  public:
    struct Waypoint {
      std::string world; // lower case, as MapPins::key(World::name())
      float       x = 0;
      float       z = 0;
      std::string label; // UTF-8, MapPins::clampLabel
      };

    // replaces the current waypoint; false if the world is empty or the position is not finite
    bool     set(std::string_view world, float x, float z, std::string_view label = {});
    bool     clear(); // false if there was none
    bool     has() const { return wp.has_value(); }
    auto     get() const -> const std::optional<Waypoint>& { return wp; }
    uint64_t revision() const { return rev; }

    // Reached radius (D111 #7): about 15 m, 1 m = 100 world units (MapFog::CellSize 1000 = 10 m).
    static constexpr float ReachedRadius = 1500.f;

    // true if a waypoint of `world` exists and the hero (hx, hz) is within `radius` of it, x/z only (inclusive).
    // A waypoint of another world is never reached. `world` is compared as MapPins::key.
    bool isReached(std::string_view world, float hx, float hz, float radius = ReachedRadius) const;

    // u8 present, then str world, f32 x, f32 z, str label
    template<class Stream>
    void save(Stream& fout) const {
      fout.write(uint8_t(wp ? 1 : 0));
      if(wp)
        fout.write(wp->world, wp->x, wp->z, wp->label);
      }

    template<class Stream>
    bool load(Stream& fin, std::string& error) {
      wp.reset();
      ++rev;
      try {
        uint8_t present = 0;
        fin.read(present);
        if(present == 0)
          return true;
        Waypoint w;
        fin.read(w.world, w.x, w.z, w.label);
        if(!set(w.world, w.x, w.z, w.label))
          error = "invalid waypoint dropped";
        return error.empty();
        }
      catch(const std::exception& e) {
        error = e.what();
        return false;
        }
      }

  private:
    std::optional<Waypoint> wp;
    uint64_t                rev = 0;
  };
