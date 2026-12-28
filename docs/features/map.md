# World map

## Status

**In progress** (task T2, after the [mouse cursor](mouse-cursor.md)). Built in three phases; phases 1 (T2a, T2b) and 2 (T2c) are done, the map can be zoomed (T14), shows the areas you have visited (T15), the people you have met (T16) and which of them your running quests are about (T17):

| Phase | Part | Status | Adds |
| --- | --- | --- | --- |
| 1 | T2a | done | M opens the map of the current world with your position, even without a map item |
| 1 | T2b | done | fog of war over unexplored areas |
| 2 | T2c | done | own pins with icons and labels |
| 2 | T14 | done | zoom and drag the map; smaller pins that grow when zooming in; fog only on the parchment |
| 2 | T15 | done | zones: areas you have visited are named on the map; pointing at one outlines it |
| 2 | T18 | done | chests you have used stay marked while they are locked or not empty |
| 3 | T16 | done | people you have met: tags for NPCs you talked to or targeted, with trader and teacher icons; zone names easier to read |
| 3 | T17 | done | quest people: people you have met who are named in a running quest get a gold ring |
| 3 | L15-H2 | done | dialog hints: a line or log entry that tells you where something is shows "Hint unlocked" and opens the map |
| 3 | L15-H3 | done | the hint's target is marked on the map |
| 3 | L25-T1 | done | quest list on the map: track a quest to see its hints |
| 3 | L32-T1 | done | general information on the map: track a journal topic (traders, teachers) to see its people |

Details on this page may change while the feature is built; the page is updated with each phase.

## What it does

### Phase 1: map and fog of war

- Press **M** to open the map of the world you are in: Khorinis, the Valley of Mines or Jharkendar. *(T2a, done)*
- Your position and facing are shown on the map as an arrow. *(T2a, done)*
  - The arrow is a large gold arrowhead with a dark outline on a pale glow, so it is easy to see on the light parchment and on the dark fog. Its tip points the way you are facing. It is always drawn on top of pins, people markers and fog, and grows a little when you zoom in. *(L15-T1)*
- You do not need a map item. Without a map of the world you are in, M shows that world's map straight away, without the unfolding animation, and covers the areas you have not explored yet with fog of war. *(T2a, T2b)*
- Exploring reveals the map: everything within about 40 m of your hero is uncovered as you walk around (checked about once per second). *(T2b)*
- Buying or finding the map of the world reveals everything: with a map of the whole world (for example the Khorinis map from the cartographer, or a mission map of Khorinis), M uses that item as in the original game, so the hero unfolds it and the full map is shown without fog. *(T2b)*
- Partial maps reveal only their region: with the Khorinis city map (and no map of the whole island), the fog view shows the city uncovered in addition to the areas you explored. The city map itself can still be read from the inventory. *(T2b)*
- Maps of other worlds do not help: in the Valley of Mines with only the Khorinis map, M shows the valley with fog. *(T2b)*
- The explored areas are saved with your game, separately for each world. Each save has its own fog; saves made before this feature start with an empty fog (only the area around your hero is revealed again). *(T2b)*
- Opening the map changes nothing in your inventory. *(T2a)*
- The fog covers only the map itself: the torn edges of the parchment and the world behind it stay clear. *(T14)*

### Zoom and drag

- Turn the mouse wheel over the map to zoom in and out around the pointer, from the whole map up to 4x (about 1.25x per notch). **+** and **-** zoom around the middle of the map. *(T14)*
- Hold the left mouse button and drag to move the zoomed map. The map always fills the parchment; you cannot drag it past its edges. *(T14)*
- **Home**, or a double click on an empty spot, shows the whole map again. *(T14)*
- Each time you open a map it starts with the whole map; the zoom is not saved. *(T14)*
- Works on the map view (M) and on map items alike. *(T14)*

### Zones

- The worlds are divided into named areas (zones): in Khorinis the city quarters (Hafenviertel, Kaserne, Marktplatz, Tempelplatz, Unterstadt, Oberes Viertel), the farms (Lobarts Hof, Akils Hof, Sekobs Hof, Bengars Hof, Onars Hof and Onars Felder), the Taverne zur toten Harpie, the Kloster, Xardas' Turm, the Pass zum Minental, the forests, the Trollschlucht, the Leuchtturm, the Hochland with the Magierhöhle and the Flussufer, the Großer See and more; a few zones each in the Valley of Mines (Burg, Eisregion, Sumpf, ...) and Jharkendar (Piratenlager, Banditenlager, Lager der Wassermagier, ...). *(T15)*
- A zone is discovered when your hero walks into it (checked about once per second, like the fog). Only discovered zones show on the map; the others stay hidden. *(T15)*
- A discovered zone shows its name on the map. On the whole map, names that would overlap are left out; zoom in to see them. Names grow a little when zooming in. *(T15)*
- Point at a discovered zone: its border is outlined in a light colour and the rest of the map gets slightly darker. Nothing else changes. *(T15)*
- Some zones have notable places (for example Kardifs Kneipe, the Rote Laterne, the Rathaus, the Klosterkirche, Onars Haus) shown as small red dots once the zone is discovered; point at a dot to see its name. *(T15)*
- Works on the map view (M) and on map items of the world you are in. The discovered zones are saved with your game, for each world; saves made before this feature start with none. *(T15)*

### Chests

- A chest you have used (also one you could not open because it is locked) is marked on the map with a small chest icon. Walking past it does not count. *(T18)*
- The mark stays while the chest is still locked or still holds items, and disappears once it is open and empty. A key in your inventory does not change this: it stays marked until the lock is cracked or the chest is opened. *(T18)*
- Works on the map view (M) and on map items of the world you are in; only chests of that world show. Pins are drawn on top of the chests. The chests you have used are saved with your game; saves made before this feature start with none. *(T18)*

### Phase 2: own pins

- Click on an empty spot of the map to set your own pin; use pins to mark places you want to come back to. *(T2c, done)*
- A small icon bar opens next to the new pin. Pick one of six icons: **merchant** (gold coin), **teacher** (blue book), **chest / loot** (brown chest), **quest** (green diamond), **danger** (red triangle) and **note** (sheet of paper). A new pin starts with the icon you picked last (at first: note).
- **Label:** while the icon bar is open, start typing (or press Return, or click **Aa**) to give the pin a short label of up to 24 characters: letters, digits, space, '.', and the German umlauts and ß. Return keeps the label, Esc discards the change, Backspace deletes the last character. A click elsewhere also keeps it.
- Point at a pin to see its type and label in a small tooltip.
- Click on a pin to select it: the icon bar opens again, so you can change the icon or the label, or delete the pin with **X**.
- Pins are small on the whole map and grow as you zoom in (up to a little larger than before T14 at 4x), so they do not cover the map when you see all of it. *(T14)*
- Pins are drawn above the fog and below your arrow. They show in the map view (M) and in map items of the same world, for example the Khorinis map from the cartographer, always at the same place in the world.
- Each world (Khorinis, the Valley of Mines, Jharkendar) has its own pins, up to 200 per world. With 200 pins a click places nothing; delete a pin first.
- Pins belong to your playthrough, not to a single save: every save of the same game shows the same pins, and a pin you set or delete is kept at once, even if you load an older save afterwards without saving. See [Saves and pins](#saves-and-pins).

### Phase 3: automatic markers

- **People you have met** are marked on the map *(T16)*:
  - someone you have talked to: a small **green dot**;
  - an enemy you have targeted (pointed at, so that the name shows over the head): a **red diamond**. This applies to hostile people (bandits, for example), not to monsters or orcs;
  - a **trader** (someone who offered to trade in a dialog): a green disc with a **gold coin**;
  - a **teacher** (someone who offered to teach you, or whom you could ask about it): a green disc with a **blue book**; someone who does both shows the coin and the book.
- A marker only gets better: someone you talked to stays marked as friendly, a trader stays a trader. Talking to someone you first met as an enemy marks them as friendly.
- Markers show where the person is **right now** and move with them over the day. Someone who has died, or who is not in this world, is not shown (the tag comes back if the person does).
- Point at a marker to see the person's name, and whether they trade or teach.
- Markers are drawn above the fog and the chests, below your own pins and your arrow, and grow a little when zooming in. They show in the map view (M) and in map items of the world you are in, and are saved with your game for each world; saves made before this feature have none.
- Zone names have a light glow behind them, so they can be read on the fog and on dark parts of the map. *(T16)*
- **Quest people** get a **gold ring** around their marker *(T17)*: someone you have met whose name appears in one of your running quests (the quest title or one of its log entries). It happens by itself; you do nothing.
  - Only people you have already met are highlighted, so the map gives nothing away about people you have not found yet.
  - Only running quests count: notes in the log and finished, failed or obsolete quests do not. When a quest is done, its ring goes away.
  - Point at a ringed marker: the tooltip shows the name and, after a dash, the quest.
  - Ringed markers are drawn above the other people markers.
- **Map items unveil friendly people** *(L15-T5)*: once you have used a map item from your inventory (the world map, a mission map, the city map), the people in its area are marked on the map even if you never met them.
  - Which people: living, human and not hostile to you (neutral townspeople count; unconscious ones too). Never monsters or orcs, never enemies, never dead people, never your hero.
  - Which area: a map of the whole world unveils the whole world; the city map unveils only the city rectangle it shows.
  - They look like people you have met (small green dot); point at one to see the name. Someone you have talked to keeps the marker they already have (trader, teacher), and is not marked twice.
  - People named in a running quest get the gold ring as above, also if you have not met them.
  - Nothing is saved for this: it is worked out from the map items you have used and from the people in the world you are in now. Anyone who turns hostile or dies disappears from the map; anyone who turns friendly appears.

### Dialog hints

*(L15-H2)*

- Some dialog lines and quest log entries tell you where something is: a place, a person, a group of monsters, an item. When you hear such a line for the first time in a playthrough (or get such a log entry), **"Hint unlocked"** shows at the top of the screen for about 1.5 seconds.
- Then the game **pauses and opens the map** of the world you are in. Close it (M, Esc or the inventory key) and the conversation goes on where it stopped. The map zooms to what the line is about and marks it ([hint markers](#hint-markers)).
- The line you are hearing plays to the end first; skipping it shows the hint as well. A hint that comes during a cutscene waits until the cutscene is over.
- If the place is in another world, or the map cannot be opened there, you only see the banner. With *Auto-open the map* off (see [Settings](#settings)) you also only see the banner.
- Each hint unlocks once per save. A hint that only points at places earlier hints already told you about is noted silently, without banner or map.
- Unlocked hints are kept with the save (see [Saves and pins](#saves-and-pins)). A hint that was waiting to be shown when you saved shows after you load that save; one waiting when you change worlds shows in the new world.
- The list of hints is made from the game's own data on the owner's machine and ships with the release as `hints.tsv` ([hints.md](../tech/hints.md)). Without it, or when it was made for a different version of the game's scripts, there are no hints and nothing else changes.

#### Hint markers

*(L15-H3)*

- When the map opens for a new hint, it zooms to the target and highlights its area. Several targets are fitted into the view together. You can zoom and pan as usual; Esc closes the map right away unless you moved the view first (then it steps back first, as always).
- When the line only says roughly where something is, the map tints the whole area (one or several zones) in magenta. The tint is strong for the hint you just heard and when you hover its marker, faint later. If the hint also names an exact spot or person inside that area, only the marker shows. The tint never uncovers fog.
- Each target has a marker with a magenta ring, which pulses while the map is open for that hint: a pin head for a place or area, the friendly icon for a person, the enemy icon for a group of monsters, the loot icon for an item. Hover it for its English name (`Hint: ...`).
- After you close that map, a hint is only marked while you **track its quest** in the [quest list](#quest-list). Without a tracked quest the map shows no hint markers and no tinted areas. A hint about another world shows when you are there.
- About half of the hints belong to no quest (a passer-by tells you where the smith lives). They show that one time and never again.
- Markers show on unexplored (fogged) ground too, but they do not uncover it and do not discover zones.
- A person is marked where they are now. If they are not around (or dead), or an item is not lying in the world, the marker falls back to the area the hint names; without one there is no marker. A group of monsters is marked at its spawn point, whether it is still alive or not.
- Nothing is saved for the markers: they come from the unlocked hints of your save and the installed hint list (`hints.tsv`). Without that list no hint is marked.

### Quest list

*(L25-T1)*

- On the left of the map is a list of your **running quests**, newest first. Finished, failed and obsolete quests are not in it; general notes have [their own list](#general-information) below.
- **Click a quest to track it.** Its row turns gold and the map marks the hints you have heard for it: markers and tinted areas, as described above. Click another quest to switch; click the tracked one again to stop. You track one quest at a time.
- The right side of each row says what to expect: a **number** = that many hints show in this world; **elsewhere** = its hints are about another world; **no hints** (dimmed) = you have heard none that belong to it. You can track such a quest too; the map then marks nothing until you hear a hint.
- Click the **Quests** title to fold the list; folded, it names the tracked quest. Click again to unfold it. The game remembers this until you quit.
- Long lists scroll with the mouse wheel while the pointer is over them. Long names are cut; point at one to read it in full.
- In a narrow window the list lies over the left edge of the map. Fold it, or drag the zoomed map, to see what is below.
- A new hint does not change what you track.
- When the tracked quest is finished or fails, tracking stops by itself.
- The tracked quest is saved with each save game. Saves from before this feature start without one.
- Everything else on the map (people, quest rings, chests, zones, pins, the waypoint) does not depend on the tracked quest.

### General information

*(L32-T1)*

- Below the quests is a second list, **General information**: the topics of your journal's general notes that are about people or places, such as the traders or teachers of a town, newest first.
- **Click a topic to track it.** The map then marks everyone your own entries under that topic are about, with the same markers as hints. Somebody you have not learned about yet is never shown, and a topic appears only once you have such an entry.
- You track **one thing at a time**, a quest or a topic: choosing one ends the other. Click the tracked one again to stop.
- The **number** on the right is how many of your entries point to something in this world; **elsewhere** = only to other worlds.
- A person is marked where they are now. Somebody who is dead or not in this world gets no marker.
- Both lists fold on their own with a click on their title and scroll on their own. When there is little room they share it.
- The tracked topic is saved with each save game, like a tracked quest. An older version of the game ignores it.
- Topics that only explain something (a language, a recipe, what a skill does) are not listed. The links come from the installed hint list (`hints.tsv`); without it, or with an older one, the list stays empty.

## Saves and pins

*(L15-T2, OpenGothic fork 1.0.6)*

- **Pins are shared by the saves of a playthrough.** Load any save of the same game and you see the same pins. Loading an older save never takes your pins away, and a pin you set is kept even if you quit without saving.
- A **New Game** starts with no pins; its pins are separate from your other playthroughs.
- **Saves from before 1.0.6** count as one playthrough. The first time you load one, the game takes the pins of your most-played old save (the one with the longest play time that has pins). Nothing on disk changes until you set a pin or save.
- Everything else on the map stays with the save: fog, discovered zones, people you have met, chests, map items you have opened, hints you have unlocked and the quest you track. Loading an older save shows the map as it was then.
- **Safer saves:** a save is written to a temporary file first and only then replaces the old one. If the game crashes or the disk is full while saving, the previous save in that slot stays intact.
- **When in doubt, pins are kept.** If a save and the shared pins disagree (for example after going back to 1.0.5, or after putting an old backup back), you get the pins of both; delete the ones you do not want. A pin you deleted can come back this way when you load a save that 1.0.5 wrote over later; once you save into that slot again, it stays deleted. A save whose pins have nothing in common with your playthrough's (a slot copied from another game) keeps its own pins as a separate playthrough.
- If the map data cannot be written (disk full, no permission), the save itself is still made and the game shows **"Map data not saved"**. Free some space and save again.
- The map data sits next to the saves: `save_slot_<n>.ogmap` per save and `playthrough_<id>.ogmap` for the pins. Keep them together with the `.sav` files when you copy saves. The installer backs them up with the saves.
- **Getting deleted pins back:** the game keeps the last versions of your pins as `playthrough_<id>.ogmap.1` (newest), `.2` and `.3`, made when you start playing and then every 10 minutes. Close the game and copy one of them over `playthrough_<id>.ogmap`; a `.bak` file next to it is the version from before pins were merged.

**Going back to 1.0.5 (rollback):** 1.0.5 still loads every save made with 1.0.6 and still shows your pins, fog, zones, people and chests. It ignores the `.ogmap` files, so while you play 1.0.5 you do not see the waypoint, opened map items, unlocked hints or the quest list, and pins you change there count for that save only. Back on 1.0.6, the files are used again: the waypoint, map items and hints come back for the saves that had them, and pin changes made in 1.0.5 are taken over when you load a save that 1.0.5 wrote over a 1.0.6 save of the same game. A save 1.0.5 wrote into an empty slot counts as a save from before 1.0.6 (see above).

## Controls

| Input | Effect | Phase |
| --- | --- | --- |
| M | open the map of the current world; press again to close it | 1 |
| Esc, M, Tab (inventory key) | close the map (Esc first closes an open dialog, menu or icon bar, then steps back out of a zoom or a city map, see below) | 1, L15-T3, L15-T4 |
| Right click | open the context menu: **Pin** or **Waypoint** on an empty spot, **Remove pin** on a pin, **Remove waypoint** on the waypoint. It never closes the map | L15-T3 |
| Mouse wheel | zoom in / out around the pointer (whole map up to 4x); over one of the lists on the left: scroll it | T14, L25-T1, L32-T1 |
| Left click on a quest in the list | track it; on the tracked quest: stop tracking | L25-T1 |
| Left click on a topic under **General information** | track it; on the tracked topic: stop tracking | L32-T1 |
| Left click on the **Quests** or **General information** title | fold or unfold that list | L25-T1, L32-T1 |
| +, - | zoom in / out around the middle of the map | T14 |
| Left button held and dragged | move the zoomed map (a movement of more than a few pixels; shorter is a click) | T14 |
| Home, double click on empty parchment | show the whole map again: no zoom, no highlight, back from a city map to the world map | T14, L15-T4 |
| Left click on a discovered zone | zoom in on the zone and highlight it (the rest of the map gets darker, the zone gets a dark outline with a bright inner edge). In the city, on a quarter of Khorinis, the city map is shown instead when you have opened the city map before (see below). Clicking the highlighted zone again, or a click while a menu or question is open (it only closes that), does nothing more; clicking another zone zooms there | L15-T4 |
| Left click on parchment outside every discovered zone | nothing; a second click within 0.4 s resets the zoom | L15-T3, L15-T4 |
| Esc (no menu, question or icon bar open) | step back one level: city map -> world map; else zoom and highlight -> whole map; else close the map | L15-T4 |
| Menu item **Pin** | set a pin there and open the icon bar next to it | L15-T3 |
| Menu item **Waypoint** | set the one waypoint there (a teal flag); an older waypoint is replaced | L15-T3 |
| Left click on a pin | select the pin and open the icon bar (change icon, label, delete) | 2 |
| Left click on an icon in the bar | set the pin's icon and close the bar | 2 |
| Left click outside the bar | close the bar (keeps a typed label); no new pin | 2 |
| Pointing at a pin | tooltip with type and label | 2 |
| Pointing at a discovered zone | outline the zone, darken the rest of the map slightly | T15 |
| Pointing at a place dot | tooltip with the place's name | T15 |
| Pointing at a person's marker | tooltip with the name, and trader / teacher | T16 |
| Delete or Backspace | ask to delete the selected pin, or the pin under the pointer | 2, L15-T3 |
| Delete in the question **Delete pin?** | delete the pin; **Cancel** or Esc keeps it. Every way to delete a pin asks first | L15-T3 |
| Typing, Return (icon bar open) | write the pin's label; Return keeps it | 2 |
| Esc | while typing a label: discard the change; otherwise closes, one at a time: the delete question, the context menu, the icon bar, the map | 1, 2, L15-T3 |

M is the default of *Map* in *Settings -> Controls* (`keyShowMap`); a different binding works the same way. The map opens when you release the key. It does not open during a dialog or while a menu or the inventory is open. Alt/Option cannot be used for the map ([mouse cursor](mouse-cursor.md#controls)).

A left click on the map acts when you release the button, so that dragging can move the map instead.

### Click to zoom and the city map

A left click on a discovered zone (the same zones the pointer outlines, [Zones](#zones)) zooms in on it, up to 4x, and keeps it highlighted until you close the map, reset the zoom or click another zone. The wheel, +/- and dragging keep working and keep the highlight. Zones you have not discovered yet do not react, so the map does not give away unexplored places.

The Khorinis city map is the one partial map of the game. When you click a quarter of the city (harbour, barracks, market square, temple square, lower town, upper quarter) **and you have used the city map item from your inventory at least once**, the city map is shown instead of the zoomed world map, with the quarter highlighted; you do not have to carry it any more. Without having opened it, the click only zooms. Esc returns from the city map to the world map as it was. Fog works as on the world map; the area of the city map is shown clear, as for a hero who carries it.

Using a map item from the inventory is the only thing this feature saves: it remembers which map items you opened, per save game (in the map file next to the save). The zoom, the highlight and the city map view are never saved; each map opens showing the whole map.

## Settings

| Setting (`Gothic.ini`) | Default | Meaning |
| --- | --- | --- |
| `[GAME] mapHintAutoJump` | 1 | 1: an unlocked dialog hint opens the map after the banner; 0: banner only *(L15-H2)* |

There is no menu entry yet; change it in `Gothic.ini`.

## Known limitations

- The Irdorath island (chapter 6) has no map in the game, so M does nothing there. The same applies to worlds of mods that are not Khorinis, the Valley of Mines or Jharkendar.
- If your hero carries a map of the whole world, M shows the map the game's script picks (usually the last map you used), which may be a mission map. This is the original behaviour.
- Selling or losing the city map hides the city again unless you explored it yourself.
- Saves with fog can still be loaded by OpenGothic builds without this feature; those builds ignore the fog, and saving there drops it.
- With a map item, M may do nothing in situations where the hero cannot use items (for example while swimming), as in the original game.
- Gothic I: unchanged; M only opens the world map item, as before. Pins work only on maps that show your position, so Gothic I and worlds without a map get no pins.
- Saves with pins can still be loaded by OpenGothic builds without this feature; those builds ignore the pins, and saving there drops them.
- Gothic saves do not record which hero they belong to, so all saves made before 1.0.6 share one set of pins, even if they come from different games. Start a New Game in 1.0.6 to get a separate set.
- Pins you delete are deleted for every save of the playthrough; loading an older save does not bring them back.
- At most 200 pins per world.
- Labels take only the characters listed above; other keys are ignored while typing. The pin names in the tooltip and the icon bar are German.
- Holding Backspace does not repeat; press it once per character.
- The zoom, the highlight and the city map view are not saved: each map opens showing the whole map.
- Only the city map has its own map. Other maps in the game cover the whole world, so clicking their areas only zooms.
- A click on a zone you have not discovered does nothing; so does a click on a place where no zone is. The double click reset does not work inside a zone (the click zooms there); press Home or Esc, or double click outside the zones.
- The zoom and highlight use the zone borders ([Zones](#zones)), so the highlighted area follows roads and camps, not the painted map.
- There is one waypoint. It disappears by itself when the hero comes within about 15 m of it, also while the map is closed. It is saved with the playthrough.
- Zoomed in to 4x, the map picture gets soft, because it is the game's own texture enlarged.
- Zone borders are drawn from the game's paths, so they follow the roads and camps and may not match the painted map exactly; neighbouring zones may overlap a little along their borders. Some areas belong to no zone. Zones end at the edge of the parchment. Zone and place names are German.
- Saves with discovered zones can still be loaded by OpenGothic builds without this feature; those builds ignore the zones, and saving there drops them.
- Teachers are recognised from how the game's dialogs are named, so a few people are marked as teachers who only tell you where to learn (in the original game: Kardif in the harbour tavern), and mods may show fewer teachers. Traders are recognised reliably.
- Someone marked as friendly keeps the green marker even if they attack you later. People who look alike and share one name in the game's scripts get one marker.
- Saves with NPC tags can still be loaded by OpenGothic builds without this feature; those builds ignore the tags, and saving there drops them.
- Dialog hints: the banner text is English. A hint that comes while another document (a letter, a map item) is open shows only the banner.
- Which quests a hint belongs to is worked out from the game's scripts: the quest that is started or gets a log entry in the same conversation step. Hints without such a link never show for a quest, even if they would help with one.
- Quest rings need the person's name as it appears on screen: quests that call someone only by a title or nickname ("the innkeeper") or by a German genitive ("Hakons Laden") ring nobody. Common names such as Bauer, Wache, Guard or Mercenary, names shorter than four letters, and names two people in the world share never get a ring. Matching uses the language of your game. Nothing about quest rings is saved; they are worked out from your quest log.

Decisions: [D-005](../tech/decisions.md#d-005-world-map-with-fog-of-war-pins-and-markers), [D-011](../tech/decisions.md#d-011-map-view-without-a-map-item-read-from-the-items-script), [D-014](../tech/decisions.md#d-014-fog-of-war-cells-in-an-optional-save-entry), [D-015](../tech/decisions.md#d-015-own-map-pins-in-world-coordinates-and-an-optional-save-entry), [D-019](../tech/decisions.md#d-019-map-zoom-and-pan-as-a-view-transform-zoom-scaled-pins-fog-masked-by-the-map-texture), [D-020](../tech/decisions.md#d-020-map-zones-from-a-generated-table-discovered-on-entry), [D-021](../tech/decisions.md#d-021-npc-tags-on-the-map-by-instance-name-from-dialogs-and-focus), [D-022](../tech/decisions.md#d-022-map-chests-touched-chests-stored-by-id-lock-and-items-read-live), [D-023](../tech/decisions.md#d-023-quest-npcs-on-the-map-tagged-npcs-named-in-running-missions-matched-live), [D-024](../tech/decisions.md#d-024-map-sidecar-files-pins-shared-per-playthrough-atomic-saves), [D-025](../tech/decisions.md#d-025-dialog-hint-table-generated-locally-ids-only-bound-to-gothicdat), [D-027](../tech/decisions.md#d-027-dialog-hints-at-runtime-lazy-table-one-record-per-hint-banner-then-paused-map), [D-035](../tech/decisions.md#d-035-the-map-shows-the-hints-of-one-tracked-quest), [D-036](../tech/decisions.md#d-036-journal-topics-show-their-people-on-the-map).
- Unveiled people ([Map items unveil friendly people](#phase-3-automatic-markers)) are only known for the world you are in; other worlds show them once you are there. Every person is marked separately, so a crowded area shows many markers. Nothing about unveiling is saved, so saves and older versions are unaffected.
