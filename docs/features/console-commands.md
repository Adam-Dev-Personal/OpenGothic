# Console commands (Marvin)

## Status

**In progress** (T12: commands for a character respec).

## What it does

The Marvin console (F2) is the developer console of the original game. Besides upstream's commands (`goto waypoint`, `insert`, `set time`, `cheat god`, ...) the fork adds commands that change the hero's abilities, for example to turn a dexterity build into a two-handed strength build:

| Command | Effect |
| --- | --- |
| `set attribute <str\|dex\|hp\|hpmax\|mana\|manamax> <value>` | Sets strength, dexterity, hit points, maximum hit points, mana or maximum mana. Lowering `hpmax` or `manamax` lowers the current value with it; `hp` and `mana` are capped at their maximum. `hp` and `hpmax` must be at least 1. |
| `set talent <1h\|2h\|bow\|crossbow> <level> [hitchance]` | Sets a fight talent: level `0` (untrained), `1` (fighter) or `2` (master), and optionally the hit chance in percent (0 to 100). Without a hit chance the current one stays. The fight animations change right away, as after learning at a teacher. |
| `set lp <value>` | Sets the learning points. |
| `edit abilities` or `show abilities` | Prints strength, dexterity, hit points, mana, learning points and the level and hit chance of the four fight talents. |

Every `set` command prints the new values afterwards. All values are whole numbers of 0 or more. The changes are part of the hero and stay after saving and loading.

Example respec from dexterity to two-handed:

```
set attribute str 120
set attribute dex 10
set talent 2h 2 60
set talent bow 0
set lp 30
show abilities
```

When an attribute goes down, equipped items whose requirements are no longer met are unequipped, as when an attribute drops in the game (for example a bow after lowering dexterity).

The commands only work in Marvin mode, in a loaded game, and always change the hero. Otherwise they print an error such as `set lp: only available in Marvin mode` or `set lp: no world is loaded`. A command with a wrong value prints what is allowed (`set talent 2h: level must be 0, 1 or 2`).

## Controls

| Input | Where | Effect |
| --- | --- | --- |
| Type `MARVIN` | status screen (B) | turns Marvin mode on (as in the original game); `-devmode` on the command line turns it on at start |
| F2 | in game, Marvin mode | opens the console |
| Tab | console | completes the command word, e.g. `set att` → `set attribute `, `set attribute s` → `set attribute str `, `set talent c` → `set talent crossbow ` |
| Return | console | runs the command |

## Settings

None.

## Known limitations

- Tab completion stops where several commands match (`set attribute h` could be `hp` or `hpmax`).
- The talent commands cover only the four fight talents. Other talents (sneaking, lock picking, magic circles, ...) and the hero's level and experience are not changed.
- The commands set the values directly: no learning points are spent or refunded, and no teacher dialog runs.
