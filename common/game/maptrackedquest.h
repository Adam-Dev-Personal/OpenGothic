#pragma once

#include <cstdint>
#include <exception>
#include <string>
#include <string_view>

// The one quest tracked on the map (L25-T1, docs/tech/map.md "Quest list"), per save: stored in the sidecar
// save_slot_<n>.ogmap (section "tracked"). Its name is the raw cp1252 topic of the quest log, the only id a quest has;
// empty = none. No Tempest or game code (unit-tested in tests/debuginterface).
class MapTrackedQuest final {
  public:
    static constexpr size_t MaxNameSize = 1024;

    const std::string& name() const { return quest; }
    uint64_t           revision() const { return rev; } // bumped on every change, for caches; not saved

    // empty stops tracking; false (no change) if the name is too long
    bool set(std::string_view name) {
      if(name.size() > MaxNameSize)
        return false;
      if(quest != name) {
        quest = name;
        ++rev;
        }
      return true;
      }

    // str name
    template<class Stream>
    void save(Stream& fout) const {
      fout.write(quest);
      }

    template<class Stream>
    bool load(Stream& fin, std::string& error) {
      set({});
      try {
        std::string name;
        fin.read(name);
        if(set(name))
          return true;
        error = "quest name too long";
        }
      catch(const std::exception& e) {
        error = e.what();
        }
      return false;
      }

  private:
    std::string quest;
    uint64_t    rev = 0;
  };
