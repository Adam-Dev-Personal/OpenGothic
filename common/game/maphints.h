#pragma once

#include <cstdint>
#include <exception>
#include <string>
#include <string_view>
#include <vector>

// Dialog hints the hero has unlocked (L15 phase 2), per save: stored in the sidecar save_slot_<n>.ogmap
// (section "hints"). A monotonic list of {hint id, target key, world, unlock time, flags}. No Tempest or game
// code (unit-tested in tests/debuginterface).
//   hint id:    upper-case letters, digits and '_' (stable ids from the hint table)
//   target key: zone:<zone id> | npc:<INSTANCE> | monster:<INSTANCE>@<WAYPOINT> | item:<INSTANCE> | wp:<WAYPOINT>
class MapHints final {
  public:
    static constexpr size_t  MaxHints     = 4096;
    static constexpr size_t  MaxIdSize    = 64;
    static constexpr size_t  MaxTargetSize = 160;
    static constexpr uint8_t FlagSeen     = 0x1;

    struct Hint {
      std::string id;       // upper case
      std::string target;   // normalised target key
      std::string world;    // lower case, as MapPins::key(World::name())
      int64_t     unlocked = 0; // world time in ms (gtime::toInt) when it was unlocked
      uint8_t     flags    = 0;
      };

    // upper-cases the id; false if the id or target is invalid, the id is already unlocked or the list is full
    bool        unlock(std::string_view id, std::string_view target, std::string_view world, int64_t time);
    bool        contains(std::string_view id) const { return find(id) != nullptr; }
    const Hint* find(std::string_view id) const;
    bool        markSeen(std::string_view id);
    auto        hints() const -> const std::vector<Hint>& { return list; } // in unlock order
    size_t      count() const { return list.size(); }
    uint64_t    revision() const { return rev; }
    void        clear();

    static bool isValidId(std::string_view id);
    // the normalised key ("" if invalid): kind in lower case; instance and waypoint names in upper case
    static std::string normalizeTarget(std::string_view target);

    // u32 n, n x (str id, str target, str world, i64 unlocked, u8 flags)
    template<class Stream>
    void save(Stream& fout) const {
      fout.write(uint32_t(list.size()));
      for(auto& h : list)
        fout.write(h.id, h.target, h.world, h.unlocked, h.flags);
      }

    // a damaged section keeps the hints read so far; unknown target kinds of newer builds are kept
    template<class Stream>
    bool load(Stream& fin, std::string& error) {
      clear();
      try {
        uint32_t n = 0;
        fin.read(n);
        for(uint32_t i = 0; i < n; ++i) {
          Hint h;
          fin.read(h.id, h.target, h.world, h.unlocked, h.flags);
          insert(std::move(h), true);
          }
        }
      catch(const std::exception& e) {
        error = e.what();
        return false;
        }
      return true;
      }

  private:
    bool insert(Hint h, bool lenient);
    static std::string keepUnknownTarget(std::string_view target);

    std::vector<Hint> list;
    uint64_t          rev = 0;
  };
