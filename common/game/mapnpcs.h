#pragma once

#include <cstdint>
#include <exception>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

// NPC tags on the world map (T16, D-021): NPCs the hero has met, per world, by their script instance name,
// stored in the save game as the optional entry "game/mapnpcs". Friendly NPCs are tagged when the hero talks
// to them, enemies when the hero targets them; traders and trainers are recognised from the dialog. No Tempest
// or game code: save() and load() take any stream with Serialize's write(...) / read(...) interface, so the
// store is unit-tested in tests/debuginterface. Resolving a name to a live NPC is game code (GameSession).
class MapNpcs final {
  public:
    // Ordered by rank: a tag only ever moves up (Enemy < Friendly < Trader, Trainer < TraderTrainer).
    enum class Kind : uint8_t {
      Enemy,
      Friendly,
      Trader,
      Trainer,
      TraderTrainer,
      Count
      };

    struct Tag {
      std::string instance; // script instance name, upper case, e.g. "VLK_407_HAKON"
      Kind        kind = Kind::Friendly;
      };

    // what a dialog start tells about an NPC
    struct DialogFacts {
      bool hostile = false; // the NPC is hostile to the hero (Npc::isEnemy)
      bool trade   = false; // one of the offered infos has C_Info.trade set
      bool teach   = false; // one of the offered infos is a teaching info (isTeachInfo)
      };

    static constexpr size_t MaxPerWorld = 1024;
    static constexpr size_t MaxName     = 64;

    // stable ids for the debug interface and the docs: enemy, friendly, trader, trainer, trader_trainer
    static const char* kindId(Kind k);
    static bool        kindFromId(std::string_view id, Kind& out);
    // the kind a tag has after `seen` is recorded for an NPC tagged `had`: never lower, trader + trainer = both
    static Kind        merge(Kind had, Kind seen);
    static bool        isTrader(Kind k) { return k == Kind::Trader || k == Kind::TraderTrainer; }
    static bool        isTrainer(Kind k) { return k == Kind::Trainer || k == Kind::TraderTrainer; }

    // Kind from a dialog start: trade and teach infos win, otherwise hostile NPCs are enemies.
    static Kind classify(const DialogFacts& facts);
    // Teaching infos by the script naming convention of Gothic II (DIA_<npc>_TEACH..., ..._LEARN, ..._LERNEN,
    // ..._LEHREN, ..._BEIBRINGEN, ..._TRAIN...): the instance name of the info, case-insensitive. The info's
    // text is localised, so it is not used (see D-021 for the limits).
    static bool isTeachInfo(std::string_view infoInstance);

    // Records `kind` for an NPC of `world`; upgrades an existing tag (merge()). False if nothing changed, the
    // name is invalid or the world is full (MaxPerWorld new names; existing tags can still be upgraded).
    bool     tag(std::string_view world, std::string_view instance, Kind kind);
    auto     find(std::string_view world, std::string_view instance) const -> const Tag*;
    auto     tags(std::string_view world) const -> const std::vector<Tag>&;
    size_t   count(std::string_view world) const { return tags(world).size(); }
    uint64_t revision() const { return rev; }
    void     clear();

    static std::string key(std::string_view world);
    // instance names: letters, digits and '_', 1 to MaxName characters; stored in upper case
    static bool        isValidName(std::string_view instance);
    static std::string normalizeName(std::string_view instance);

    template<class Stream>
    void save(Stream& fout) const {
      fout.write(uint32_t(worlds.size()));
      for(auto& [name, list] : worlds) {
        fout.write(name, uint32_t(list.size()));
        for(auto& t : list)
          fout.write(t.instance, uint8_t(t.kind));
        }
      }

    // An optional entry: a damaged one keeps the tags read so far. Returns false and the reason then.
    // Unknown kinds (a later build) load as friendly; invalid names are dropped, duplicates merged.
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
            std::string instance;
            uint8_t     kind = 0;
            fin.read(instance, kind);
            add(list, instance, kind < uint8_t(Kind::Count) ? Kind(kind) : Kind::Friendly);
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
    static bool add(std::vector<Tag>& list, std::string_view instance, Kind kind);

    std::unordered_map<std::string, std::vector<Tag>> worlds;
    uint64_t                                          rev = 0;
  };
