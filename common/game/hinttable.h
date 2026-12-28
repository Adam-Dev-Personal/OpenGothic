#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

class MapHints;

// The dialog hint table hints.tsv (L15-H2, docs/tech/hints.md "Table format"): hint id -> rows of (world, target keys).
// Parsed as strictly as tools/dev/gen-hints.py reads it; any deviation leaves the table empty. No Tempest or game code
// (unit-tested in tests/debuginterface).
class HintTable final {
  public:
    enum class Source : uint8_t {
      Dialog,
      Log,
      };

    struct Row {
      std::string              world; // newworld.zen, oldworld.zen, addonworld.zen or * (any world)
      std::vector<std::string> targets;
      };

    struct Hint {
      std::string      id;
      Source           source = Source::Dialog;
      std::vector<Row> rows;  // in table order: sorted by world
      std::vector<uint32_t> quests; // fnv1a32 of the names of the quests it belongs to ("#quest" lines), often none
      };

    struct LoadResult {
      bool        ok = false;
      std::string reason;       // why the table is off, empty if ok
      size_t      count    = 0; // rows read
      size_t      rejected = 0; // well-formed rows the hint store cannot hold (id or name too long, bad zone id)
      size_t      linked   = 0; // hints that belong to at least one quest
      size_t      notes    = 0; // log entries of note topics with targets
      };

    static constexpr size_t MaxFileSize = 32u * 1024u * 1024u; // a larger file is "too large"

    // text: the whole file; gothicDatSha: SHA-256 (64 lower-case hex digits) of the GOTHIC.DAT the game loaded
    LoadResult parse(std::string_view text, std::string_view gothicDatSha);
    // reads the file and parses it; never throws
    LoadResult load(const std::u16string& path, std::string_view gothicDatSha);

    const Hint* find(std::string_view id) const;
    // the targets of an entry of a note topic ("#note" lines, L32-T1); null if it has none. These entries are no hints:
    // they need no table row and unlock nothing.
    const Hint* findNote(std::string_view id) const;
    // the row of `worldKey` (lower case, as MapPins::key), else the any-world row (*), else null
    static const Row* rowFor(const Hint& h, std::string_view worldKey);
    static bool       hasAnyWorldRow(const Hint& h);
    // quest: the name of a quest log topic (cp1252)
    static bool       belongsTo(const Hint& h, std::string_view quest);
    size_t      hintCount() const { return hints.size(); }
    size_t      rowCount() const { return rows; }

    // What unlocking a hint did, see unlock()
    struct Unlock {
      bool stored  = false; // a new record went into the store
      bool notify  = false; // stored, and at least one target is not covered by an earlier hint
      bool inWorld = false; // the hint has a target in the current world (or a target of any world)
      };

    // A hint the game just played (dialog line or log entry): stores one record per hint id in `store` (the first
    // target of the current world, else of the first row) unless the id is unlocked already. notify is false if every
    // target key was unlocked before by another hint (one notification per target, docs/tech/hints.md "Unlocking").
    // A record stored with notify false is marked seen at once (MapHints::FlagSeen: its banner is done).
    Unlock unlock(MapHints& store, std::string_view id, Source source, std::string_view world, int64_t time) const;

    // ids of stored records whose banner was not shown yet (no FlagSeen) and that are still in the table, in unlock
    // order: a save made while a hint waited, loaded again, shows it then (L15-H2 review M1)
    std::vector<std::string> unseen(const MapHints& store) const;

    // the target key a MapHints record can hold: place:<zone>/<key> is stored as zone:<zone>; "" if none
    static std::string storeTarget(std::string_view key);

    // hint id of a quest log entry: LOG_ + FNV-1a 32 of the entry text (cp1252 bytes, as the script passes it)
    static uint32_t    fnv1a32(std::string_view cp1252);
    static std::string logId(std::string_view cp1252);

    static constexpr std::string_view Magic  = "# opengothic-hints v";
    static constexpr std::string_view Header = "hint_id\tsource\tworld\ttargets";
    // a comment for builds that do not know it: "#quest", hint id, one or more quest name checksums (8 hex digits)
    static constexpr std::string_view QuestTag = "#quest";
    // the same: "#note", LOG_ id of a log entry, world, target keys as in a row
    static constexpr std::string_view NoteTag = "#note";

  private:
    void   clear();
    size_t readLinks(const std::vector<std::string_view>& lines);
    size_t readNotes(const std::vector<std::string_view>& lines);

    std::vector<Hint> hints; // sorted by id
    std::vector<Hint> notes; // sorted by id
    size_t            rows = 0;
  };

// SHA-256 (FIPS 180-4), incremental; used to bind hints.tsv to the loaded GOTHIC.DAT
class HintSha256 final {
  public:
    HintSha256();
    void        update(const void* data, size_t size);
    std::string hex(); // finishes the hash: 64 lower-case hex digits

  private:
    void block(const uint8_t* p);

    std::array<uint32_t, 8> h;
    std::array<uint8_t, 64> buf = {};
    size_t                  used  = 0;
    uint64_t                total = 0;
  };
