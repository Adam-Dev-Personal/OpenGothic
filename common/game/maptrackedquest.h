#pragma once

#include <cstdint>
#include <exception>
#include <string>
#include <string_view>

// The one journal topic tracked on the map, per save: a quest (L25-T1, docs/tech/map.md "Quest list") or a note topic
// (L32-T1, "General information"). Stored in the sidecar save_slot_<n>.ogmap (section "tracked"). Its name is the raw
// cp1252 topic of the quest log, the only id a topic has; empty = none. The kind goes with it, so a quest is never
// taken for a note topic of the same name. No Tempest or game code (unit-tested in tests/debuginterface).
class MapTrackedQuest final {
  public:
    static constexpr size_t MaxNameSize = 1024;

    enum class Kind : uint8_t {
      Quest = 0,
      Note  = 1,
      };

    const std::string& name() const { return topic; }
    Kind               kind() const { return type; }
    // the name if it is of that kind, else empty
    const std::string& name(Kind k) const {
      static const std::string none;
      return type == k ? topic : none;
      }
    uint64_t           revision() const { return rev; } // bumped on every change, for caches; not saved

    // empty stops tracking, whatever the kind; false (no change) if the name is too long
    bool set(std::string_view name, Kind k = Kind::Quest) {
      if(name.size() > MaxNameSize)
        return false;
      if(name.empty())
        k = Kind::Quest;
      if(topic != name || type != k) {
        topic = name;
        type  = k;
        ++rev;
        }
      return true;
      }

    // str name | u8 kind, only for a note topic: a quest is stored as before L32-T1, and older builds, which read the
    // name only, find no running quest of that name and drop it
    template<class Stream>
    void save(Stream& fout) const {
      fout.write(topic);
      if(type != Kind::Quest)
        fout.write(uint8_t(type));
      }

    template<class Stream>
    bool load(Stream& fin, std::string& error) {
      set({});
      try {
        std::string name;
        uint8_t     k = uint8_t(Kind::Quest);
        fin.read(name);
        if(!fin.atEnd())
          fin.read(k);
        if(k > uint8_t(Kind::Note))
          error = "unknown kind of topic";
        else if(set(name, Kind(k)))
          return true;
        else
          error = "topic name too long";
        }
      catch(const std::exception& e) {
        error = e.what();
        }
      return false;
      }

  private:
    std::string topic;
    Kind        type = Kind::Quest;
    uint64_t    rev  = 0;
    };
