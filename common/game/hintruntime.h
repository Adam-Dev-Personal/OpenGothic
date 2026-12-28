#pragma once

#include <cstdint>
#include <deque>
#include <string>
#include <string_view>
#include <vector>

#include "hinttable.h"

class GameSession;

// Dialog hints at runtime (L15-H2, docs/tech/hints.md "Runtime"): when the hero hears a dialog line or gets a quest log
// entry that is in hints.tsv and not yet unlocked in this save, the hint is stored in GameSession::mapHints() and
// queued here. DialogMenu shows the "Hint unlocked" banner and opens the map for the front of the queue.
// One HintRuntime per GameSession. A record whose banner was shown is marked seen (MapHints::FlagSeen); records a
// save holds unseen (saved while their hint waited) are queued again once after loading (restore()).
class HintRuntime final {
  public:
    // the table is process-wide, loaded once on first use (GOTHIC.DAT must be loaded)
    struct TableStatus {
      bool        loaded = false; // false: the feature is off, see reason
      std::string reason;         // "no table", "bad header", "GOTHIC.DAT checksum differs from hints.tsv", ...
      std::string path;           // UTF-8
      size_t      rows     = 0;
      size_t      rejected = 0; // rows the hint store cannot hold, skipped
      size_t      linked   = 0; // hints that belong to a quest; only these can be on the map (L25-T1)
      size_t      notes    = 0; // journal entries of note topics with targets (L32-T1)
      };
    static const TableStatus& tableStatus();
    static const HintTable*   table(); // null while off

    // [GAME] mapHintAutoJump (default 1): open the map for a new hint whose target is in the current world
    static bool autoJump();

    using Source = HintTable::Source;

    struct Pending {
      std::string              id;
      std::string              world;   // the world of the stored record (lower case)
      std::vector<std::string> targets; // target keys of the table row for that world
      Source                   source    = Source::Dialog;
      bool                     inWorld   = false; // the target is in the world the hero is in
      bool                     anyWorld  = false; // the table has an any-world row (*) for the hint
      bool                     mapOpened = false; // the map was opened for this hint (H3 hook)
      };

    // a dialog line started: msg is the output unit name (SVM or info line)
    bool onDialogLine(GameSession& s, std::string_view msg);
    // a quest log entry was added: text in cp1252, as the script passes it
    bool onLogEntry(GameSession& s, std::string_view text);
    // both end here (also the debug action trigger_hint): stores the hint and queues it if it is new; returns true if
    // it was queued (the banner will show)
    bool trigger(GameSession& s, std::string_view id, Source source);

    // H3 hook: the hint the banner or the map is showing now, null if none. When the map opens for it, mapOpened is
    // set before DocumentMenu::show, so a map that sees pending() with mapOpened can focus its target.
    const Pending* pending() const { return queue.empty() ? nullptr : &queue.front(); }
    // queues the unseen records of the save once per session (the table must be on); true if any was queued
    bool           restore(GameSession& s);
    // recomputes inWorld of the front hint for the world the hero is in now (it may have changed while it waited)
    bool           updateInWorld(std::string_view worldName);
    // the front hint was shown: marks its record seen
    void           markSeen(GameSession& s);
    void           setMapOpened();
    void           pop(); // the front hint is done (banner shown, map closed)
    void           clear();
    size_t         queued() const { return queue.size(); }

  private:
    static Pending makePending(const HintTable& t, const MapHints& store, std::string_view id,
                               std::string_view worldName);

    std::deque<Pending> queue;
    bool                restored = false;
  };
