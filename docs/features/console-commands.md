# Console commands (Marvin)

## Status

**In progress** (T12: commands for a character respec; T13: learned counters).

## What it does

The Marvin console (F2) is the developer console of the original game. Besides upstream's commands (`goto waypoint`, `insert`, `set time`, `cheat god`, ...) the fork adds commands that change the hero's abilities, for example to turn a dexterity build into a two-handed strength build:

| Command | Effect |
| --- | --- |
| `set attribute <str\|dex\|hp\|hpmax\|mana\|manamax> <value>` | Sets strength, dexterity, hit points, maximum hit points, mana or maximum mana. Lowering `hpmax` or `manamax` lowers the current value with it; `hp` and `mana` are capped at their maximum. `hp` and `hpmax` must be at least 1. For `str`, `dex` and `manamax` the learned counter moves by the same amount (see below). |
| `set talent <1h\|2h\|bow\|crossbow> <level> [hitchance]` | Sets a fight talent: level `0` (untrained), `1` (fighter) or `2` (master), and optionally the hit chance in percent (0 to 100). Without a hit chance the current one stays. The fight animations change right away, as after learning at a teacher. The talent's learned counter moves by the change of the hit chance. |
| `set learned <str\|dex\|manamax\|1h\|2h\|bow\|crossbow> <value>` | Sets a learned counter directly, without changing the visible value. |
| `set lp <value>` | Sets the learning points. |
| `edit abilities` or `show abilities` | Prints strength, dexterity, hit points, mana, learning points and the level and hit chance of the four fight talents, each learnable value with its learned counter, for example `str 10 (learned 10)` and `talent 1h: level 0, hit chance 10% (learned 10)`. |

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

### Learned counters (teacher prices)

Gothic 2's scripts do not price a teacher's lesson by the visible value but by a hidden "learned" counter per value: strength, dexterity, maximum mana and the hit chance of one-handed, two-handed, bow and crossbow. Each counter starts at 10 and goes up only by what was learned at a teacher or gained permanently (potions, blessings); equipment such as a belt or a weapon bonus changes only the visible value. The price of one point (or percent) comes from the counter before the purchase:

| Counter | Price per point |
| --- | --- |
| under 30 | 1 LP |
| 30 to 59 | 2 LP |
| 60 to 89 | 3 LP |
| 90 to 119 | 4 LP |
| 120 or more | 5 LP |

`set attribute` and `set talent` move the counter by the same amount as the value, so a respec keeps the prices right. Counters never go below 0. `hp`, `hpmax` and `mana` have no counter. `set learned` sets a counter directly. Gothic 1 scripts have no counters: there the commands change only the visible values, `show abilities` prints `(learned n/a)`, and `set learned` prints an error.

### Full reset

To put a value back to a fresh character, so that both the value and the price start over:

1. Take off equipment that changes the value (belts, rings, amulets, weapons with a bonus), otherwise the bonus ends up in the counter.
2. Set the values, e.g. `set attribute dex 10`, `set talent bow 0 10`.
3. Set the counters to the same base: `set learned dex 10`, `set learned bow 10`.
4. Check with `show abilities` and put the equipment back on.

### Repairing a save respecced with 1.0.2

In fork 1.0.2, `set attribute` and `set talent` changed only the visible values, so teachers kept charging by the old counters (for example 2 LP per dexterity point after lowering dexterity from 34 to 10). Load the save, check the counters with `show abilities` and set them to the values you want to pay from, for example:

```
set learned dex 10
set learned 1h 10
set learned bow 10
```

Then save the game; the counters are stored with the hero.

### Unequipping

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

- Tab completion stops where several commands match (`set attribute h` could be `hp` or `hpmax`, `set l` could be `set lp` or `set learned`).
- The talent commands cover only the four fight talents. Other talents (sneaking, lock picking, magic circles, ...) and the hero's level and experience are not changed.
- The commands set the values directly: no learning points are spent or refunded, and no teacher dialog runs.
- The learned counters come from the Gothic 2 scripts (`REAL_STRENGTH` ... `REAL_TALENT_CROSSBOW`). A mod that renames or drops them behaves like Gothic 1: only the visible values change.
