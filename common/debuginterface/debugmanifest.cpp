#include "debugmanifest.h"

#include <rapidjson/stringbuffer.h>
#include <rapidjson/writer.h>

#include <charconv>
#include <string>

#include "jsondom.h"

// Split into several literals: MSVC limits a single string literal to 16 KiB.
static const char manifest[] = R"json({
"initialState": "boot",
"jumpable": ["main_menu", "in_world"],
"states": [
 {"id": "boot", "label": "Boot", "group": "system", "screen": false,
  "description": "Engine started, no screen decided yet",
  "docs": {"summary": "Startup before the first menu, video or loading screen.",
   "details": "Reported until the first frame shows a menu, the intro video or a loading screen. With `-nomenu` or `-save <slot>` the game goes straight to `loading`.",
   "impactedBy": [{"ref": "command line -nomenu / -save", "effect": "Skip the main menu and go to loading"}],
   "invariants": [{"path": "data.world", "op": "notExists", "description": "No world is loaded during boot"}]}},
 {"id": "loading", "label": "Loading", "group": "system",
  "description": "Loading or saving screen",
  "params": {"type": "object", "properties": {
    "op": {"type": "string", "enum": ["load", "save"], "description": "Loading a world/save or writing a save"},
    "world": {"type": "string", "description": "World started as a new game (e.g. newworld.zen), if known"},
    "save": {"type": "string", "description": "Save file being loaded or written (e.g. save_slot_1.sav), if known"}}},
  "docs": {"summary": "Progress screen while a world or save game loads, or a save is written.",
   "details": "The game session is detached while loading, so `data.world` and `data.player` are null. Ends automatically in `in_world`; a failed load returns to `main_menu`.",
   "impactedBy": [{"ref": "action:new_game", "effect": "Starts loading the start world"},
    {"ref": "action:load_save", "effect": "Starts loading a save"},
    {"ref": "action:quick_save", "effect": "Shows the saving screen"},
    {"ref": "level change trigger", "effect": "Switches the world"}],
   "impacts": [{"ref": "data.world", "effect": "Set to the loaded world afterwards"}],
   "invariants": [{"path": "data.player", "op": "notExists", "description": "No player while the session is detached"}]}},
 {"id": "main_menu", "label": "Menu", "group": "menus",
  "description": "Script menu: main menu, in-game menu, settings, save/load, status or quest log",
  "params": {"type": "object", "properties": {
    "menu": {"type": "string", "enum": ["main", "status", "log"], "description": "main = main/in-game menu and its sub-menus (settings, save, load); status = character sheet (B); log = quest log (L)"},
    "inGame": {"type": "boolean", "description": "true when a game session runs behind the menu"}}},
  "docs": {"summary": "Menus defined by the game's MENU.DAT scripts.",
   "details": "Covers the title menu, the in-game menu (Esc) with its sub-menus (settings, save, load), the status screen and the quest log. Sub-menus are not distinguished yet (`menu` is `main` for all of them). The game is paused while a menu is open in game. The mouse cursor is shown (`data.ui.cursor`).\n\nJumpable: `navigate` with optional params `{menu: main|status|log}` opens the in-game menu, status screen or quest log (status/log need a running game), or shows the title menu. Refused while loading, in a dialog, during an in-game cutscene or cutscene video; boot videos outside a game are skipped.",
   "impactedBy": [{"ref": "params.menu", "effect": "Which menu family is open"},
    {"ref": "data.settings.mouseCursorToggle", "effect": "Cursor mode after the menu closes"}],
   "impacts": [{"ref": "data.paused", "effect": "true while the menu is open in game"},
    {"ref": "data.ui.cursor", "effect": "true while the menu is open"}],
   "invariants": [{"path": "data.ui.cursor", "op": "eq", "value": true, "description": "Cursor visible in menus"},
    {"path": "params.menu", "op": "in", "value": ["main", "status", "log"]}]}},
 {"id": "in_world", "label": "In world", "group": "game",
  "description": "Playing: no menu, dialog or overlay open",
  "docs": {"summary": "Normal play with the hero in the world.",
   "details": "The mouse turns the camera; holding Alt/Option shows the cursor (`data.ui.cursor`). Player stats, time and position update live in `data`.\n\nJumpable: `navigate` params `{}` resumes a running game (closes menus, inventory, documents, console, chapter screens, skips videos) or starts a new game when none runs; `{newGame: true}` always starts a new game; `{save: 1-20 | \"q\"}` loads that save from the working directory. Loading answers once the game is in `in_world` (intro video and chapter screen are skipped), at the latest after 9 s with an error if it is still loading. In a dialog only `save` and `newGame` work; refused during an in-game cutscene.",
   "impactedBy": [{"ref": "data.player", "effect": "Hero stats and position"},
    {"ref": "data.time", "effect": "World clock"},
    {"ref": "data.settings.mouseCursorToggle", "effect": "Alt holds (0) or toggles (1) the cursor"}],
   "impacts": [{"ref": "data.player.position", "effect": "Moves while the hero walks"}],
   "invariants": [{"path": "data.player.hp", "op": "gte", "value": 0, "description": "Hit points never negative"},
    {"path": "data.world", "op": "exists", "description": "A world is loaded"},
    {"path": "data.paused", "op": "eq", "value": false}]}},
 {"id": "inventory", "label": "Inventory", "group": "game",
  "description": "Inventory screen: own, trade or loot",
  "params": {"type": "object", "properties": {
    "mode": {"type": "string", "enum": ["player", "trade", "loot", "lockpick"], "description": "player = own inventory (Tab); trade = trading in a dialog; loot = chest or body; lockpick = picking a chest lock"},
    "source": {"type": "string", "enum": ["chest", "body"], "description": "For loot: what is being looted"}}},
  "docs": {"summary": "Inventory screen in one of its modes.",
   "details": "Pickpocketing in Gothic II happens through dialog options, not through this screen, so there is no steal mode. Closing a trade returns to `dialog`.",
   "impactedBy": [{"ref": "action:open_inventory", "effect": "Opens the own inventory"},
    {"ref": "state:dialog", "effect": "Trading opens mode trade"}],
   "impacts": [{"ref": "data.inventory", "effect": "Items move between hero and the other side"},
    {"ref": "data.player.gold", "effect": "Changes when trading"}],
   "invariants": [{"path": "data.player", "op": "exists"},
    {"path": "params.mode", "op": "in", "value": ["player", "trade", "loot", "lockpick"]}]}},
 {"id": "dialog", "label": "Dialog", "group": "game",
  "description": "Conversation with an NPC, or a subtitle on screen",
  "docs": {"summary": "Dialog choices or spoken lines are on screen.",
   "details": "Also active while only a subtitle is shown. Trading opens `inventory` with mode trade. When a line unlocks a dialog hint (`data.hints`, L15-H2) the dialog waits after the line: the banner 'Hint unlocked' shows for 1.5 s (`data.hints.phase` banner), then the map may open (`document` with `params.hint`). Agents drive it with `dialog_skip` (skip the spoken line) and `dialog_choose` (pick `data.dialog.choices[index]`); `navigate in_world` with `save` or `newGame` leaves it by loading. A new game starts in Xardas' dialog.",
   "impacts": [{"ref": "data.questsActive", "effect": "Dialogs often start or finish quests"},
    {"ref": "data.player.xp", "effect": "Quests and learning give experience"}],
   "invariants": [{"path": "data.player", "op": "exists"}]}},
 {"id": "document", "label": "Document", "group": "game",
  "description": "A document or map is shown",
  "params": {"type": "object", "properties": {
    "kind": {"type": "string", "enum": ["document", "map"], "description": "map = map item with world coordinates; document = letter, book, recipe"},
    "fog": {"type": "boolean", "description": "Only for kind map: true when the map view covers unexplored areas with fog of war (no map of the whole world carried, T2b)"},
    "hint": {"type": "string", "description": "Only while the map was opened by a new dialog hint (L15-H2): its hint id. The world is paused until the map closes, then the dialog goes on"}}},
  "docs": {"summary": "Readable item (letter, book) or map item opened by script.",
   "details": "A new dialog hint (`data.hints`) opens the map by itself after its banner when its target is in the current world and `data.settings.mapHintAutoJump` is 1: `params.hint` names it, `data.paused` is true until Esc, the map key, the inventory key or a right click outside a pin closes the map.",
   "impactedBy": [{"ref": "action:open_map", "effect": "Opens the map of the current world"},
    {"ref": "action:open_document", "effect": "Uses a readable item"},
    {"ref": "action:trigger_hint", "effect": "A new hint opens the map after its banner"}],
   "invariants": [{"path": "params.kind", "op": "in", "value": ["document", "map"]}]}},
 {"id": "console", "label": "Console", "group": "debug",
  "description": "Marvin developer console",
  "docs": {"summary": "Developer console (F2 with Marvin mode / -devmode).",
   "impactedBy": [{"ref": "F2 key with Marvin mode on", "effect": "Opens the console"}]}},
 {"id": "video", "label": "Video", "group": "system",
  "description": "Bink video playing",
  "docs": {"summary": "Intro, cutscene or credits video.",
   "details": "Any key skips. Has priority over menus while it plays."}},
 {"id": "chapter", "label": "Chapter", "group": "game",
  "description": "Chapter intro screen",
  "docs": {"summary": "Chapter title screen shown by script when a new chapter starts.",
   "impacts": [{"ref": "data.chapter", "effect": "Has the new chapter number"}],
   "invariants": [{"path": "data.paused", "op": "eq", "value": true, "description": "The chapter screen pauses the game"}]}},
 {"id": "paused", "label": "Paused", "group": "game",
  "description": "Game paused without a menu",
  "docs": {"summary": "Game session paused while no menu or screen is open.",
   "details": "Rare: menus and the chapter screen pause the game but are reported as their own states.",
   "invariants": [{"path": "data.paused", "op": "eq", "value": true}]}}
],
)json"
R"json("transitions": [
 {"from": "boot", "to": "main_menu", "auto": true, "label": "start", "docs": {"summary": "Title menu appears after startup"}},
 {"from": "boot", "to": "video", "auto": true, "label": "intro", "docs": {"summary": "Intro video on first start"}},
 {"from": "boot", "to": "loading", "auto": true, "label": "-nomenu / -save", "docs": {"summary": "Command line skips the menu"}},
 {"from": "video", "to": "main_menu", "auto": true, "label": "video ends", "docs": {"summary": "Video ends or is skipped"}},
 {"from": "video", "to": "in_world", "auto": true, "label": "video ends", "docs": {"summary": "Cutscene video ends in game"}},
 {"from": "main_menu", "to": "loading", "action": "new_game", "label": "New game", "docs": {"summary": "Starts a new game"}},
 {"from": "main_menu", "to": "loading", "action": "load_save", "label": "Load", "docs": {"summary": "Loads a save game"}},
 {"from": "main_menu", "to": "in_world", "label": "Back", "docs": {"summary": "Closes the menu (Esc) and resumes play"},
  "effects": [{"path": "data.paused", "op": "eq", "value": false}]},
 {"from": "loading", "to": "in_world", "auto": true, "label": "loaded", "docs": {"summary": "World or save finished loading"},
  "effects": [{"path": "data.world", "op": "exists"}, {"path": "data.player", "op": "exists"}]},
 {"from": "loading", "to": "video", "auto": true, "label": "intro", "docs": {"summary": "A new game starts with the intro cutscene (`new_game {intro: true}`; skipped by default)"}},
 {"from": "loading", "to": "main_menu", "auto": true, "label": "failed", "docs": {"summary": "Loading failed; back to the menu"}},
 {"from": "in_world", "to": "main_menu", "label": "Esc / B / L", "docs": {"summary": "Opens the in-game menu, status screen or quest log"},
  "effects": [{"path": "data.ui.cursor", "op": "eq", "value": true}]},
 {"from": "in_world", "to": "inventory", "action": "open_inventory", "label": "Tab", "docs": {"summary": "Opens the own inventory"}},
 {"from": "inventory", "to": "in_world", "action": "close_inventory", "label": "Tab / Esc", "docs": {"summary": "Closes the inventory"}},
 {"from": "in_world", "to": "dialog", "label": "talk", "docs": {"summary": "Talking to an NPC (or an NPC addresses the hero)"}},
 {"from": "dialog", "to": "in_world", "auto": true, "label": "dialog ends", "docs": {"summary": "Conversation ends"}},
 {"from": "dialog", "to": "inventory", "label": "trade", "docs": {"summary": "Trade option opens the trade screen"}},
 {"from": "inventory", "to": "dialog", "label": "end trade", "docs": {"summary": "Closing the trade screen returns to the dialog"}},
 {"from": "in_world", "to": "document", "action": "open_map", "label": "map", "docs": {"summary": "Opens the world map"}},
 {"from": "in_world", "to": "document", "action": "open_document", "label": "read", "docs": {"summary": "Reads a document item"}},
 {"from": "inventory", "to": "document", "label": "use item", "docs": {"summary": "Using a readable item from the inventory"}},
 {"from": "document", "to": "in_world", "label": "close", "docs": {"summary": "Any key closes the document"}},
 {"from": "in_world", "to": "console", "label": "F2", "docs": {"summary": "Opens the Marvin console"}},
 {"from": "console", "to": "in_world", "label": "Esc", "docs": {"summary": "Closes the console"}},
 {"from": "in_world", "to": "loading", "action": "quick_save", "label": "save", "docs": {"summary": "Saving shows the saving screen"}},
 {"from": "in_world", "to": "loading", "label": "level change", "docs": {"summary": "Changing the world or loading a save"}},
 {"from": "in_world", "to": "chapter", "auto": true, "label": "new chapter", "docs": {"summary": "Script starts a new chapter"}},
 {"from": "chapter", "to": "in_world", "label": "close", "docs": {"summary": "Chapter screen closed"}},
 {"from": "in_world", "to": "video", "auto": true, "label": "cutscene", "docs": {"summary": "Script plays a video"}},
 {"from": "in_world", "to": "paused", "auto": true, "docs": {"summary": "Game paused without a menu"}},
 {"from": "paused", "to": "in_world", "auto": true, "docs": {"summary": "Pause released"}},
 {"from": "dialog", "to": "loading", "label": "navigate in_world {save|newGame}", "docs": {"summary": "Loading a save or starting a new game ends the dialog like any world change"}},
 {"from": "inventory", "to": "loading", "label": "navigate in_world {save|newGame}", "docs": {"summary": "Closes the inventory and loads"}},
 {"from": "document", "to": "loading", "label": "navigate in_world {save|newGame}", "docs": {"summary": "Closes the document and loads"}},
 {"from": "console", "to": "loading", "label": "navigate in_world {save|newGame}", "docs": {"summary": "Closes the console and loads"}},
 {"from": "chapter", "to": "loading", "label": "navigate in_world {save|newGame}", "docs": {"summary": "Closes the chapter screen and loads"}},
 {"from": "video", "to": "loading", "label": "navigate in_world {save|newGame}", "docs": {"summary": "Skips the video and loads"}},
 {"from": "paused", "to": "loading", "label": "navigate in_world {save|newGame}", "docs": {"summary": "Loads from a paused game"}},
 {"from": "dialog", "to": "dialog", "action": "dialog_skip", "label": "skip line", "docs": {"summary": "Skips the spoken line"}},
 {"from": "dialog", "to": "video", "auto": true, "label": "cutscene", "docs": {"summary": "A dialog plays a cutscene video (e.g. Xardas at the start)"}},
 {"from": "video", "to": "dialog", "auto": true, "label": "video ends", "docs": {"summary": "The cutscene ends (or dialog_skip skips it) and the dialog goes on"}},
 {"from": "dialog", "to": "dialog", "action": "dialog_choose", "label": "choose", "docs": {"summary": "Picks a dialog choice"}},
 {"from": "dialog", "to": "document", "auto": true, "label": "hint map", "docs": {"summary": "A line unlocked a dialog hint: after the banner the map opens and the world pauses (L15-H2)"},
  "effects": [{"path": "data.paused", "op": "eq", "value": true}]},
 {"from": "in_world", "to": "document", "auto": true, "label": "hint map", "docs": {"summary": "A quest log entry or trigger_hint unlocked a hint outside a dialog: banner, then the map (L15-H2)"}},
 {"from": "document", "to": "dialog", "label": "close hint map", "docs": {"summary": "Esc, the map or inventory key or a right click closes the map of a hint: the world and the dialog go on (in_world when the hint came outside a dialog)"},
  "effects": [{"path": "data.paused", "op": "eq", "value": false}]}
],
)json"
R"json("actions": [
 {"id": "marvin", "label": "Marvin command", "availableIn": ["in_world", "console"],
  "params": {"type": "object", "required": ["command"], "properties": {"command": {"type": "string", "description": "Console command, e.g. 'goto waypoint NW_CITY_MERCHANT_PATH_01'"}}},
  "docs": {"summary": "Runs a Marvin console command (same table as the F2 console). Result: `{command, output[]}` with the lines the command printed. Unknown or failing commands return an error."}},
 {"id": "teleport_waypoint", "label": "Teleport to waypoint", "availableIn": ["in_world"],
  "params": {"type": "object", "required": ["waypoint"], "properties": {"waypoint": {"type": "string", "description": "Waypoint or freepoint name of the current world"}}},
  "docs": {"summary": "Moves the hero to a waypoint or freepoint of the current world (exact name, case-insensitive fallback to upper case). Result: `{waypoint, position}`. Unknown names return an error.", "impacts": [{"ref": "data.player.position", "effect": "Set to the waypoint"}]},
  "effects": [{"path": "state", "op": "eq", "value": "in_world"}]},
 {"id": "give_item", "label": "Give item", "availableIn": ["in_world", "inventory"],
  "params": {"type": "object", "required": ["item"], "properties": {"item": {"type": "string", "description": "Item script instance, e.g. ItMi_Gold (alias: instance)"}, "count": {"type": "integer", "minimum": 1, "maximum": 10000, "default": 1, "description": "alias: amount"}}},
  "docs": {"summary": "Adds items to the hero's inventory. Result: `{item, count}` with the new total.", "impacts": [{"ref": "data.inventory", "effect": "Item added"}]}},
 {"id": "set_time", "label": "Set time", "availableIn": ["in_world"],
  "params": {"type": "object", "required": ["hour"], "properties": {"hour": {"type": "integer", "minimum": 0, "maximum": 23}, "minute": {"type": "integer", "minimum": 0, "maximum": 59, "default": 0}, "day": {"type": "integer", "minimum": 0, "description": "Day to set; without it the clock moves forward to the next hour:minute (Marvin 'set time')"}}},
  "docs": {"summary": "Sets the world clock. Result: `{day, hour, minute}`.", "impacts": [{"ref": "data.time", "effect": "Set to hour:minute"}]}},
 {"id": "heal", "label": "Heal", "availableIn": ["in_world", "inventory", "dialog"],
  "params": {"type": "object", "properties": {}},
  "docs": {"summary": "Restores hit points and mana to their maximum. Refused when the hero is dead."},
  "effects": [{"path": "data.player.hp", "op": "gte", "value": 1}]},
 {"id": "new_game", "label": "New game", "availableIn": ["main_menu"],
  "params": {"type": "object", "properties": {"intro": {"type": "boolean", "default": false, "description": "Play the intro video instead of skipping it"}}},
  "docs": {"summary": "Starts a new game in the start world. Result `{world, intro}`; errors after 9 s if loading takes longer. By default the intro video is skipped (Esc, as `navigate in_world {newGame: true}` does) and the action answers once it is skipped; Xardas' dialog starts right after. With `intro: true` it answers when loading is done and the intro plays (state `video`; skip it with `dialog_skip`)."},
  "effects": [{"path": "data.world", "op": "exists"}]},
 {"id": "load_save", "label": "Load save", "availableIn": ["main_menu", "in_world"],
  "params": {"type": "object", "required": ["slot"], "properties": {"slot": {"type": "string", "description": "Slot number (1-20) or q for the quick save"}}},
  "docs": {"summary": "Loads save_slot_<n>.sav (q = save_slot_0.sav, the quick save) from the working directory, i.e. the dev run dir. Answers when loading is done; missing files are refused."},
  "effects": [{"path": "data.world", "op": "exists"}]},
 {"id": "quick_save", "label": "Quick save", "availableIn": ["in_world"],
  "params": {"type": "object", "properties": {}},
  "docs": {"summary": "Writes the quick save (save_slot_0.sav) into the working directory, i.e. the dev run dir; refused in dialogs, cutscenes or when the working directory is the stable install's data dir. Answers when saving is done."},
  "effects": [{"path": "state", "op": "eq", "value": "in_world"}]},
 {"id": "open_inventory", "label": "Open inventory", "availableIn": ["in_world"],
  "params": {"type": "object", "properties": {}},
  "docs": {"summary": "Opens the own inventory (like Tab)."},
  "effects": [{"path": "state", "op": "eq", "value": "inventory"}]},
 {"id": "close_inventory", "label": "Close inventory", "availableIn": ["inventory"],
  "params": {"type": "object", "properties": {}},
  "docs": {"summary": "Closes the inventory (like Tab / Esc); a trade returns to the dialog."}},
 {"id": "open_map", "label": "Open map", "availableIn": ["in_world"],
  "params": {"type": "object", "properties": {}},
  "docs": {"summary": "Opens the map of the current world as the map key does: the hero's map item if the script's map hotkey function picks one, otherwise the map view without an item (item null in the result). In Gothic II worlds with a map view the item is used only when the hero carries a map of the whole world (`data.fog.wholeMap`); otherwise the map view shows fog of war (`params.fog`). Errors only in worlds without a map. Answers once the map is shown."},
  "effects": [{"path": "state", "op": "eq", "value": "document"}]},
 {"id": "open_document", "label": "Open document", "availableIn": ["in_world"],
  "params": {"type": "object", "required": ["item"], "properties": {"item": {"type": "string", "description": "Readable item script instance the hero carries"}}},
  "docs": {"summary": "Uses a readable item (letter, book, map) the hero carries; errors for items the hero lacks or that are not documents. Answers once the document is shown."},
  "effects": [{"path": "state", "op": "eq", "value": "document"}]},
 {"id": "dialog_skip", "label": "Skip dialog line or video", "availableIn": ["dialog", "video"],
  "params": {"type": "object", "properties": {}},
  "docs": {"summary": "Skips the line being spoken (the Esc key in a dialog), or the video that is playing, e.g. a cutscene a dialog started (result `{skipped: \"video\"}`). Disabled while the choices are shown."}},
 {"id": "dialog_choose", "label": "Choose dialog option", "availableIn": ["dialog"],
  "params": {"type": "object", "required": ["index"], "properties": {"index": {"type": "integer", "minimum": 0, "description": "Index into data.dialog.choices"}}},
  "docs": {"summary": "Selects a dialog choice with the arrow keys and confirms with Return, like the player. Only while the choices are shown. Result: `{index, title}`.",
   "impactedBy": [{"ref": "data.dialog.choices", "effect": "Valid indices"}]}},
 {"id": "add_map_pin", "label": "Add map pin", "availableIn": ["in_world", "document"],
  "params": {"type": "object", "required": ["x", "z", "type"], "properties": {"x": {"type": "number", "description": "World x (as data.player.position.x)"}, "z": {"type": "number", "description": "World z (as data.player.position.z)"}, "type": {"type": "string", "enum": ["merchant", "teacher", "loot", "quest", "danger", "note"]}, "label": {"type": "string", "description": "Optional, cut to 24 characters"}}},
  "docs": {"summary": "Adds an own map pin to the current world (T2c), as a click on the map does. At most 200 pins per world; a full world is refused. Result: `{count, pin: {index, type, label, x, z}}`.", "impacts": [{"ref": "data.mapPins", "effect": "Pin appended"}]}},
 {"id": "remove_map_pin", "label": "Remove map pin", "availableIn": ["in_world", "document"],
  "params": {"type": "object", "properties": {"index": {"type": "integer", "minimum": 0, "maximum": 199, "description": "Index into data.mapPins.pins; required unless all is set"}, "all": {"type": "boolean", "enum": [true], "description": "Remove every own pin of the current world (no index)"}}},
  "docs": {"summary": "Removes an own map pin of the current world; the pins after it move down by one. Result: `{count, pin}` with the removed pin; with `all: true` `{count, removed}`. Pins are shared by the saves of a playthrough and written to playthrough_<id>.ogmap at once (D-024).", "impactedBy": [{"ref": "data.mapPins.pins", "effect": "Valid indices"}], "impacts": [{"ref": "data.mapPins", "effect": "Pin removed"}]}},
 {"id": "map_click", "label": "Click on the map", "availableIn": ["document"],
  "params": {"type": "object", "required": ["u", "v"], "properties": {"u": {"type": "number", "minimum": -1, "maximum": 2, "description": "Fraction of the first page from the left (0..1 on the page)"}, "v": {"type": "number", "minimum": -1, "maximum": 2, "description": "Fraction of the first page from the top"}, "button": {"type": "string", "enum": ["left", "right", "none"], "default": "left", "description": "none = move the pointer only (hover)"}}},
  "docs": {"summary": "Sends a pointer event to the open map document through the same code as the mouse: left places a pin or selects one (opens the icon picker), right deletes a pin or closes the picker or the document, none hovers (tooltip). Only on maps of the current world. Result: `{count, open, hover, selected, picker, editing, zone, cells: [{id, u, v}]}`; `zone` is the id of the discovered map zone under the pointer (T15) or null; `cells` are the picker cells (pin types, label, delete) in the same page fractions, so a second map_click can pick one. With the map zoomed in (map_zoom), u and v are fractions of the visible map area, which is the first page at zoom 1."}},
 {"id": "map_zoom", "label": "Zoom the map", "availableIn": ["document"],
  "params": {"type": "object", "required": ["level"], "properties": {"level": {"type": "number", "minimum": 1, "maximum": 4, "description": "Zoom level, 1 = the whole map"}, "centerU": {"type": "number", "minimum": 0, "maximum": 1, "default": 0.5, "description": "Map point shown in the middle, fraction of the map from the left"}, "centerV": {"type": "number", "minimum": 0, "maximum": 1, "default": 0.5, "description": "Fraction of the map from the top"}}},
  "docs": {"summary": "Zooms the open map document (map view or map item) as the mouse wheel does, so a screenshot can show a zoomed view (T14). The centre is clamped so the map fills the view; the zoom is not saved and resets when a document opens. Result: `{zoom, centerU, centerV}` after clamping."}},
 {"id": "trigger_hint", "label": "Trigger dialog hint", "availableIn": ["in_world", "dialog"],
  "params": {"type": "object", "required": ["id"], "properties": {"id": {"type": "string", "description": "Hint id from the loaded hints.tsv: an output unit name (dialog line) or LOG_<8 hex> (quest log entry)"}, "kind": {"type": "string", "enum": ["dialog", "log"], "description": "Default: log for LOG_ ids, else dialog; must match the table's source"}}},
  "docs": {"summary": "Runs the code path a dialog line or a quest log entry takes (L15-H2, docs/tech/hints.md): stores the hint in this save and, if its targets are new, queues the 'Hint unlocked' banner and the map. Result: `{id, unlocked, alreadyUnlocked, banner}`; a second trigger of the same id changes nothing. Refused while hints are off (`data.hints.reason`) or for ids the table does not have. Disabled while hints are off.",
   "impacts": [{"ref": "data.hints", "effect": "Id unlocked, pending hint and phase"}, {"ref": "data.mapStorage.hints", "effect": "+1"}]}}
],
)json"
R"json("flows": [
 {"id": "smoke", "name": "Smoke: dev save, inventory, screenshots", "product": "opengothic", "tags": ["smoke"],
  "description": "Loads the dev save (slot 20, see docs/tech/debug-interface.md), opens and closes the inventory and takes screenshots.",
  "steps": [
   {"do": "navigate", "state": "in_world", "params": {"save": 20},
    "expect": [{"path": "state", "op": "eq", "value": "in_world"}, {"path": "data.world", "op": "exists"}, {"path": "data.player", "op": "exists"}]},
   {"do": "screenshot", "label": "in world"},
   {"do": "action", "action": "open_inventory",
    "expect": [{"path": "state", "op": "eq", "value": "inventory"}, {"path": "params.mode", "op": "eq", "value": "player"}]},
   {"do": "screenshot", "label": "inventory"},
   {"do": "action", "action": "close_inventory", "expect": [{"path": "state", "op": "eq", "value": "in_world"}]}]},
 {"id": "hint-status", "name": "Dialog hints: table loaded, nothing pending", "product": "opengothic", "tags": ["hints"],
  "description": "Loads the dev save and checks the hint runtime (L15-H2): the table is loaded (needs OG_HINTS or the app's hints.tsv with a matching GOTHIC.DAT checksum) and no hint is pending. To see the banner, run trigger_hint with an id from your local hints.tsv afterwards.",
  "steps": [
   {"do": "navigate", "state": "in_world", "params": {"save": 20}, "expect": [{"path": "state", "op": "eq", "value": "in_world"}]},
   {"do": "assert", "expect": [{"path": "data.hints.phase", "op": "eq", "value": "none"}, {"path": "data.hints.queued", "op": "eq", "value": 0}]},
   {"do": "assert", "expect": [{"path": "data.hints.loaded", "op": "eq", "value": true}], "continueOnFailure": true}]},
 {"id": "teleport-screenshot", "name": "Teleport and screenshot", "product": "opengothic", "tags": ["smoke", "world"],
  "description": "Loads the dev save, teleports the hero to a waypoint in Xardas' tower and takes a screenshot there.",
  "steps": [
   {"do": "navigate", "state": "in_world", "params": {"save": 20}, "expect": [{"path": "state", "op": "eq", "value": "in_world"}]},
   {"do": "action", "action": "teleport_waypoint", "params": {"waypoint": "NW_XARDAS_TOWER_IN1_26"},
    "expect": [{"path": "state", "op": "eq", "value": "in_world"}, {"path": "data.player.nearestWaypoint", "op": "eq", "value": "NW_XARDAS_TOWER_IN1_26"}]},
   {"do": "screenshot", "label": "teleport destination"}]},
 {"id": "save-load-roundtrip", "name": "Quick save / load roundtrip", "product": "opengothic", "tags": ["saves"],
  "description": "Loads the dev save, sets gold, quick-saves (overwrites save_slot_0.sav in the dev run dir), changes gold and loads the quick save again: the saved gold must be back.",
  "steps": [
   {"do": "navigate", "state": "in_world", "params": {"save": 20}, "expect": [{"path": "state", "op": "eq", "value": "in_world"}]},
   {"do": "setData", "patch": {"player": {"gold": 1234}}, "expect": [{"path": "data.player.gold", "op": "eq", "value": 1234}]},
   {"do": "action", "action": "quick_save", "expect": [{"path": "state", "op": "eq", "value": "in_world"}]},
   {"do": "setData", "patch": {"player": {"gold": 0}}, "expect": [{"path": "data.player.gold", "op": "eq", "value": 0}]},
   {"do": "action", "action": "load_save", "params": {"slot": "q"},
    "expect": [{"path": "data.world", "op": "exists"}, {"path": "data.player.gold", "op": "eq", "value": 1234}]},
   {"do": "wait", "untilState": "in_world", "timeoutMs": 10000}]},
)json"
// D-017: scenarios for the debug hub's Review tab. Hubs before 2.1 get the "clip" steps as screenshots
// (DebugManifest::compatJson); the label is the scenario's title there.
R"json( {"id": "release-review", "name": "Release review: one scenario per player-visible feature", "product": "opengothic", "tags": ["release", "review"],
  "description": "Captures the review scenarios of a release candidate for the debug hub's Review tab (docs/tech/release-checklist.md): menus, the world, the inventory, the map with fog of war and own pins, a letter and Xardas' dialog. Starts from dev save slot 20 and ends in a new game. Needs hub 2.1 for the review catalog and clips; older hubs run it with screenshots only.",
  "steps": [
   {"do": "navigate", "state": "in_world", "params": {"save": 20}, "expect": [{"path": "state", "op": "eq", "value": "in_world"}, {"path": "data.world", "op": "eq", "value": "newworld.zen"}]},
   {"do": "navigate", "state": "main_menu", "params": {"menu": "main"}, "expect": [{"path": "state", "op": "eq", "value": "main_menu"}]},
   {"do": "screenshot", "scenario": "menu/main", "label": "Main menu (in game)", "maxWidth": 1280,
    "description": "The in-game main menu (Esc), opened over the dev save.",
    "checks": ["All menu entries are readable and none is cut off", "Exactly one entry is highlighted", "The version at the bottom right is the build under review (OpenGothic fork <version>+<commit>)"]},
   {"do": "navigate", "state": "in_world", "params": {}},
   {"do": "screenshot", "scenario": "world/start-xardas", "label": "Start in Xardas' tower", "maxWidth": 1280,
    "description": "The hero right after loading the dev save at the start of the game.",
    "checks": ["The hero stands in Xardas' tower, lit by the torch and candles", "No missing textures, black patches or flickering shadows", "The health bar shows at the bottom left"]},
   {"do": "navigate", "state": "main_menu", "params": {"menu": "status"}, "expect": [{"path": "params.menu", "op": "eq", "value": "status"}]},
   {"do": "screenshot", "scenario": "menu/status", "label": "Character sheet", "maxWidth": 1280,
    "description": "The status screen (B) of the start hero.",
    "checks": ["Name, guild, level and experience are filled in", "Attribute and skill columns are aligned", "All text stays inside the parchment"]},
   {"do": "navigate", "state": "in_world", "params": {}},
   {"do": "action", "action": "give_item", "params": {"item": "ItMi_Gold", "count": 100}},
   {"do": "action", "action": "give_item", "params": {"item": "ItFo_Apple", "count": 3}},
   {"do": "action", "action": "give_item", "params": {"item": "ItPo_Health_01", "count": 2}},
   {"do": "action", "action": "open_inventory", "expect": [{"path": "state", "op": "eq", "value": "inventory"}, {"path": "params.mode", "op": "eq", "value": "player"}]},
   {"do": "screenshot", "scenario": "inventory/player", "label": "Own inventory", "maxWidth": 1280,
    "description": "The own inventory (Tab) with gold, apples and health potions.",
    "checks": ["Gold, apples and health potions show with their icons and counts", "The selected item shows its name and description", "No empty or black item cells"]},
   {"do": "action", "action": "close_inventory", "expect": [{"path": "state", "op": "eq", "value": "in_world"}]},
   {"do": "action", "action": "open_map", "expect": [{"path": "state", "op": "eq", "value": "document"}, {"path": "params.fog", "op": "eq", "value": true}]},
   {"do": "screenshot", "scenario": "map/fog-start", "label": "Map at the start (fog of war)", "maxWidth": 1280,
    "description": "M without a map item at the start of the game: the map view with fog of war.",
    "checks": ["The hero arrow sits at Xardas' tower", "Only the area around the tower is uncovered", "Unexplored areas are dark parchment, explored ones clear", "The edge of the uncovered area is soft, not blocky", "The fog stays on the parchment: its torn edges and the world behind are not darkened"]},
   {"do": "navigate", "state": "in_world", "params": {}},
   {"do": "action", "action": "teleport_waypoint", "params": {"waypoint": "NW_FARM1_OUT_01"}},
   {"do": "wait", "ms": 1000},
   {"do": "action", "action": "teleport_waypoint", "params": {"waypoint": "NW_TAVERNE_IN_01"}},
   {"do": "wait", "ms": 1000},
   {"do": "action", "action": "teleport_waypoint", "params": {"waypoint": "NW_BIGFARM_LAKE_01"}},
   {"do": "wait", "ms": 1000},
   {"do": "action", "action": "teleport_waypoint", "params": {"waypoint": "NW_CITY_MERCHANT_PATH_36"}},
   {"do": "wait", "ms": 1000},
   {"do": "action", "action": "set_time", "params": {"hour": 12}},
   {"do": "clip", "scenario": "world/khorinis-market", "label": "Khorinis market at noon", "durationMs": 5000, "fps": 6, "maxWidth": 640,
    "description": "A few seconds at a market stall in Khorinis at noon.",
    "checks": ["NPCs at the stall move without jerks or freezes", "No flickering shadows or textures", "Sky and light look like noon"]},
   {"do": "action", "action": "open_map", "expect": [{"path": "state", "op": "eq", "value": "document"}, {"path": "data.fog.cells", "op": "gt", "value": 100}]},
   {"do": "screenshot", "scenario": "map/fog-explored", "label": "Map after exploring", "maxWidth": 1280,
    "description": "The fog after teleports to Lobart's farm, the tavern, the lake by Onar's farm and the market.",
    "checks": ["Clear spots at Xardas' tower, Lobart's farm, the tavern, the lake by Onar's farm and the market", "Everything else stays dark parchment", "The hero arrow is in the Khorinis market"]},
   {"do": "action", "action": "remove_map_pin", "params": {"all": true}, "expect": [{"path": "data.mapPins.count", "op": "eq", "value": 0}]},
   {"do": "action", "action": "add_map_pin", "params": {"x": 8765, "z": 5025, "type": "merchant", "label": "H\u00e4ndler"}},
   {"do": "action", "action": "add_map_pin", "params": {"x": 14233, "z": -15275, "type": "loot", "label": "R\u00fcbenfeld"}},
   {"do": "action", "action": "add_map_pin", "params": {"x": 37731, "z": -2344, "type": "note", "label": "Gr\u00fc\u00dfe an Orlan"}},
   {"do": "action", "action": "add_map_pin", "params": {"x": 52813, "z": -8570, "type": "quest", "label": "S\u00f6ldner bei Onar"},
    "expect": [{"path": "data.mapPins.count", "op": "eq", "value": 4}]},
   {"do": "action", "action": "map_click", "params": {"u": 0.297, "v": 0.489, "button": "none"}, "expect": [{"path": "data.mapPins.count", "op": "eq", "value": 4}]},
   {"do": "screenshot", "scenario": "map/pins", "label": "Own pins with labels", "maxWidth": 1280,
    "description": "Four own pins with umlaut labels on the map view (merchant 'H\u00e4ndler' at the market, loot 'R\u00fcbenfeld' at Lobart's farm, note 'Gr\u00fc\u00dfe an Orlan' at the tavern, quest 'S\u00f6ldner bei Onar' at the lake by Onar's farm); the pointer rests on the market pin.",
    "checks": ["Pin 'H\u00e4ndler' sits exactly at the hero arrow in the market", "Its tooltip reads 'H\u00e4ndler: H\u00e4ndler' with the umlaut rendered", "Each pin shows its own icon (merchant, loot, note, quest)", "Pins sit on the uncovered spots, not shifted"]},
   {"do": "action", "action": "map_click", "params": {"u": 0.3, "v": 0.75, "button": "left"}, "expect": [{"path": "data.mapPins.count", "op": "eq", "value": 5}]},
   {"do": "screenshot", "scenario": "map/pin-picker", "label": "Pin icon picker", "maxWidth": 1280,
    "description": "A left click on an empty spot of the map: a new pin and its icon picker.",
    "checks": ["A new pin appears where the click was", "The icon bar with the six pin types, the label field and delete opens next to it", "The picker stays inside the map page"]},
   {"do": "action", "action": "map_zoom", "params": {"level": 3, "centerU": 0.32, "centerV": 0.62}, "expect": [{"path": "data.mapPins.count", "op": "eq", "value": 5}]},
   {"do": "screenshot", "scenario": "map/zoomed", "label": "Map zoomed in (3x)", "maxWidth": 1280,
    "description": "The map view zoomed to 3x around the market and Lobart's farm (map_zoom, as the mouse wheel does), with the pins of map/pins and map/pin-picker.",
    "checks": ["The zoomed map fills the parchment area, no empty space at the edges", "Pins are larger than on the whole map but still small next to the map details", "Pins, fog and hero arrow line up with the map as on the whole map", "Nothing is drawn outside the map area"]},
   {"do": "navigate", "state": "in_world", "params": {}},
   {"do": "action", "action": "give_item", "params": {"item": "ItWr_Passierschein"}},
   {"do": "action", "action": "open_document", "params": {"item": "ItWr_Passierschein"}, "expect": [{"path": "params.kind", "op": "eq", "value": "document"}]},
   {"do": "screenshot", "scenario": "document/letter", "label": "Letter: pass to Khorinis", "maxWidth": 1280,
    "description": "A letter (the pass to the upper quarter) opened from the inventory.",
    "checks": ["The letter shows centred on its parchment", "The text is complete and readable, no missing characters", "The world behind it is not darkened or distorted"]},
   {"do": "navigate", "state": "in_world", "params": {}},
   {"do": "wait", "ms": 3000},
   {"do": "action", "action": "give_item", "params": {"item": "ItWr_Map_NewWorld"}},
   {"do": "action", "action": "open_map", "expect": [{"path": "state", "op": "eq", "value": "document"}, {"path": "data.fog.wholeMap", "op": "eq", "value": true}]},
   {"do": "action", "action": "map_click", "params": {"u": 0.655, "v": 0.636, "button": "none"}},
   {"do": "screenshot", "scenario": "map/real-map-pins", "label": "Pins on the Khorinis map item", "maxWidth": 1280,
    "description": "The cartographer's map of Khorinis (a real map item) with the own pins of map/pins and map/pin-picker; the pointer rests on the quest pin by Onar's farm.",
    "checks": ["The whole Khorinis map shows, without fog", "The five pins sit at the same places as on the map view", "The tooltip of the Onar pin reads 'S\u00f6ldner bei Onar' with the umlaut rendered"]},
   {"do": "action", "action": "remove_map_pin", "params": {"all": true}, "expect": [{"path": "data.mapPins.count", "op": "eq", "value": 0}]},
   {"do": "navigate", "state": "in_world", "params": {}},
   {"do": "navigate", "state": "in_world", "params": {"newGame": true}},
   {"do": "wait", "untilState": "dialog", "timeoutMs": 10000},
)json"
R"json(   {"do": "action", "action": "dialog_skip"}, {"do": "wait", "ms": 300},
   {"do": "action", "action": "dialog_skip"}, {"do": "wait", "ms": 300},
   {"do": "action", "action": "dialog_skip"}, {"do": "wait", "ms": 300},
   {"do": "action", "action": "dialog_skip"}, {"do": "wait", "ms": 300},
   {"do": "action", "action": "dialog_skip"}, {"do": "wait", "ms": 300},
   {"do": "action", "action": "dialog_skip"}, {"do": "wait", "ms": 300},
   {"do": "wait", "ms": 500},
   {"do": "assert", "expect": [{"path": "data.dialog.selected", "op": "exists"}], "continueOnFailure": true},
   {"do": "screenshot", "scenario": "dialog/xardas-choices", "label": "Xardas' dialog choices", "maxWidth": 1280,
    "description": "A new game: Xardas' first dialog, after skipping his lines, with the first choices.",
    "checks": ["Two choices are shown at the bottom, fully readable", "The highlighted choice stands out", "Xardas and the hero face each other in the tower"]}]}
],
)json"
R"json("dataSchema": {"type": "object", "description": "Writable with setData: time.hour, time.minute, player.hp, player.mana, player.gold; everything else is read-only", "properties": {
 "build": {"type": "object", "readOnly": true, "properties": {
   "version": {"type": "string", "readOnly": true}, "git": {"type": "string", "readOnly": true}, "platform": {"type": "string", "readOnly": true},
   "headless": {"type": "boolean", "readOnly": true, "description": "Started with -headless-tick: keeps ticking while no frames are presented"}}},
 "world": {"type": ["string", "null"], "readOnly": true, "description": "Loaded world, e.g. newworld.zen"},
 "chapter": {"type": ["integer", "null"], "readOnly": true, "description": "Script variable KAPITEL"},
 "time": {"type": ["object", "null"], "properties": {
   "day": {"type": "integer", "readOnly": true}, "hour": {"type": "integer", "minimum": 0, "maximum": 23, "description": "Writable; keeps the day"}, "minute": {"type": "integer", "minimum": 0, "maximum": 59, "description": "Writable; keeps the day"}}},
 "player": {"type": ["object", "null"], "properties": {
   "hp": {"type": "integer", "minimum": 1, "description": "Writable, 1..maxHp"}, "maxHp": {"type": "integer", "readOnly": true},
   "mana": {"type": "integer", "minimum": 0, "description": "Writable, 0..maxMana"}, "maxMana": {"type": "integer", "readOnly": true},
   "level": {"type": "integer", "readOnly": true}, "xp": {"type": "integer", "readOnly": true},
   "learningPoints": {"type": "integer", "readOnly": true}, "gold": {"type": "integer", "minimum": 0, "description": "Writable: adds or removes the gold item"},
   "guild": {"type": "integer", "readOnly": true, "description": "Guild id (GIL_* constant)"},
   "position": {"type": "object", "readOnly": true, "properties": {"x": {"type": "number"}, "y": {"type": "number"}, "z": {"type": "number"}}},
   "waypoint": {"type": ["string", "null"], "readOnly": true, "description": "Waypoint the hero last stood on"},
   "nearestWaypoint": {"type": ["string", "null"], "readOnly": true}}},
 "inventory": {"type": ["object", "null"], "readOnly": true, "properties": {
   "count": {"type": "integer", "readOnly": true, "description": "Item stacks in the inventory"},
   "equipped": {"type": "array", "readOnly": true, "items": {"type": "string"}, "description": "Script instances of equipped items"},
   "top": {"type": "array", "readOnly": true, "maxItems": 20, "description": "First 20 stacks in inventory order",
     "items": {"type": "object", "properties": {"id": {"type": "string"}, "name": {"type": "string"}, "count": {"type": "integer"}}}}}},
 "fog": {"type": ["object", "null"], "readOnly": true, "description": "Fog of war of the current world (T2b)", "properties": {
   "cells": {"type": "integer", "readOnly": true, "description": "Explored 1000x1000 cells of the current world"},
   "wholeMap": {"type": "boolean", "readOnly": true, "description": "The hero carries a map of the whole world, so the map shows no fog"}}},
 "mapPins": {"type": ["object", "null"], "readOnly": true, "description": "Own map pins of the current world (T2c)", "properties": {
   "count": {"type": "integer", "readOnly": true, "description": "Pins in the current world (at most 200)"},
   "pins": {"type": "array", "readOnly": true, "items": {"type": "object", "properties": {"index": {"type": "integer"}, "type": {"type": "string", "enum": ["merchant", "teacher", "loot", "quest", "danger", "note"]}, "label": {"type": "string"}, "x": {"type": "integer", "description": "World x, rounded"}, "z": {"type": "integer", "description": "World z, rounded"}}}}}},
 "mapZones": {"type": ["object", "null"], "readOnly": true, "description": "Map zones of the current world the hero has discovered (T15)", "properties": {
   "count": {"type": "integer", "readOnly": true, "description": "Discovered zones of the current world"},
   "total": {"type": "integer", "readOnly": true, "description": "Zones the current world has in the zone table"},
   "discovered": {"type": "array", "readOnly": true, "items": {"type": "string"}, "description": "Zone ids in the order they were discovered, e.g. city_harbour"}}},
 "mapNpcs": {"type": ["object", "null"], "readOnly": true, "description": "NPC tags of the current world: NPCs the hero talked to or targeted (T16)", "properties": {
   "count": {"type": "integer", "readOnly": true, "description": "Tagged NPCs of the current world (at most 1024)"},
   "shown": {"type": "integer", "readOnly": true, "description": "Tags with a marker on the map: the NPC is in the world and alive"},
   "quest": {"type": "integer", "readOnly": true, "description": "Shown tags whose name appears in an open quest-log entry (T17)"},
   "tags": {"type": "array", "readOnly": true, "items": {"type": "object", "properties": {"instance": {"type": "string", "description": "Script instance name, e.g. VLK_407_HAKON"}, "kind": {"type": "string", "enum": ["enemy", "friendly", "trader", "trainer", "trader_trainer"]}, "world": {"type": "string"}, "name": {"type": ["string", "null"], "description": "Display name, null if the NPC is not in the world"}, "x": {"type": ["integer", "null"], "description": "Live world x, rounded"}, "z": {"type": ["integer", "null"], "description": "Live world z, rounded"}, "shown": {"type": "boolean"}, "quest": {"type": "boolean", "description": "Name appears in an open quest-log entry (T17)"}, "questTopic": {"type": ["string", "null"], "description": "Title of the first running mission naming the NPC, null if none"}}}}}},
 "mapChests": {"type": ["object", "null"], "readOnly": true, "description": "Chests of the current world the hero has interacted with (T18)", "properties": {
   "count": {"type": "integer", "readOnly": true, "description": "Chests shown on the map: touched and still locked or holding items"},
   "total": {"type": "integer", "readOnly": true, "description": "Touched chests of the current world"},
   "chests": {"type": "array", "readOnly": true, "items": {"type": "object", "properties": {"id": {"type": "string", "description": "name:<vob name> or pos:x:y:z"}, "x": {"type": "integer", "description": "World x, rounded"}, "z": {"type": "integer", "description": "World z, rounded"}, "locked": {"type": ["boolean", "null"], "description": "Lock not cracked, read live; null if the container was not found"}, "items": {"type": ["integer", "null"], "description": "Items inside, read live; null if the container was not found"}}}}}},
 "mapStorage": {"type": ["object", "null"], "readOnly": true, "description": "Where the map data of this session lives (L15-T2, D-024): per-save sidecar save_slot_<n>.ogmap, pins and waypoint shared per playthrough in playthrough_<id>.ogmap", "properties": {
   "sidecar": {"type": "string", "enum": ["new", "bound", "none", "stale-adoptable", "stale-foreign", "unreadable"], "description": "Sidecar state at load (bound after a save; new for a new game). stale-foreign and unreadable load the save's own pins under a new playthrough id"},
   "playthrough": {"type": "string", "description": "Playthrough id (16 hex characters, or legacy for saves from before 1.0.6)"},
   "revision": {"type": "integer", "description": "Revision of the playthrough file, +1 per write"},
   "pinSource": {"type": "string", "enum": ["playthrough file", "zip seed", "legacy seed", "legacy union", "adopted stale", "older file merged", "empty"], "description": "Where the shared pins came from at load; adopted stale and older file merged are unions with the save's own pins"},
   "seedSlot": {"type": ["string", "null"], "description": "Legacy seed: the save file the pins came from"},
   "pinsTotal": {"type": "integer", "description": "Own pins of all worlds"},
   "mapDataSaved": {"type": "boolean", "description": "The last write of map data (save, pin change) went through; false also shows 'Map data not saved' in game"},
   "lastError": {"type": ["string", "null"], "description": "Why the last write of map data failed, else null"},
   "waypoint": {"type": ["object", "null"], "description": "The one active waypoint (shared per playthrough)", "properties": {"world": {"type": "string"}, "x": {"type": "integer"}, "z": {"type": "integer"}, "label": {"type": "string"}}},
   "openedMapItems": {"type": "array", "items": {"type": "string"}, "description": "Map items opened from the inventory at least once (per save)"},
   "hints": {"type": "integer", "description": "Unlocked dialog hints (per save)"}}},
 "hints": {"type": ["object", "null"], "readOnly": true, "description": "Dialog hint runtime (L15-H2, docs/tech/hints.md); null without a game session", "properties": {
   "loaded": {"type": "boolean", "description": "hints.tsv loaded; false: the feature is off"},
   "reason": {"type": ["string", "null"], "description": "Why hints are off (no table, unreadable, bad header, unsupported schema v<n>, bad row <n>, GOTHIC.DAT unreadable, GOTHIC.DAT checksum differs from hints.tsv), null when loaded"},
   "path": {"type": "string", "description": "The table path: OG_HINTS, else ../Resources/hints.tsv next to the executable"},
   "rows": {"type": "integer", "description": "Table rows read"},
   "rejected": {"type": "integer", "description": "Well-formed rows skipped because the hint store cannot hold them (id or name over 64, target over 160 characters, zone id not lower case)"},
   "autoJump": {"type": "boolean", "description": "[GAME] mapHintAutoJump: open the map for a new hint in the current world"},
   "unlockedCount": {"type": "integer", "description": "Hints unlocked in this save"},
   "unlocked": {"type": "array", "items": {"type": "string"}, "description": "The last 64 unlocked hint ids, in unlock order"},
   "phase": {"type": "string", "enum": ["none", "wait_line", "banner", "map"], "description": "wait_line: the line that unlocked it still plays; banner: 'Hint unlocked' shows; map: the map is open, the world paused"},
   "queued": {"type": "integer", "description": "Hints waiting for their banner, the pending one included"},
   "pending": {"type": ["object", "null"], "description": "The hint the banner or the map shows (HintRuntime::pending, the H3 hook)", "properties": {"id": {"type": "string"}, "source": {"type": "string", "enum": ["dialog", "log"]}, "world": {"type": "string"}, "targets": {"type": "array", "items": {"type": "string"}, "description": "Target keys of the table row for that world"}, "inWorld": {"type": "boolean", "description": "The target is in the hero's world, so the map can open"}, "mapOpened": {"type": "boolean"}}}}},
 "questsActive": {"type": ["integer", "null"], "readOnly": true, "description": "Running quests in the quest log"},
 "dialog": {"type": ["object", "null"], "readOnly": true, "description": "Only while a dialog runs",
   "properties": {"choices": {"type": "array", "readOnly": true, "items": {"type": "string"}, "description": "Choice titles while the choice menu is shown, else empty"},
     "selected": {"type": ["integer", "null"], "readOnly": true, "description": "Highlighted choice, null while no choices are shown"}}},
 "paused": {"type": "boolean", "readOnly": true},
 "ui": {"type": "object", "readOnly": true, "properties": {"cursor": {"type": "boolean", "readOnly": true, "description": "Mouse cursor shown (MainWindow::uiCursor)"}}},
 "settings": {"type": "object", "readOnly": true, "properties": {"mouseCursorToggle": {"type": "integer", "readOnly": true, "description": "Gothic.ini [GAME] mouseCursorToggle"}, "mapHintAutoJump": {"type": "integer", "readOnly": true, "description": "Gothic.ini [GAME] mapHintAutoJump (default 1): a new hint opens the map"}}}
}}
})json";

std::string_view DebugManifest::json() {
  return std::string_view(manifest, sizeof(manifest) - 1);
  }

static std::string makeCompatJson() {
  rapidjson::Document doc;
  doc.Parse(manifest, sizeof(manifest) - 1);
  if(doc.HasParseError() || !doc.IsObject())
    return std::string(DebugManifest::json());
  if(auto flows = doc.FindMember("flows"); flows != doc.MemberEnd() && flows->value.IsArray()) {
    for(auto& f : flows->value.GetArray()) {
      auto steps = f.FindMember("steps");
      if(!f.IsObject() || steps == f.MemberEnd() || !steps->value.IsArray())
        continue;
      for(auto& st : steps->value.GetArray()) {
        auto kind = st.FindMember("do");
        if(kind == st.MemberEnd() || !kind->value.IsString() || std::string_view(kind->value.GetString()) != "clip")
          continue;
        kind->value.SetString("screenshot");
        st.RemoveMember("durationMs");
        st.RemoveMember("fps");
        }
      }
    }
  rapidjson::StringBuffer                    sb;
  rapidjson::Writer<rapidjson::StringBuffer> w(sb);
  doc.Accept(w);
  return sb.GetString();
  }

std::string_view DebugManifest::compatJson() {
  static const std::string compat = makeCompatJson();
  return compat;
  }

bool DebugManifest::hubSupportsClips(std::string_view hubVersion) {
  int  part[2] = {};
  auto at  = hubVersion.data();
  auto end = hubVersion.data() + hubVersion.size();
  for(int i = 0; i < 2; ++i) {
    auto r = std::from_chars(at, end, part[i]);
    if(r.ec != std::errc() || (i == 0 && (r.ptr == end || *r.ptr != '.')))
      return false;
    at = r.ptr + 1;
    }
  return part[0] > 2 || (part[0] == 2 && part[1] >= 1);
  }
