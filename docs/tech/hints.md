# Dialog hints: hint table and generator

A **hint** is a dialog line (or a quest log entry) that tells the hero where something is: a zone or place, a person, a group of monsters, an item or a waypoint. When the engine plays such a line it shows "Hint unlocked" and the map. This page covers the **hint table**, the offline tool that builds it and the engine side that reads it ([Runtime](#runtime)); the engine also marks the target on the map ([Map markers](#map-markers)). Decisions: [D-025](decisions.md#d-025-dialog-hint-table-generated-locally-ids-only-bound-to-gothicdat), [D-027](decisions.md#d-027-dialog-hints-at-runtime-lazy-table-one-record-per-hint-banner-then-paused-map), [D-035](decisions.md#d-035-the-map-shows-the-hints-of-one-tracked-quest).

| Part | Status |
| --- | --- |
| H1: generator `tools/dev/gen-hints.py`, table format, release bundling | done (this page) |
| H2: runtime (load the table, unlock, "Hint unlocked", open the map) | done ([Runtime](#runtime)) |
| H3: map marker for the unlocked target | done ([Map markers](#map-markers)) |
| L25-T1: quests of each hint, markers of the tracked quest only | done ([`link-quests`](#link-quests), [Map markers](#map-markers)) |
| L32-T1: people and places of the journal's note topics | done ([`link-notes`](#link-notes), [Map markers](#map-markers)) |

## Copyright rule

The table is generated from the game's own scripts and texts, which belong to the publisher (D111 #10). Therefore:

- **Nothing generated is committed.** No dialog text, no extracted game data, no hint table in the repo, in PRs or in screenshots. The repo holds only the generator, these docs and tests with made-up fixtures.
- The pipeline runs on the owner's machine against the local game data and writes to `~/Dev/OpenGothic-dev/generated/` (outside the repo).
- The final `hints.tsv` holds **ids only** (output-unit names, script symbol names, zone ids, waypoint names, a hash for log entries and quest names), never text. `make-release.sh` copies it into the release bundle at build time.

## Pipeline

```
GOTHIC.DAT + Ou.lsc + world dumps + mapzonedata.cpp
        │  extract
        ▼
hint-candidates.json ──ai-batch──► ai/batch-NNN.jsonl, keys.tsv, PROMPT.md, README.txt
        │                                 │  AI classification (dev-lead, not the script)
        │                                 ▼
        │                          ai/answers-NNN.jsonl
        └────────────── merge ◄───────────┘
                          ▼
                 hints-review.json ──review-sheet──► hints-review.html (owner reviews,
                          │                           exports hints-decisions.json)
                          └──────── build-table ◄──── hints-decisions.json
                                        ▼
       link-quests, link-notes ──► hints.tsv  ──make-release.sh──► OpenGothic.app/Contents/Resources/hints.tsv
```

All files except `hints.tsv` contain game text and are local only. `hints-review.html` is a local file opened from disk, never published.

### Generating the table

```sh
G=~/Dev/OpenGothic-dev/generated
python3 -I tools/dev/gen-hints.py extract --gamedata ~/Dev/OpenGothic-dev/gamedata --out $G
python3 -I tools/dev/gen-hints.py ai-batch --in $G/hint-candidates.json --out $G/ai --size 40
# dev-lead: run the classifier over $G/ai (README.txt holds the prompt to hand to the agent)
python3 -I tools/dev/gen-hints.py merge --candidates $G/hint-candidates.json --ai $G/ai --overrides $G/hints-overrides.json --out $G/hints-review.json
python3 -I tools/dev/gen-hints.py review-sheet --in $G/hints-review.json --out $G/hints-review.html
# owner: open hints-review.html, decide, "Export hints-decisions.json"
python3 -I tools/dev/gen-hints.py build-table --review $G/hints-review.json --decisions ~/Downloads/hints-decisions.json --out $G/hints.tsv
python3 -I tools/dev/gen-hints.py link-quests --table $G/hints.tsv --gamedata ~/Dev/OpenGothic-dev/gamedata
python3 -I tools/dev/gen-hints.py link-notes --table $G/hints.tsv --gamedata ~/Dev/OpenGothic-dev/gamedata --dumps $G/dumps --overrides $G/note-overrides.json --survey $G/L32-note-survey.md
```

Python 3 standard library only; `-I` keeps the game-data directory out of the import path. `extract` takes about 5 s.

Every output is written to `<file>.tmp` and then renamed over the target, so an interrupted run never leaves half a file. Every subcommand refuses to start when an output path (after resolving links) is one of its inputs, e.g. `merge --out` = `--candidates`, or `ai-batch --in` pointing at a batch file it would delete. `dat-sha --gamedata <dir>` prints the SHA-256 of the `GOTHIC.DAT` that `extract` would read (used by `make-release.sh`).

**Inputs of `extract`:**

- `--gamedata`: the game dir. `GOTHIC.DAT` and `Ou.lsc` come from `_work/Data/Scripts/_compiled/` and `_work/Data/Scripts/content/CUTSCENE/` (case-insensitive), else from the `Data/*.vdf` archives; `--gothic-dat` and `--ou` name the files directly. `Ou.bin` (binary output units) is not supported.
- `--dumps` (default `<out>/dumps`): `NEWWORLD.tsv`, `OLDWORLD.tsv`, `ADDONWORLD.tsv` from [`tools/dev/map-zones/dump-world.cpp`](../../tools/dev/map-zones/dump-world.cpp), the same dumps [`gen-map-zones.py`](../../tools/dev/gen-map-zones.py) uses (way net, freepoints, placed items). Without them waypoints, NPC homes, monster spawns and item places have no world or zone.
- `--zones` (default this repo's [`common/game/mapzonedata.cpp`](../../common/game/mapzonedata.cpp)): zone ids, names, outlines and notable places ([map.md](map.md#zones-t15)).

### What `extract` reads from the scripts

`GOTHIC.DAT` is parsed directly (symbol table and bytecode). The tool walks every function and records:

- `AI_Output(self, other, "<OU>")` and `AI_Output(other, self, ...)`: NPC lines and hero lines, by output unit; the info they belong to (`C_INFO` instances whose `information` function or one of its `Info_AddChoice` branches holds the call), its NPC and `description`.
- `B_LogEntry` / `Log_AddEntry` with a literal topic and text: quest log entries.
- `TA_*(self, h, m, h, m, "<WP>")` in daily routines: the NPC's home waypoint (the routine waypoint used most often, else the waypoint the NPC is inserted at); `Wld_InsertNpc(<INST>, "<WP>")` (monster spawns) and `Wld_InsertItem`, with the world taken from the startup or init function name or the waypoint.
- `C_NPC` names and guilds (humans vs monsters), `C_ITEM` names.

It then matches each NPC line and log entry against the vocabulary of the lookup tables (zone and place names in English and German plus a few aliases, NPC names, monster names with plurals, unique item names) and looks for place cues ("near", "behind", "you'll find", "where", "hinter", "bei", ...). A line becomes a **candidate** if it mentions a known target together with a cue, or answers a "where" question of the hero. Each target gets a confidence (strong cue 0.8, answer to a "where" question 0.7, weak cue 0.6, none 0.4; lowered for NPC and item mentions, single-word zone names, targets in another world than the speaker's and ambiguous names); targets at or above 0.6 are proposed without an AI answer.

### `hint-candidates.json`

`{schema: 1, kind: "hint-candidates", gothic_dat_sha256, sources, stats, candidates: [...], lookup: {...}}`

Each candidate: `id`, `source` (`dialog` or `log`), `tier` (`A` place cue and mention, `where` answer to a where-question, `B` weaker, `log`), `speaker` (NPC instance), `info` (C_INFO symbol), `context` (`info` or `choice`), `text`, `question` (the hero's preceding line, or the info's description or choice text), `topic` (log entries), `info_logs`, `targets: [{key, world, confidence, why}]`.

`lookup`: `zones` (world, id, names, places), `npcs` (instance → name, guild, home `{world, wp, x, z, zone}`), `monsters`, `spawns` (`monster:<INST>@<WP>` → world, zone, position), `items` (instance → name, placements), `waypoints` (per world: name → x, z, zone).

### AI batches

`ai-batch` writes `batch-001.jsonl` ... (up to `--size` candidates each; old batch files are removed first), `keys.tsv` (every valid target key: `key`, `world`, readable label), `PROMPT.md` (the classifier instructions) and `README.txt` (a one-paragraph prompt to hand to the agent that runs the pass, with the batch range). Each batch line holds the id, source, speaker and home zone, topic, info title, question, text, linked log entries and the candidate keys with labels.

The answers go to `answers-NNN.jsonl` in the same directory, one JSON object per candidate:

```json
{"id": "<candidate id>", "hint": true, "targets": ["zone:<id>", "npc:<INSTANCE>"], "note": "<short reason, own words>"}
```

The exact prompt is the `AI_PROMPT` and `LEAD_PROMPT` text in `gen-hints.py` (written to `PROMPT.md` and `README.txt`). Its core rules: one line per candidate, ids copied exactly, targets **only** from the candidate's keys or `keys.tsv`, `[]` when not a hint, a note of at most 12 words, never quote game text.

### `merge` and `hints-review.json`

`merge` reads every `answers*.jsonl` / `answers*.json` in `--ai` (a missing or empty dir is fine: then only the auto-matches count). Unreadable lines and unknown keys are dropped and counted. Per candidate:

- AI says hint with valid targets → proposal `accept` with those targets;
- AI says no hint → `reject`;
- no AI answer → `review` with the auto targets of confidence ≥ 0.6, or `none` if there are none.

**Target precision** ([D-033](decisions.md#d-033-hint-targets-as-precise-as-the-dialog-corrected-by-local-overrides)): a person has it or the line sends the player to someone → `npc:`; an exact spot → `place:`, `wp:`, `item:` or `monster:`; a general area → one or several `zone:`; no location → not a hint. A target is never more exact than the line.

**Overrides** (optional, `--overrides <file>`, local only like every file with game content): hand-written corrections that win over the AI answer and the automatic match.

```json
{"schema": 1, "kind": "hints-overrides", "gothic_dat_sha256": "<64 hex>",
 "overrides": {"<hint id>": {"hint": true, "targets": [{"key": "zone:<id>", "world": "newworld.zen"}], "note": "why"}}}
```

`hint: false` rejects the row. The run stops with a message if the file is missing or not valid JSON, is for another `GOTHIC.DAT`, names an id twice (also in another case) or an entry has a field other than `hint`, `targets` and `note`. Keys or worlds the game data lacks are dropped, unknown ids ignored, and a hint override left without a valid target changes nothing; each is reported with its id (and key). An override adds no rows. An overridden row has `origin: override` and `override_note`. Without `--overrides` the output is the same as before.

`stats --in hints-review.json [--table hints.tsv]` prints counts only (proposals, origins, target kinds), without game text, to compare runs.

`{schema: 1, kind: "hints-review", gothic_dat_sha256, rows: [...], keys: [[key, world, label], ...]}`; each row has `id`, `source`, `tier`, `speaker`, `speaker_name`, `home_world`, `title`, `question`, `text`, `topic`, `auto`, `ai`, `origin` (`ai`, `auto` or `override`), `proposal` and `proposed: [{key, world}]`.

### Review sheet

`review-sheet` writes one self-contained HTML file (data embedded, no network, no external files). One row per proposed hint (rows without a proposal too with "also candidates without a proposal"): the line, the hero's question, the speaker, the proposed targets as readable chips. Dialog rows come before log rows. Filters: world, source (default "dialogs + useful logs", see below; also "dialog", "log", "all"), state (undecided, all, accepted, rejected, new suggestion), text search. Per row: accept, reject, undo, remove a target (chip ×), add a target (search over all keys).

Keyboard: `j`/`k` or arrow keys move, `a` accept, `Enter` accept and go to the next row, `r` reject, `u` undo, `e` add a target (`Enter` in the target search picks the highlighted hit, `Escape` leaves it), `Backspace` remove the last target, `c` copy the key, Shift+c copy the text (Shift decides, so Caps Lock changes nothing), `/` text search. Keys pressed while a row's button has focus act on that row; `Enter` on a focused button presses that button; a held `Enter`, `a` or `r` decides one row only. With Cmd, Ctrl or Alt held the keys do nothing here, so the browser's own shortcuts (Cmd+C, Cmd+R, Cmd+A) work.

**New suggestion.** A stored decision keeps its own targets. If an override proposes others, the row shows "new suggestion" with yours and the suggested targets and a **use suggestion** button, which replaces the targets and keeps the decision (a rejected row stays rejected). `u` on that row brings the previous targets back once (also after a reload; kept under `og-hints-previous:<sha256>`, dropped for imported rows). A suggestion "not a hint" has no button. Nothing changes by itself.

**Copy.** Each row has **copy key** (the hint id) and **copy text** (the spoken line or log entry, not the hero's question). A short notice says which was copied, or "copy failed". The page uses the browser's clipboard API and falls back to a hidden text field, so it also works from `file://` without network.

**Log rule** (display only, [D-031](decisions.md#d-031-the-hint-review-page-shows-dialog-hints-and-only-useful-log-hints)). Dialog hints come first; a log row is *useful* if at least one of its proposed targets is not covered by any dialog row proposed as `accept`. Covered means the same (key, world); a `zone:<z>` target is also covered by a dialog `place:<z>/...` in the same world, but a dialog zone does not cover a narrower log place. `review-sheet` computes this from the proposals (your later decisions do not change it). The other log rows are hidden in the default view unless they have a stored decision or are candidates without a proposal shown by the checkbox; the counter says how many are hidden, and "log" and "all" show them. **A hidden log hint you never decide is not in the decisions export, so it does not end up in a `hints.tsv` built from that export** (`build-table` takes accepted decisions only, even for rows proposed as `accept`).

Only the decision values `accept`, `reject` and empty (undecided) are taken from `localStorage` or an imported file, with `<key> <world>` targets; anything else is dropped. Decisions are kept in the browser's `localStorage` (key `og-hints-decisions:<GOTHIC.DAT sha256>`) and exported with **Export hints-decisions.json** as a download; **Import** loads such a file back (asking first if it is for another `GOTHIC.DAT`).

```json
{"schema": 1, "kind": "hints-decisions", "gothic_dat_sha256": "<64 hex>",
 "decisions": {"<hint id>": {"decision": "accept", "targets": [{"key": "zone:<id>", "world": "newworld.zen"}]}}}
```

A decision without `targets` takes the row's proposed targets; bare key strings are accepted too (world: the speaker's if the key exists there, else the first).

### `build-table`

Writes `hints.tsv` from the accepted decisions only. It refuses when the decisions' `gothic_dat_sha256` differs from the review's (`--force` overrides) and skips, with a message, targets that are not valid keys of the given world, worlds other than the three game worlds and `*`, sources other than `[a-z_]+`, ids other than `[A-Z0-9_]+` and accepted hints left without a target. Keys, ids and sources are matched in full and ASCII only (a trailing newline or a non-ASCII letter fails), and the table text is checked again before it is written. The new table has no quest links: run `link-quests` and `link-notes` after it, in any order.

### `link-quests`

Adds the quests each hint belongs to as [`#quest` lines](#table-format-hintstsv-schema-1), read from the scripts only (no AI, no guessing). `--table` is replaced unless `--out` names another file; every other line stays byte for byte, so it can run again at any time. It refuses a table made for another `GOTHIC.DAT` and prints how many hints belong to a quest and how many do not.

A quest is a topic some script creates with `Log_CreateTopic(..., LOG_MISSION)`; topics that are only notes do not count.

| Hint | Quests |
| --- | --- |
| log entry | the topics this text is written to |
| dialog line | the topics that the function with the line creates, sets running or writes an entry to, itself or in a function it calls directly |
| dialog line without one | the same for the function that offers the choice (`Info_AddChoice`) the line belongs to |

A hint can belong to several quests. A line whose code touches no quest log has no link and never shows on the map ([Map markers](#map-markers)). Topics that are only set to success, failed or obsolete are not counted: the line then ends a quest.

### `link-notes`

Adds the people and places that the entries of the journal's note topics (`Log_CreateTopic(..., LOG_NOTE)`) are about as [`#note` lines](#table-format-hintstsv-schema-1). Scripts and world dumps only, no AI. `--table` is replaced unless `--out` names another file; every other line stays byte for byte, so it can run again at any time and does not depend on `link-quests`. It refuses a table made for another `GOTHIC.DAT`.

The script function that writes the entry decides:

| Entry | Targets |
| --- | --- |
| written in dialogs of one person, and its text names exactly one person | the person named, who need not be the one talking (an NPC of several instances: the one that writes the entry, else those that write notes) |
| the same, but it names several | the speaker if named, else none |
| the same, but it names nobody, in a topic of traders or teachers | the speaker |
| anything else: dialogs of several people, shared teaching functions, items, names nobody | none: a wrong marker is worse than none |

The world is that of the NPC in the world dumps (`--dumps`), `*` without a home.

`--overrides` is a local JSON file, never in the repo, that replaces the result for single entries: `{"schema": 1, "kind": "note-overrides", "gothic_dat_sha256": "...", "overrides": {"LOG_1A2B3C4D": {"targets": [{"key": "npc:<INSTANCE>", "world": "newworld.zen"}], "note": "why"}}}`; an empty `targets` list means none. `--survey` writes a local Markdown list of every entry with its targets or the reason it has none. It holds game text: never commit or publish it.

## Keys

| Thing | Format | Example |
| --- | --- | --- |
| Hint id, dialog | the line's output-unit name, upper case | `DIA_<NPC>_<TOPIC>_07_01` |
| Hint id, log entry | `LOG_` + FNV-1a 32 of the entry text, 8 upper-case hex digits | `LOG_1A2B3C4D` |
| Zone | `zone:<zone id>` | `zone:<id from mapzonedata.cpp>` |
| Notable place | `place:<zone id>/<place key>` | place key = lower-case ASCII slug of the place's English name |
| NPC (met or not) | `npc:<INSTANCE>` | script instance name, upper case |
| Monster group | `monster:<INSTANCE>@<WAYPOINT>` | the `Wld_InsertNpc` instance and waypoint |
| Item | `item:<INSTANCE>` | |
| Waypoint or freepoint | `wp:<WAYPOINT>` | |
| World | `newworld.zen`, `oldworld.zen`, `addonworld.zen`; `*` | `*` = no fixed world (NPC without a home, item that is only carried); the runtime looks the target up in the current world |

**Log hint id:** FNV-1a 32 (offset basis `0x811C9DC5`, prime `0x01000193`) over the entry text exactly as the script passes it to `B_LogEntry` / `Log_AddEntry`, encoded as cp1252 bytes. Log entries have no symbol of their own; the text is a string literal in `GOTHIC.DAT`, so the hash is stable for one `GOTHIC.DAT` and the runtime computes it from the same string.

Zone ids are not unique across worlds (`pass`, `swamp`): a key is always read together with its world.

## Table format (`hints.tsv`, schema 1)

ASCII text, LF line ends, tab-separated:

```
# opengothic-hints v1 gothic_dat_sha256=<64 lower-case hex>
hint_id	source	world	targets
DIA_<NPC>_<TOPIC>_07_01	dialog	newworld.zen	place:<zone>/<place>	npc:<INSTANCE>
DIA_<NPC>_<TOPIC>_07_01	dialog	oldworld.zen	zone:<zone>
LOG_1A2B3C4D	log	newworld.zen	zone:<zone>
#quest	LOG_1A2B3C4D	5E6F7A8B
#note	LOG_9C0D1E2F	newworld.zen	npc:<INSTANCE>
```

- Line 1: magic `# opengothic-hints`, schema `v1`, the SHA-256 of the `GOTHIC.DAT` the table was generated from.
- Line 2: column header (fixed text).
- Then one row per (hint, world): `hint_id`, `source` (`dialog` or `log`), `world` of the targets, and one or more target keys from column 4 on, in the reviewed order, no duplicates. A hint with targets in two worlds has two rows. Rows are sorted by hint id, then world.
- `#quest` lines (L25-T1, optional, written by [`link-quests`](#link-quests) after the rows): `#quest`, hint id, one or more quests. A quest is the FNV-1a 32 of its name in the quest log (cp1252 bytes, 8 upper-case hex digits, as for the log hint id). Builds before L25-T1 skip them as comments, so they read the same table. A malformed line or one for an unknown hint is skipped and never turns the table off.
- `#note` lines (L32-T1, optional, written by [`link-notes`](#link-notes) after the `#quest` lines): `#note`, log entry id, world (or `*`), one or more target keys as in a row. One line per entry and world, sorted by id, then world. The entry is no hint: it needs no row and unlocks nothing. Older builds skip these lines as comments. A line with a malformed id, world or key, or a second one for the same entry and world, is skipped as a whole and never turns the table off.
- Readers skip other lines starting with `#` after line 1 and ignore unknown sources. A different schema number means "not readable": feature off.

## Runtime contract (for H2/H3)

**Where the engine finds the table** (first match wins):

1. Dev: the environment variable `OG_HINTS` (absolute path). [`tools/dev/run-dev.sh`](../../tools/dev/run-dev.sh) sets it to `$OG_DEV_DIR/generated/hints.tsv` when it is unset; a value the caller set (a test table) is kept.
2. Release: `<app bundle>/Contents/Resources/hints.tsv`, i.e. `../Resources/hints.tsv` relative to the executable, bundled by [`make-release.sh`](../../tools/release/make-release.sh) ([release.md](release.md#the-release-bundle)).

**Binding to the game data:** the engine computes the SHA-256 of the `GOTHIC.DAT` it loaded and compares it with the header. Table missing, unreadable, other schema or a different checksum → the hint feature is off for the session and the engine writes **one** log line saying why (path and reason, e.g. `hints: off, GOTHIC.DAT checksum differs from hints.tsv`). Nothing else changes; no error dialog.

**Unlocking:** when an output unit listed as a `dialog` hint is played, or a log entry whose `LOG_` id is listed is added, the hint unlocks. The player gets one notification per **target key** (a key already unlocked by an earlier hint does not notify again). Targets in another world than the current one are allowed; the marker shows on that world's map. Monster, NPC and item targets resolve their position at runtime (live NPC, spawn waypoint, item placement) where possible.

## Runtime

Code: [`common/game/hinttable.*`](../../common/game/hinttable.h) (pure table reader, unlock rules, SHA-256, `LOG_` ids; unit-tested), [`common/game/hintruntime.*`](../../common/game/hintruntime.h) (table path and `GOTHIC.DAT` check, queue of pending notifications, owned by `GameSession`), [`common/ui/dialogmenu.*`](../../common/ui/dialogmenu.h) (when the banner and the map show).

**Loading.** The table is read once per process, on the first dialog tick with a running game (or the first debug-interface query): path as above, then the SHA-256 of the `GOTHIC.DAT` the game loaded (same lookup as the script loader: VDF archives first, then `_work/Data/Scripts/_compiled/`). The result is one log line, either `hints: on, <N> rows, <L> hints with a quest (<path>)` (`hints: on, <N> rows, <K> rejected, <L> hints with a quest (<path>)` when rows were skipped, see below) or `hints: off, <reason> (<path>)`. Reasons: `no table` (no file), `too large` (over 32 MB), `unreadable` (read error, non-ASCII text, a path that is not valid UTF-8 in `OG_HINTS` or the install path), `bad header` (magic, column line, hash not 64 lower-case hex, CRLF), `schema v<N> not supported`, `bad row <line>`, `GOTHIC.DAT unreadable`, `GOTHIC.DAT checksum differs from hints.tsv`. Any error leaves the whole table off (only rows the store cannot hold are skipped one by one, see below): no exceptions, no dialog. While off nothing is triggered, stored or shown.

**Strict rows.** Like `build-table`: ids `[A-Z0-9_]+`, sources `[a-z_]+`, the three worlds or `*`, target keys as in [Keys](#keys), at least one target, LF only. Rows with an unknown source are skipped (not counted). Well-formed rows the hint store cannot hold (an id over 64 characters, a target `MapHints` cannot normalise: a name over 64 or a key over 160 characters, a zone id that is not lower case) are skipped and counted as `rejected` in the log line and `data.hints.rejected`; the rest of the table stays on. Rejected as well, since the format says "no duplicates": a (hint, world) pair twice, a target twice in one row, one id with both known sources.

**Triggers.**

- Dialog: `DialogMenu::aiOutput`, only when a line really starts playing (not while the previous line still runs), with the output-unit name upper-cased. The hero's own lines count too (they are output units as well); the table only lists the lines that are hints.
- Log: `Log_AddEntry` / `B_LogEntry` (`GameScript::log_addentry`) with `LOG_` + FNV-1a 32 of the entry text. The text is hashed as the raw cp1252 bytes the script passes; the five bytes cp1252 leaves undefined (`0x81 0x8D 0x8F 0x90 0x9D`) hash as `?`, like `gen-hints.py`'s `encode("cp1252", "replace")`.
- Without a running game session nothing happens.

**Unlocking.** A hint id unlocks once per save: if the save's hint store ([map.md](map.md), T2's `MapHints`, sidecar file) already has the id, nothing happens, also for ids unlocked before the save was loaded. Otherwise one record is stored: the row of the current world if there is one, else the `*` row, else the first row; its first target, with `place:<zone>/<key>` stored as `zone:<zone>` (the store keeps zones, NPCs, items, waypoints and monster groups); world = that row's world (the current world for `*`); time = world time. The full target list stays in the table.

**Notification.** One notification per target key: when every target of the new hint is already covered by an earlier unlocked hint (its table rows in the same world, or the stored record for ids no longer in the table; `*` matches any world on either side), the hint is stored silently and marked seen. Otherwise a notification is queued:

1. The dialog line plays to its end. Meanwhile the dialog does not take the next line (`aiOutput`, `aiPrintScr` and `aiClose` wait), and skipping the line (`skipPhrase`) still shows the hint. Log hints wait until the current line is done. In a cutscene or video the notification waits until it is over.
2. **"Hint unlocked"** shows for about 1.5 s (English, top centre).
3. If the hint has a target in the world the hero is in when the banner ends (checked again then: the hero may have changed worlds while it waited) and `[GAME] mapHintAutoJump` is on (default 1): the world pauses (`Gothic::pushPause`), the map of the current world opens (`GameScript::playerWorldMap`; the pause starts only once the map is open, the map view the map key shows when the hero has no whole-world map; it needs no map item). When it closes, the pause ends and the dialog continues. Target only in another world, auto-jump off, or the map cannot open (a world without a map view such as Irdorath, Gothic I, another document already open): the banner only.

The pause is released on every exit (map closed, world change, session end, menu destroyed). When the banner is done the record gets the seen flag (`MapHints::FlagSeen`, bit 0 of the record flags). The queue belongs to the session: a world change keeps it (the hint shows in the new world), and after a load or a new game the session queues once the records of the save that are not seen yet and still in the table, so a save made while a hint waited shows it again after loading. A hero who is dead gets the banner only.

**H3 hook.** `GameSession::hintRuntime().pending()` returns the notification being shown (`id`, record `world`, the table `targets` of that world, `source`, `inWorld`) and `mapOpened`, which is set right before the map opens for it. While the map is open, `DialogMenu::hintPhase()` is `HintPhase::Map`. The map markers ([below](#map-markers)) read these to focus the view and pulse the marker.

**Debug interface.** `data.hints` (state, unlocked ids, pending notification) and the action `trigger_hint {id, kind?}`, which runs the same unlock path as a dialog line or log entry: [debug-interface.md](debug-interface.md).

## Map markers

L15-H3, [D-030](decisions.md#d-030-hint-map-markers-are-derived-from-the-hint-store). **The markers are not persisted** (only the name of the tracked quest or topic is, [map.md](map.md#storage-l15-t2)): no zip entry, no format change, `Serialize::Version` stays 55, a load never writes. Code: [`common/game/maphintmarkers.h`](../../common/game/maphintmarkers.h) (pure rules, unit-tested), `GameSession::mapHintMarkers()` (positions, works without the debug interface), `DocumentMenu` (focus, drawing, tooltip; [map.md](map.md#hint-markers-l15-h3)).

**Which hints** (L25-T1, `MapHintMarkers::isShown`). Only two kinds of the save's unlocked hints are on the map:

- hints that belong to the tracked quest ([map.md](map.md#quest-list-l25-t1)); without a tracked quest none;
- the pending hint while the map is open for it, whatever its quest and without changing what is tracked. When that map closes, the first rule decides again.

A hint without a quest link, a table without `#quest` lines or no table at all therefore means: only that one time. The filter runs before markers on one spot are merged, so a hidden hint never replaces a shown one. Areas and the focus follow from the markers.

While a [note topic](map.md#general-information-l32-t1) is tracked instead of a quest (L32-T1), the first rule shows nothing. The targets of the topic's learned entries for the current world and `*` are marked in the same way, with the entry's `LOG_` id as hint id. They come from the quest log and the `#note` lines and never enter the hint store.

**Which targets.** Every such record of the save's hint store (`MapHints`) whose world is the current one, also the silently stored ones. All targets of the table's rows for that world and `*`. A pending hint of a `*` row also marks its targets in a world other than the record's.

**Positions.**

| Key | Position | Tooltip name |
| --- | --- | --- |
| `zone:<id>` | label point of the zone ([map.md](map.md#zones-t15)) | English zone name |
| `place:<zone>/<key>` | the notable place whose English name slugs to `<key>` (as `gen-hints.py`), else the zone's label point | place name, else zone name |
| `npc:<INST>` | the living NPC of that instance in the current world, live | NPC display name |
| `monster:<INST>@<WP>` | the waypoint | display name of an NPC of the instance if one is loaded |
| `item:<INST>` | an item of that instance lying in the world (not in an inventory or container) | item name |
| `wp:<WP>` | the waypoint | none |

**Fallback.** A target without a position draws nothing. The hint's other targets (in the table usually a zone) are its fallback; a monster has its own waypoint. There is no other lookup. Markers of the same kind on the same spot are merged, the pending one keeps the flag.

**Focus on open.** `DocumentMenu::show()` fits the view once when the map opens for a pending hint (`pending()` with `mapOpened`), over the resolved targets of that hint: one zone or place target -> `focusOn(zone)`; else the union of the targets and zone outlines (a single point padded to 8000 units). A hint with `zone:` targets shows them as areas ([below](#areas)); one with only `place:` targets marks the place's zone as the selected area. Nothing resolved: whole map. It never runs again while the map is open, so panning and zooming stay with the player. Until the player changes the view, Esc closes the map (otherwise the first Esc would only undo the focus and the dialog would stay held).

The store keeps one position per hint and no per-target history, so what the marker shows is the state now (a moved NPC, a picked-up item), not where it was when the line was said.

### Areas

L15-T7b, [D-034](decisions.md#d-034-zone-targets-show-as-highlighted-areas). Every resolved `zone:` target is also drawn as an **area**: the zone's outline with a translucent fill in the hint colour, above fog and below names, markers and pins. A hint may have several `zone:` targets (schema 1 rows already allow it), so a broad description covers several zones. The zone's marker stays as it was.

- No area for a `zone:` target when the same hint has a more precise resolved target inside that outline (`npc:`, `monster:`, `wp:`, `item:`, or a `place:` that exists in the zone table). An NPC that has left the zone brings the area back.
- One area per zone, however many hints name it. Faint for stored hints; strong for the pending hint and for the hint whose marker is under the pointer. Neighbouring zone outlines overlap slightly, so a thin darker strip can show between two areas.
- Areas never reveal fog or discover a zone. Their outlines and triangles are cached with the marker list (`GameSession::mapHintAreas()`).
- Limits: areas are whole map zones, nothing finer. Without the table there are none.

The rules (`areas()`, `focusBounds()` in `maphintmarkers.h`) are unit-tested.

## Tests

Synthetic fixtures only (a tiny made-up script compiled into the DAT layout in the test, a made-up Ou.lsc, zone source and world dump, a minimal VDF):

```sh
python3 -I -B -m unittest discover -s tools/dev/tests
```

The engine side is covered by `tests/debuginterface/hinttests.cpp` (made-up table and ids, run by `DebugInterfaceTests`, see [debug-interface.md](debug-interface.md)): header and strict row rejects, checksum mismatch, missing file, unknown sources, `LOG_` vectors (same as `gen-hints.py`, including cp1252 and an undefined byte), SHA-256 vectors, once per hint and per target, ids already in a loaded save, multi-world and `*` rows; and the marker rules of `maphintmarkers.h` (key parser, place slug against the zone table, targets per world with and without the table, focus rectangle, merging, areas); and the quest links (parsing, malformed lines, which hints show for a tracked quest); and the note topics (`#note` lines, malformed ones, learned entries only, counts per world).

The Python tests cover the DAT parser and bytecode walk, instance fields, Ou.lsc, VDF lookup, zone parsing (C string escapes, point in polygon), the log id, candidate selection and the matcher, AI batches, merge with fake AI answers and overrides, the suggestion rule, stats, review-sheet escaping, the table round trip with the checksum guard, and `link-quests` (rules, choice functions, unchanged rows, another `GOTHIC.DAT`) and `link-notes` (who an entry is about, overrides, survey, guards, quest links and notes side by side).
