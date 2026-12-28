#!/usr/bin/env python3
"""Generate the dialog hint table (L15, D-025) from the local game data.

A hint is a dialog line (or a quest log entry) that tells the hero where something is. When the
engine plays such a line it can show "Hint unlocked" and the map with the target marked
(docs/tech/hints.md). This script builds the table of hints offline, on the owner's machine:

  extract       GOTHIC.DAT + OU texts + world dumps -> hint-candidates.json (contains game text)
  ai-batch      candidates -> batch files for an AI classification pass run by the dev-lead
  merge         candidates + AI answers -> hints-review.json (contains game text)
  review-sheet  hints-review.json -> hints-review.html, a self-contained page for the owner's review
  build-table   hints-review.json + hints-decisions.json -> hints.tsv (ids only, no text)
  link-quests   GOTHIC.DAT + hints.tsv -> the same hints.tsv with '#quest' lines: which quests a hint belongs to
  link-notes    GOTHIC.DAT + world dumps + hints.tsv -> the same hints.tsv with '#note' lines: the people that the
                entries of the journal's note topics (traders, teachers ...) are about

Everything except the final hints.tsv contains game text and stays local: generated files go to
~/Dev/OpenGothic-dev/generated/, never into the repo, a PR or a screenshot (D111 #10). hints.tsv holds
ids only (output-unit names, script symbols, zone ids, waypoint names) and is bundled into the
release app by tools/release/make-release.sh.

Inputs of extract:
  --gamedata   the game dir; GOTHIC.DAT and Ou.lsc are read from _work/Data/Scripts/ (Steam and GOG
               installs: from the Data/*.vdf archives if they hold them)
  --dumps      <WORLD>.tsv way-net and vob dumps of tools/dev/map-zones/dump-world.cpp (as for
               gen-map-zones.py); default <out>/dumps. Without them waypoints, NPC homes, monster
               spawns and item places have no world or zone.
  --zones      common/game/mapzonedata.cpp (zone ids, names, outlines, places); default: this repo's

Typical run (docs/tech/hints.md#generating-the-table):

  G=~/Dev/OpenGothic-dev/generated
  python3 -I tools/dev/gen-hints.py extract --gamedata ~/Dev/OpenGothic-dev/gamedata --out $G
  python3 -I tools/dev/gen-hints.py ai-batch --in $G/hint-candidates.json --out $G/ai --size 40
  # the dev-lead runs the classifier over $G/ai/batch-*.jsonl -> $G/ai/answers-*.jsonl (PROMPT.md)
  python3 -I tools/dev/gen-hints.py merge --candidates $G/hint-candidates.json --ai $G/ai \\
      --out $G/hints-review.json
  python3 -I tools/dev/gen-hints.py review-sheet --in $G/hints-review.json --out $G/hints-review.html
  # the owner reviews the page and exports hints-decisions.json
  python3 -I tools/dev/gen-hints.py build-table --review $G/hints-review.json \\
      --decisions ~/Downloads/hints-decisions.json --out $G/hints.tsv
  python3 -I tools/dev/gen-hints.py link-quests --gamedata ~/Dev/OpenGothic-dev/gamedata --table $G/hints.tsv
  python3 -I tools/dev/gen-hints.py link-notes --gamedata ~/Dev/OpenGothic-dev/gamedata --dumps $G/dumps \\
      --overrides $G/note-overrides.json --table $G/hints.tsv

Python standard library only.
"""

import argparse
import collections
import glob
import hashlib
import json
import math
import os
import re
import struct
import sys

SCHEMA = 1                      # version of hint-candidates.json, hints-review.json, hints-decisions.json, hints.tsv
TABLE_MAGIC = '# opengothic-hints'
WORLD_FILES = {'NEWWORLD': 'newworld.zen', 'OLDWORLD': 'oldworld.zen', 'ADDONWORLD': 'addonworld.zen'}
WORLD_LABELS = {'newworld.zen': 'Khorinis', 'oldworld.zen': 'Valley of Mines', 'addonworld.zen': 'Jharkendar'}
ANY_WORLD = '*'                 # world of targets without a fixed place (NPCs without a home, items only carried)
PROPOSE_MIN = 0.6               # auto-match confidence from which a target is proposed without an AI answer
NEAR_HOME = 5000                # world units: monster spawns this close to the speaker's home count as "here"
MAX_SPAWNS = 3                  # monster spawn keys per mention

# ============================================================================================ DAT parser
# Daedalus script binary (GOTHIC.DAT), the same layout as zenkit::DaedalusScript::load.

T_VOID, T_FLOAT, T_INT, T_STRING, T_CLASS, T_FUNC, T_PROTO, T_INST = range(8)
F_CONST, F_RETURN, F_MEMBER, F_EXTERNAL = 1, 2, 4, 8

OP_RSR, OP_BL, OP_BE, OP_PUSHI, OP_PUSHV, OP_PUSHVI, OP_B, OP_BZ, OP_GMOVI, OP_PUSHVV = 60, 61, 62, 64, 65, 67, 75, 76, 80, 245
OP_MOVI, OP_MOVS, OP_MOVSS, OP_MOVVF, OP_MOVF, OP_MOVVI = 9, 70, 71, 72, 73, 74
ARG4 = {OP_BL, OP_BE, OP_PUSHI, OP_PUSHV, OP_PUSHVI, OP_B, OP_BZ, OP_GMOVI}
MOVES = {OP_MOVI, OP_MOVS, OP_MOVSS, OP_MOVVF, OP_MOVF, OP_MOVVI}


class Sym:
    __slots__ = ('idx', 'name', 'type', 'flags', 'count', 'value', 'addr', 'parent')

    def __repr__(self):
        return 'Sym(%d, %r)' % (self.idx, self.name)


# ============================================================================================ output safety

def write_atomic(path, text, encoding='utf-8'):
    """Write the whole file to <path>.tmp, then rename it over <path>: a crash never leaves half a file."""
    tmp = path + '.tmp'
    with open(tmp, 'w', encoding=encoding, newline='\n') as f:
        f.write(text)
    os.replace(tmp, path)


def refuse_overwrite(outputs, inputs):
    """Exit if an output path is one of the inputs (same file or dir after resolving links)."""
    real_in = {}
    for p in inputs:
        if p:
            real_in[os.path.realpath(os.path.expanduser(p))] = p
    for o in outputs:
        if o and os.path.realpath(os.path.expanduser(o)) in real_in:
            sys.exit('gen-hints: refusing to write %s: it is the input %s' % (o, real_in[os.path.realpath(os.path.expanduser(o))]))


def parse_dat(data):
    """Parse GOTHIC.DAT bytes into (symbols, code)."""
    p = 1  # version byte
    n = struct.unpack_from('<I', data, p)[0]
    p += 4 + 4 * n  # count, sort table

    def u32():
        nonlocal p
        v = struct.unpack_from('<I', data, p)[0]
        p += 4
        return v

    def line():
        nonlocal p
        e = data.index(b'\n', p)
        s = data[p:e]
        p = e + 1
        return s.decode('cp1252', 'replace')

    syms = []
    for i in range(n):
        s = Sym()
        s.idx = i
        s.name = line() if u32() else ''
        u32()  # offset / return type
        props = u32()
        s.count = props & 0xFFF
        s.type = (props >> 12) & 0xF
        s.flags = (props >> 16) & 0x3F
        p += 20  # file, line, line count, char start, char count
        s.value = None
        s.addr = None
        if not (s.flags & F_MEMBER):
            if s.type == T_FLOAT:
                s.value = struct.unpack_from('<%df' % s.count, data, p)
                p += 4 * s.count
            elif s.type == T_INT:
                s.value = struct.unpack_from('<%di' % s.count, data, p)
                p += 4 * s.count
            elif s.type == T_STRING:
                s.value = [line() for _ in range(s.count)]
            elif s.type == T_CLASS:
                p += 4
            elif s.type in (T_FUNC, T_PROTO, T_INST):
                s.addr = struct.unpack_from('<i', data, p)[0]
                p += 4
        s.parent = struct.unpack_from('<i', data, p)[0]
        p += 4
        syms.append(s)
    size = u32()
    return syms, data[p:p + size]


class Script:
    """Symbols, code and per-function call lists of a parsed GOTHIC.DAT."""

    def __init__(self, data):
        self.syms, self.code = parse_dat(data)
        self.by_name = {}
        for s in self.syms:
            if s.name:
                self.by_name.setdefault(s.name.upper(), s)
        self.by_addr = {}
        for s in self.syms:
            if s.type in (T_FUNC, T_INST, T_PROTO) and s.addr is not None and s.addr >= 0 \
                    and not (s.flags & F_EXTERNAL) and (s.flags & F_CONST or s.type != T_FUNC):
                self.by_addr.setdefault(s.addr, s)
        addrs = sorted(self.by_addr)
        self.ranges = {}
        for i, a in enumerate(addrs):
            self.ranges[self.by_addr[a].idx] = (a, addrs[i + 1] if i + 1 < len(addrs) else len(self.code))

    def sym(self, i):
        return self.syms[i] if isinstance(i, int) and 0 <= i < len(self.syms) else None

    def name_of(self, i):
        s = self.sym(i)
        return s.name if s else None

    def root_class(self, s):
        for _ in range(10):
            if s is None:
                return None
            if s.type == T_CLASS:
                return s.name.upper()
            s = self.sym(s.parent)
        return None

    def walk(self, s):
        """Decode a function or instance body into a list of events, best effort:
        ('call', callee name upper, args) and ('mov', value, target). Arguments are the pushes since the last
        call or assignment: ('s', text) string constant, ('i', int) immediate (often a symbol index),
        ('v', name) variable or non-string constant."""
        rng = self.ranges.get(s.idx)
        if not rng:
            return []
        code, (pc, end) = self.code, rng
        stack, out = [], []
        while pc < end:
            op = code[pc]
            if op == OP_PUSHVV:
                arg = struct.unpack_from('<i', code, pc + 1)[0]
                pc += 6
            elif op in ARG4:
                arg = struct.unpack_from('<i', code, pc + 1)[0]
                pc += 5
            else:
                arg = None
                pc += 1
            if op == OP_PUSHI:
                stack.append(('i', arg))
            elif op in (OP_PUSHV, OP_PUSHVI, OP_PUSHVV):
                t = self.sym(arg)
                if t is not None and t.type == T_STRING and (t.flags & F_CONST) and t.value:
                    stack.append(('s', t.value[0]))
                else:
                    stack.append(('v', t.name if t else str(arg)))
            elif op in (OP_BL, OP_BE):
                callee = self.sym(arg) if op == OP_BE else self.by_addr.get(arg)
                out.append(('call', callee.name.upper() if callee else '?', stack[-6:]))
                stack = []
            elif op in MOVES:
                if len(stack) >= 2:
                    out.append(('mov', stack[-2], stack[-1]))
                stack = []
            elif op in (OP_B, OP_BZ, OP_RSR):
                stack = []
        return out


def instance_fields(script, s):
    """Assignments of an instance or prototype body: member name (upper) -> first assigned value."""
    d = {}
    for ev in script.walk(s):
        if ev[0] != 'mov':
            continue
        val, tgt = ev[1], ev[2]
        if tgt[0] != 'v':
            continue
        member = str(tgt[1]).split('.')[-1].upper()
        if val[0] == 'i' and member in ('NPC', 'INFORMATION', 'CONDITION', 'DAILY_ROUTINE'):
            d.setdefault(member, script.name_of(val[1]) or val[1])
        elif val[0] == 'v' and member in ('NPC', 'INFORMATION', 'CONDITION', 'DAILY_ROUTINE'):
            d.setdefault(member, val[1])
        else:
            d.setdefault(member, val[1])
    return d


# ============================================================================================ archives

def vdf_entries(path):
    """Files of a VDF archive (Gothic's virtual file system): {NAME upper: (offset, size)}."""
    out = {}
    with open(path, 'rb') as f:
        head = f.read(296)
        if len(head) < 296 or not head[256:272].startswith(b'PSVDSC_V2.00'):
            return out
        count, _files, _ts, _size, root, entry_size = struct.unpack_from('<6I', head, 272)
        f.seek(root)
        cat = f.read(count * entry_size)
    for i in range(count):
        e = cat[i * entry_size:(i + 1) * entry_size]
        if len(e) < 80:
            break
        name = e[:64].rstrip(b' \0').decode('cp1252').upper()
        off, size, typ = struct.unpack_from('<3I', e, 64)
        if not typ & 0x80000000:
            out.setdefault(name, (off, size))
    return out


def vdf_read(path, off, size):
    with open(path, 'rb') as f:
        f.seek(off)
        return f.read(size)


def find_game_file(gamedata, rel, name):
    """Bytes and source of a game file: <gamedata>/_work/Data/<rel> first, then the Data/*.vdf archives."""
    p = os.path.join(gamedata, '_work', 'Data', rel)
    if os.path.isfile(p):
        with open(p, 'rb') as f:
            return f.read(), p
    # case-insensitive lookup in _work (Windows installs differ in case)
    cur = os.path.join(gamedata, '_work', 'Data')
    for part in rel.split('/'):
        if not os.path.isdir(cur):
            cur = None
            break
        hit = [x for x in os.listdir(cur) if x.upper() == part.upper()]
        cur = os.path.join(cur, hit[0]) if hit else None
        if cur is None:
            break
    if cur and os.path.isfile(cur):
        with open(cur, 'rb') as f:
            return f.read(), cur
    for vdf in sorted(glob.glob(os.path.join(gamedata, 'Data', '*.vdf')) + glob.glob(os.path.join(gamedata, 'Data', '*.VDF'))):
        e = vdf_entries(vdf).get(name.upper())
        if e:
            return vdf_read(vdf, *e), '%s:%s' % (vdf, name)
    return None, None


def parse_ou_lsc(text):
    """Output units of Ou.lsc (zCCSLib, ASCII archive): {BLOCK NAME upper: text}."""
    ou = {}
    cur = None
    for ln in text.splitlines():
        ln = ln.strip()
        if ln.startswith('blockName=string:'):
            cur = ln[17:].upper()
        elif ln.startswith('text=string:') and cur:
            ou.setdefault(cur, ln[12:])
            cur = None
    return ou


# ============================================================================================ zones, dumps

def c_string(src):
    """Value of a C string literal sequence such as "Gro\\xC3\\x9F" "er See" (UTF-8 bytes)."""
    out = bytearray()
    for lit in re.findall(r'"((?:[^"\\]|\\.)*)"', src):
        i = 0
        while i < len(lit):
            c = lit[i]
            if c == '\\':
                n = lit[i + 1]
                if n == 'x':
                    m = re.match(r'[0-9A-Fa-f]{1,2}', lit[i + 2:])
                    out.append(int(m.group(0), 16))
                    i += 2 + len(m.group(0))
                    continue
                out += {'n': b'\n', 't': b'\t'}.get(n, n.encode())
                i += 2
                continue
            out += c.encode('utf-8')
            i += 1
    return out.decode('utf-8')


STR = r'((?:"(?:[^"\\]|\\.)*"\s*)+)'
NUM = r'(-?[\d.]+)f'


def slug(s):
    s = s.lower().replace("'", '')
    return re.sub(r'[^a-z0-9]+', '_', s).strip('_')


def parse_zones(src):
    """Zones of mapzonedata.cpp: list of dicts world, id, de, en, label (x, z), poly [(x, z)], places."""
    polys = {}
    for m in re.finditer(r'constexpr MapZones::Point (\w+)\[\] = \{(.*?)\};', src, re.S):
        polys[m.group(1)] = [(float(a), float(b)) for a, b in re.findall(r'\{' + NUM + r', ' + NUM + r'\}', m.group(2))]
    places = {}
    for m in re.finditer(r'constexpr MapZones::Place (\w+)\[\] = \{(.*?)\n\};', src, re.S):
        lst = []
        for pm in re.finditer(r'\{' + STR + r', ' + STR + r', \{' + NUM + r', ' + NUM + r'\}\}', m.group(2)):
            lst.append((c_string(pm.group(1)), c_string(pm.group(2)), float(pm.group(3)), float(pm.group(4))))
        places[m.group(1)] = lst
    zones = []
    for m in re.finditer(r'\{"(\w+\.zen)", "(\w+)", ' + STR + r', ' + STR + r',\s*\{' + NUM + r', ' + NUM +
                         r'\}, (\w+), (\w+|std::span<const MapZones::Place>\(\))\}', src):
        world, zid = m.group(1), m.group(2)
        z = dict(world=world, id=zid, de=c_string(m.group(3)), en=c_string(m.group(4)),
                 label=(float(m.group(5)), float(m.group(6))), poly=polys.get(m.group(7), []), places=[])
        used = set()
        for de, en, x, zz in places.get(m.group(8), []):
            k = slug(en) or slug(de)
            while k in used:
                k += '_'
            used.add(k)
            z['places'].append(dict(key=k, de=de, en=en, x=x, z=zz))
        zones.append(z)
    return zones


def poly_area(p):
    return abs(0.5 * sum(p[i][0] * p[(i + 1) % len(p)][1] - p[(i + 1) % len(p)][0] * p[i][1] for i in range(len(p))))


def point_in_poly(p, x, z):
    # even-odd rule, the same as MapZones::contains()
    inside = False
    j = len(p) - 1
    for i in range(len(p)):
        xi, zi = p[i]
        xj, zj = p[j]
        if (zi > z) != (zj > z) and x < (xj - xi) * (z - zi) / (zj - zi) + xi:
            inside = not inside
        j = i
    return inside


class ZoneIndex:
    def __init__(self, zones):
        self.zones = zones
        self.by_world = collections.defaultdict(list)
        for z in sorted(zones, key=lambda z: poly_area(z['poly']) if z['poly'] else 1e30):
            if z['poly']:
                self.by_world[z['world']].append(z)

    def zone_at(self, world, x, z):
        """Id of the smallest zone of the world that contains (x, z), like the map's hover; None outside all."""
        for zz in self.by_world.get(world, ()):
            if point_in_poly(zz['poly'], x, z):
                return zz['id']
        return None


def read_dumps(d):
    """Way nets and vobs of the dump-world TSVs: (points, items). points: {world: {NAME upper: (x, z)}} for
    waypoints and named freepoints (zCVobSpot); items: {world: {INSTANCE upper: [(x, z), ...]}} for item vobs."""
    points, items = {}, {}
    if not d or not os.path.isdir(d):
        return points, items
    for base, world in WORLD_FILES.items():
        p = os.path.join(d, base + '.tsv')
        if not os.path.exists(p):
            continue
        pts, its = {}, collections.defaultdict(list)
        with open(p, encoding='latin-1') as f:
            for line in f:
                c = line.rstrip('\n').split('\t')
                if c[0] == 'W' and len(c) >= 5:
                    pts.setdefault(c[1].upper(), (float(c[2]), float(c[4])))
                elif c[0] == 'V' and len(c) >= 7 and c[2]:
                    if c[1] == '11':      # zCVobSpot: freepoints (FP_...)
                        pts.setdefault(c[2].upper(), (float(c[4]), float(c[6])))
                    elif c[1] == '2':     # oCItem: the vob name is the item instance
                        its[c[2].upper()].append((float(c[4]), float(c[6])))
        points[world], items[world] = pts, dict(its)
    return points, items


# ============================================================================================ extraction

HUMAN_GUILDS = {'GIL_NONE', 'GIL_HUMAN', 'GIL_PAL', 'GIL_MIL', 'GIL_VLK', 'GIL_KDF', 'GIL_NOV', 'GIL_DJG', 'GIL_SLD',
                'GIL_BAU', 'GIL_BDT', 'GIL_STRF', 'GIL_DMT', 'GIL_OUT', 'GIL_PIR', 'GIL_KDW', 'GIL_EMPTY_D',
                'GIL_PUBLIC', 'GIL_SEPERATOR_HUM'}
# Generic display names that never identify one NPC (English and German), like T17's stop list.
GENERIC_NAMES = {
    'farmer', 'citizen', 'militia', 'bandit', 'mercenary', 'paladin', 'novice', 'guard', 'pirate', 'fisherman',
    'hunter', 'stranger', 'worker', 'beggar', 'prisoner', 'magician', 'mage', 'servant', 'cook', 'dragon hunter',
    'digger', 'slave', 'peasant', 'guest', 'apprentice', 'knight', 'warrior', 'thief', 'smuggler', 'fire mage',
    'water mage', 'black mage', 'shopkeeper', 'trader', 'merchant', 'woman', 'man', 'girl', 'boy', 'lady',
    'bauer', 'bürger', 'miliz', 'söldner', 'novize', 'wache', 'pirat', 'fischer', 'jäger', 'fremder', 'arbeiter',
    'bettler', 'gefangener', 'magier', 'diener', 'koch', 'drachenjäger', 'buddler', 'sklave', 'gast', 'lehrling',
    'ritter', 'krieger', 'dieb', 'schmuggler', 'feuermagier', 'wassermagier', 'händler', 'frau', 'mann',
}
# Place nouns of the game -> (world, zone id); keys of the zone table only. "?" = generic, no target.
PLACE_ALIASES = [
    ('lighthouse', 'newworld.zen', 'lighthouse'), ('monastery', 'newworld.zen', 'monastery'),
    ('harbor', 'newworld.zen', 'city_harbour'), ('harbour', 'newworld.zen', 'city_harbour'),
    ('harbor district', 'newworld.zen', 'city_harbour'), ('marketplace', 'newworld.zen', 'city_market'),
    ('market', 'newworld.zen', 'city_market'), ('barracks', 'newworld.zen', 'city_barracks'),
    ('upper quarter', 'newworld.zen', 'city_upper'), ('lower part of town', 'newworld.zen', 'city_lower'),
    ('lower town', 'newworld.zen', 'city_lower'), ('temple square', 'newworld.zen', 'city_temple'),
    ('tavern', 'newworld.zen', 'tavern'), ('big farm', 'newworld.zen', 'onar'), ("onar's farm", 'newworld.zen', 'onar'),
    ('pass', 'newworld.zen', 'pass'), ('valley of mines', 'newworld.zen', 'pass'), ('graveyard', 'newworld.zen', 'graveyard'),
    ('crypt', 'newworld.zen', 'graveyard'), ('cemetery', 'newworld.zen', 'graveyard'), ('great lake', 'newworld.zen', 'lake'),
    ('troll canyon', 'newworld.zen', 'troll_canyon'), ('excavation', 'newworld.zen', 'excavation'),
    ('stone circle', 'newworld.zen', 'monastery_woods'), ("xardas' tower", 'newworld.zen', 'xardas'),
    ('ship', 'newworld.zen', 'paladin_ship'), ('castle', 'oldworld.zen', 'castle'), ('orc palisade', 'oldworld.zen', 'orc_palisade'),
    ('swamp', 'addonworld.zen', 'swamp'), ('swamp', 'oldworld.zen', 'swamp'), ('pirate camp', 'addonworld.zen', 'pirates'),
    ("pirates' camp", 'addonworld.zen', 'pirates'), ('bandit camp', 'addonworld.zen', 'bandit_camp'),
    ('canyon', 'addonworld.zen', 'canyon'), ('gold mine', 'addonworld.zen', 'gold_mine'),
    ('leuchtturm', 'newworld.zen', 'lighthouse'), ('kloster', 'newworld.zen', 'monastery'), ('hafen', 'newworld.zen', 'city_harbour'),
    ('marktplatz', 'newworld.zen', 'city_market'), ('kaserne', 'newworld.zen', 'city_barracks'), ('taverne', 'newworld.zen', 'tavern'),
    ('friedhof', 'newworld.zen', 'graveyard'), ('burg', 'oldworld.zen', 'castle'), ('sumpf', 'addonworld.zen', 'swamp'),
    ('sumpf', 'oldworld.zen', 'swamp'), ('minental', 'newworld.zen', 'pass'),
]
GENERIC_PLACES = ['forest', 'woods', 'cave', 'mine', 'tower', 'farm', 'camp', 'city', 'town', 'temple', 'river', 'lake',
                  'mountain', 'mountains', 'ruins', 'bridge', 'hut', 'house', 'beach', 'coast', 'island', 'valley',
                  'gorge', 'wald', 'höhle', 'mine', 'turm', 'hof', 'lager', 'stadt', 'tempel', 'fluss', 'see', 'berg',
                  'ruine', 'brücke', 'hütte', 'haus', 'strand', 'küste', 'insel', 'tal', 'schlucht']

STRONG = re.compile(
    r"\b(near|nearby|close to|next to|behind|beyond|outside|(north|south|east|west)(ern)?( of)?|lives?|"
    r"hid(e|es|ing|den)|(been )?seen|you('ll| will) find|can be found|located|lies|way to|path to|road to|"
    r"entrance|over (at|by)|up (at|on|in)|down (at|by|in)|camp(ed|ing)?|"
    r"in der n[äa]he|hinter|jenseits|au[ßs]erhalb|(n[öo]rdlich|s[üu]dlich|[öo]stlich|westlich)|lebt|versteckt|"
    r"gesehen|findest du|zu finden|liegt|weg zu|eingang)\b", re.I)
WEAK = re.compile(r"\b(at|in|on|to|from|by|around|beim|bei|im|am|auf|zum|zur) (the|his|her|\w+'s|dem|der|den)\b", re.I)
WHERE = re.compile(r"\b(where|whereabouts|wo|wohin|woher)\b", re.I)


def wp_world(points, wp, prefer=None):
    """World of a waypoint or freepoint name, preferring `prefer` if it exists in several."""
    hits = [w for w, pts in points.items() if wp in pts]
    if not hits:
        return None
    return prefer if prefer in hits else hits[0]


def function_world_hint(fn):
    f = fn.upper()
    if 'ADDON' in f or 'ADW' in f:
        return 'addonworld.zen'
    if 'OLDWORLD' in f or '_OW' in f or 'OW_' in f:
        return 'oldworld.zen'
    if 'NEWWORLD' in f or '_NW' in f or 'NW_' in f:
        return 'newworld.zen'
    return None


def fnv1a32(text):
    h = 0x811C9DC5
    for b in text.encode('cp1252', 'replace'):
        h = ((h ^ b) * 0x01000193) & 0xFFFFFFFF
    return h


def log_hint_id(entry):
    """Hint id of a quest log entry: LOG_ + FNV-1a 32 of the entry's cp1252 bytes (docs/tech/hints.md)."""
    return 'LOG_%08X' % fnv1a32(entry)


def extract_script(script, ou):
    """Everything the matcher needs from the script: lines, logs, infos, choices, NPCs, items, spawns, routines."""
    S = script
    infos, npcs, items = {}, {}, {}
    for s in S.syms:
        if s.type not in (T_INST, T_PROTO) or s.idx not in S.ranges:
            continue
        rc = S.root_class(s)
        if rc not in ('C_INFO', 'C_NPC', 'C_ITEM'):
            continue
        d = instance_fields(S, s)
        d['_PARENT'] = S.name_of(s.parent)
        d['_PROTO'] = s.type == T_PROTO
        {'C_INFO': infos, 'C_NPC': npcs, 'C_ITEM': items}[rc][s.name.upper()] = d

    def npc_full(k):
        v = npcs.get(k, {})
        p = (v.get('_PARENT') or '').upper()
        r = dict(npcs.get(p, {})) if p in npcs else {}
        r.update({kk: vv for kk, vv in v.items() if vv is not None})
        return r

    info_by_fn = {}
    for name, d in infos.items():
        fn = d.get('INFORMATION')
        if isinstance(fn, str):
            info_by_fn[fn.upper()] = name

    lines, logs, choices, routines, inserts, item_inserts = [], [], [], collections.defaultdict(list), [], []
    for s in S.syms:
        if s.type != T_FUNC or s.idx not in S.ranges:
            continue
        fn = s.name.upper()
        k = 0
        for ev in S.walk(s):
            if ev[0] != 'call':
                continue
            callee, args = ev[1], ev[2]
            strs = [a for a in args if a[0] == 's']
            if callee == 'AI_OUTPUT' and strs and len(args) >= 3:
                who = str(args[-3][1]).upper()
                lines.append(dict(fn=fn, idx=k, ou=strs[-1][1].upper(), who=who))
                k += 1
            elif callee in ('B_LOGENTRY', 'LOG_ADDENTRY') and len(strs) >= 1 and args and args[-1][0] == 's':
                topic = strs[-2][1] if len(strs) >= 2 else ''
                logs.append(dict(fn=fn, idx=k, topic=topic, text=args[-1][1]))
                k += 1
            elif callee == 'INFO_ADDCHOICE' and len(args) >= 3 and args[-2][0] == 's':
                info = S.name_of(args[-3][1]) if args[-3][0] == 'i' else args[-3][1]
                tgt = S.name_of(args[-1][1]) if args[-1][0] == 'i' else None
                if tgt:
                    choices.append(dict(fn=fn, info=str(info).upper(), text=args[-2][1], target=tgt.upper()))
            elif callee.startswith('TA_') and strs:
                routines[fn].append(strs[-1][1].upper())
            elif callee == 'WLD_INSERTNPC' and strs and len(args) >= 2 and args[-2][0] == 'i':
                inst = S.name_of(args[-2][1])
                if inst:
                    inserts.append(dict(fn=fn, inst=inst.upper(), wp=strs[-1][1].upper()))
            elif callee == 'WLD_INSERTITEM' and strs and len(args) >= 2 and args[-2][0] == 'i':
                inst = S.name_of(args[-2][1])
                if inst:
                    item_inserts.append(dict(fn=fn, inst=inst.upper(), wp=strs[-1][1].upper()))

    npc_out = {}
    for k in npcs:
        if npcs[k].get('_PROTO'):
            continue
        f = npc_full(k)
        name = f.get('NAME')
        npc_out[k] = dict(name=name if isinstance(name, str) else '', guild=str(f.get('GUILD') or ''),
                          routine=str(f.get('DAILY_ROUTINE') or '').upper())
    item_out = {}
    for k, v in items.items():
        if v.get('_PROTO'):
            continue
        name = v.get('NAME')
        item_out[k] = dict(name=name if isinstance(name, str) else '', mission=k.endswith('_MIS'))
    info_out = {}
    for k, d in infos.items():
        desc = d.get('DESCRIPTION')
        info_out[k] = dict(npc=str(d.get('NPC') or '').upper(), fn=str(d.get('INFORMATION') or '').upper(),
                           description=desc if isinstance(desc, str) else '',
                           important=bool(d.get('IMPORTANT') not in (None, 0, 'FALSE')),
                           permanent=bool(d.get('PERMANENT') not in (None, 0, 'FALSE')))
    return dict(lines=lines, logs=logs, choices=choices, routines=dict(routines), inserts=inserts,
                item_inserts=item_inserts, infos=info_out, info_by_fn=info_by_fn, npcs=npc_out, items=item_out)


def build_lookup(ex, zones, points, item_vobs):
    """Target lookup tables (ids, names, worlds, zones) from the extraction, zone table and dumps."""
    zi = ZoneIndex(zones)

    def locate(wp, prefer=None):
        w = wp_world(points, wp, prefer)
        if not w:
            return None
        x, z = points[w][wp]
        return dict(world=w, x=round(x), z=round(z), zone=zi.zone_at(w, x, z))

    # NPCs: home = most frequent routine waypoint, else the spawn waypoint
    spawn_of = collections.defaultdict(list)
    for ins in ex['inserts']:
        spawn_of[ins['inst']].append(ins)
    npcs, monsters = {}, {}
    for k, v in ex['npcs'].items():
        human = v['guild'].upper() in HUMAN_GUILDS
        if human:
            home = None
            wps = ex['routines'].get(v['routine'], [])
            for wp, _n in collections.Counter(wps).most_common():
                loc = locate(wp)
                if loc:
                    home = dict(wp=wp, **loc)
                    break
            if home is None:
                for ins in spawn_of.get(k, []):
                    loc = locate(ins['wp'], function_world_hint(ins['fn']))
                    if loc:
                        home = dict(wp=ins['wp'], **loc)
                        break
            npcs[k] = dict(name=v['name'], guild=v['guild'], home=home)
        elif v['name']:
            monsters[k] = dict(name=v['name'], guild=v['guild'])

    spawns = {}
    for ins in ex['inserts']:
        if ins['inst'] not in monsters:
            continue
        key = 'monster:%s@%s' % (ins['inst'], ins['wp'])
        if key in spawns:
            spawns[key]['count'] += 1
            continue
        loc = locate(ins['wp'], function_world_hint(ins['fn']))
        if loc:
            spawns[key] = dict(inst=ins['inst'], wp=ins['wp'], count=1, **loc)

    items = {}
    placed = collections.defaultdict(list)
    for w, its in item_vobs.items():
        for inst, pos in its.items():
            for x, z in pos:
                placed[inst].append(dict(world=w, x=round(x), z=round(z), zone=zi.zone_at(w, x, z)))
    for ins in ex['item_inserts']:
        loc = locate(ins['wp'], function_world_hint(ins['fn']))
        if loc:
            placed[ins['inst']].append(dict(wp=ins['wp'], **loc))
    for k, v in ex['items'].items():
        if not v['name']:
            continue
        pl = placed.get(k, [])
        items[k] = dict(name=v['name'], mission=v['mission'], placed=len(pl), at=pl[:5])

    waypoints = {}
    for w, pts in points.items():
        waypoints[w] = {wp: [round(x), round(z), zi.zone_at(w, x, z)] for wp, (x, z) in pts.items()}

    zone_out = [dict(world=z['world'], id=z['id'], de=z['de'], en=z['en'], label=[round(z['label'][0]), round(z['label'][1])],
                     places=[dict(key=p['key'], de=p['de'], en=p['en'], x=round(p['x']), z=round(p['z'])) for p in z['places']])
                for z in zones]
    return dict(zones=zone_out, npcs=npcs, monsters=monsters, spawns=spawns, items=items, waypoints=waypoints)


def target_index(lookup):
    """All valid target keys: {(world, key): readable label}; world is ANY_WORLD for targets without a fixed place."""
    idx = {}
    zname = {}
    for z in lookup['zones']:
        zname[(z['world'], z['id'])] = z['en']
    for z in lookup['zones']:
        wl = WORLD_LABELS.get(z['world'], z['world'])
        idx[(z['world'], 'zone:' + z['id'])] = 'Zone: %s (%s), %s' % (z['en'], z['de'], wl)
        for p in z['places']:
            idx[(z['world'], 'place:%s/%s' % (z['id'], p['key']))] = 'Place: %s (%s) in %s, %s' % (p['en'], p['de'], z['en'], wl)
    for k, v in lookup['npcs'].items():
        h = v.get('home')
        where = ''
        if h:
            where = ', home %s' % (zname.get((h['world'], h['zone']), h['wp']) if h['zone'] else h['wp'])
        idx[(h['world'] if h else ANY_WORLD, 'npc:' + k)] = 'NPC: %s (%s)%s' % (v['name'] or '?', k, where)
    for key, s in lookup['spawns'].items():
        zn = zname.get((s['world'], s['zone']), 'no zone')
        name = lookup['monsters'].get(s['inst'], {}).get('name', s['inst'])
        idx[(s['world'], key)] = 'Monsters: %s%s at %s (%s)' % (name, ' x%d' % s['count'] if s['count'] > 1 else '', s['wp'], zn)
    for k, v in lookup['items'].items():
        worlds = sorted({a['world'] for a in v['at']}) or [ANY_WORLD]
        for w in worlds:
            idx[(w, 'item:' + k)] = 'Item: %s (%s)%s' % (v['name'], k, ', placed %d' % v['placed'] if v['placed'] else '')
    for w, pts in lookup['waypoints'].items():
        for wp, (_x, _z, zone) in pts.items():
            idx[(w, 'wp:' + wp)] = 'Point: %s (%s)' % (wp, zname.get((w, zone), 'no zone'))
    return idx


class Matcher:
    """Vocabulary matching of a line against the lookup: mentions and target keys with confidence."""

    def __init__(self, lookup):
        self.lookup = lookup
        self.vocab = collections.defaultdict(list)   # term -> [(kind, payload)]
        zkeys = {(z['world'], z['id']) for z in lookup['zones']}

        def add(term, kind, payload):
            t = term.lower().strip()
            if len(t) >= 4 and (kind, payload) not in self.vocab[t]:
                self.vocab[t].append((kind, payload))

        for z in lookup['zones']:
            for name in (z['en'], z['de'], re.sub(r'^the ', '', z['en'].lower())):
                add(name, 'zone', (z['world'], 'zone:' + z['id']))
            for p in z['places']:
                for name in (p['en'], p['de']):
                    add(name, 'place', (z['world'], 'place:%s/%s' % (z['id'], p['key'])))
        for term, w, zid in PLACE_ALIASES:
            if (w, zid) in zkeys:
                add(term, 'zone', (w, 'zone:' + zid))
        for term in GENERIC_PLACES:
            if term not in self.vocab:
                add(term, 'generic', None)
        names = collections.defaultdict(list)
        for k, v in lookup['npcs'].items():
            if v['name'] and not v['name'].startswith('NAME_'):
                names[v['name']].append(k)
        for n, ks in names.items():
            if len(ks) == 1 and n.lower() not in GENERIC_NAMES:
                h = lookup['npcs'][ks[0]].get('home')
                add(n, 'npc', (h['world'] if h else ANY_WORLD, 'npc:' + ks[0]))
        self.monster_groups = collections.defaultdict(set)
        for k, v in lookup['monsters'].items():
            base = v['name'].lower().split(' - ')[0].strip()
            if not base or base.startswith('name_'):
                continue
            self.monster_groups[base].add(k)
        for base in self.monster_groups:
            add(base, 'monster', base)
            add(base + 's', 'monster', base)
            if base.endswith('f'):
                add(base[:-1] + 'ves', 'monster', base)
            if base.endswith('y'):
                add(base[:-1] + 'ies', 'monster', base)
        item_names = collections.Counter(v['name'].lower() for v in lookup['items'].values())
        for k, v in lookup['items'].items():
            if v['mission'] and item_names[v['name'].lower()] == 1:
                w = v['at'][0]['world'] if v['at'] else ANY_WORLD
                add(v['name'], 'item', (w, 'item:' + k))
        self.spawns_by_inst = collections.defaultdict(list)
        for key, s in lookup['spawns'].items():
            self.spawns_by_inst[s['inst']].append((key, s))
        terms = sorted(self.vocab, key=len, reverse=True)
        self.term_re = re.compile(r"(?<![\w'])(" + '|'.join(re.escape(t) for t in terms) + r")(?![\w'])", re.I) if terms else None

    def match(self, text, speaker_home=None, where_answer=False):
        """-> (cues dict, mentions list, targets list). targets: {key, world, confidence, why}."""
        strong = bool(STRONG.search(text))
        weak = bool(WEAK.search(text))
        cues = dict(strong=strong, weak=weak, where=where_answer)
        mentions = []
        if self.term_re is None:
            return cues, mentions, []
        for m in self.term_re.finditer(text):
            t = m.group(1).lower()
            for kind, payload in self.vocab.get(t, []):
                mentions.append(dict(term=t, kind=kind, payload=payload))
        home_world = speaker_home['world'] if speaker_home else None
        base = 0.8 if strong else 0.7 if where_answer else 0.6 if weak else 0.4
        found = {}

        def put(key, world, conf, why):
            conf = round(max(0.05, min(0.95, conf)), 2)
            if key not in found or found[key]['confidence'] < conf:
                found[key] = dict(key=key, world=world, confidence=conf, why=why)

        zone_hits = []  # (world, zone id) mentioned
        by_term = collections.defaultdict(list)
        for mm in mentions:
            by_term[mm['term']].append(mm)
        for term, mms in by_term.items():
            locs = [mm for mm in mms if mm['kind'] in ('zone', 'place', 'npc', 'item')]
            worlds = {mm['payload'][0] for mm in locs}
            ambiguous = len(locs) > 1
            for mm in locs:
                w, key = mm['payload']
                conf = base - (0.2 if mm['kind'] == 'npc' else 0.3 if mm['kind'] == 'item' else 0.0)
                if mm['kind'] in ('zone', 'place') and not re.search(r"[ ']", term):
                    conf -= 0.2  # a single word such as "valley" or "castle" is often just a noun
                if home_world and w and w != ANY_WORLD and w != home_world:
                    conf -= 0.4 if (home_world in worlds) else 0.2
                elif ambiguous and len(worlds) > 1 and not (home_world and w == home_world):
                    conf -= 0.3
                put(key, w, conf, mm['kind'])
                if mm['kind'] in ('zone', 'place'):
                    zone_hits.append((w, key.split(':', 1)[1].split('/')[0]))
        for term, mms in by_term.items():
            for mm in mms:
                if mm['kind'] != 'monster':
                    continue
                insts = self.monster_groups.get(mm['payload'], set())
                cands = []
                for inst in insts:
                    for key, s in self.spawns_by_inst.get(inst, []):
                        if zone_hits:
                            if (s['world'], s['zone']) in zone_hits:
                                cands.append((0, key, s))
                        elif speaker_home and s['world'] == speaker_home['world']:
                            d = math.hypot(s['x'] - speaker_home['x'], s['z'] - speaker_home['z'])
                            if d <= NEAR_HOME:
                                cands.append((d, key, s))
                cands.sort(key=lambda c: (c[0], c[1]))
                for d, key, s in cands[:MAX_SPAWNS]:
                    put(key, s['world'], base - (0.25 if zone_hits else 0.35), 'monster in zone' if zone_hits else 'monster near speaker')
        return cues, [dict(term=m['term'], kind=m['kind'], key=m['payload'][1] if isinstance(m['payload'], tuple) else None)
                      for m in mentions], sorted(found.values(), key=lambda t: (-t['confidence'], t['key']))


def make_candidates(ex, ou, lookup):
    """Candidate hints: NPC dialog lines and quest log entries with a place cue or term."""
    matcher = Matcher(lookup)
    infos, info_by_fn = ex['infos'], ex['info_by_fn']
    choice_of = {}  # choice target fn -> (adding fn, info, choice text)
    for c in ex['choices']:
        choice_of.setdefault(c['target'], c)

    def context(fn):
        """(kind, info instance, title) of a function: info function, choice function or other."""
        if fn in info_by_fn:
            i = info_by_fn[fn]
            return 'info', i, infos[i]['description']
        if fn in choice_of:
            c = choice_of[fn]
            return 'choice', c['info'], c['text']
        return 'other', '', ''

    def speaker_of(fn, info, who):
        if who in ('SELF',) or who.startswith('SELF'):
            return infos.get(info, {}).get('npc', '')
        if who in ('OTHER', 'HERO', 'PC_HERO'):
            return 'HERO'
        return who if who in lookup['npcs'] else infos.get(info, {}).get('npc', '')

    by_fn = collections.defaultdict(list)
    for ln in ex['lines']:
        by_fn[ln['fn']].append(('line', ln))
    for lg in ex['logs']:
        by_fn[lg['fn']].append(('log', lg))
    for fn in by_fn:
        by_fn[fn].sort(key=lambda e: e[1]['idx'])

    out, seen = [], set()
    stats = collections.Counter()
    for fn, events in sorted(by_fn.items()):
        kind, info, title = context(fn)
        last_hero = ''
        fn_logs = [e[1]['text'] for e in events if e[0] == 'log']
        for ev, d in events:
            if ev == 'line':
                text = ou.get(d['ou'], '')
                spk = speaker_of(fn, info, d['who'])
                if spk == 'HERO':
                    last_hero = text
                    continue
                stats['npc lines'] += 1
                if not text or d['ou'] in seen:
                    continue
                question = last_hero or title
                where = bool(WHERE.search(title or '') or WHERE.search(last_hero or ''))
                hid, source, topic = d['ou'], 'dialog', ''
            else:
                text = d['text']
                spk = infos.get(info, {}).get('npc', '') if info else ''
                hid, source, topic = log_hint_id(text), 'log', d['topic']
                stats['log entries'] += 1
                if hid in seen:
                    continue
                question, where = title, False
            home = lookup['npcs'].get(spk, {}).get('home') if spk else None
            cues, mentions, targets = matcher.match(text, home, where)
            if source == 'dialog':
                take = (mentions and (cues['strong'] or cues['weak'])) or where
                tier = 'A' if mentions and cues['strong'] else 'where' if where else 'B'
            else:
                # quest logs name NPCs all the time; a name alone is no place hint
                take = any(m['kind'] in ('zone', 'place') for m in mentions) or (cues['strong'] and bool(mentions))
                tier = 'log'
            if not take:
                continue
            seen.add(hid)
            stats['candidates ' + source] += 1
            if targets:
                stats['auto-matched ' + source] += 1
            out.append(dict(id=hid, source=source, tier=tier, function=fn, context=kind, info=info, speaker=spk,
                            speaker_name=lookup['npcs'].get(spk, {}).get('name', '') if spk else '',
                            speaker_home=home, title=title, question=question, text=text, topic=topic,
                            info_logs=[t for t in fn_logs if t != text][:3] if source == 'dialog' else [],
                            cues=cues, mentions=mentions, targets=targets))
    return out, stats


def cmd_extract(a):
    gd = os.path.expanduser(a.gamedata)
    out = os.path.expanduser(a.out)
    dumps = os.path.expanduser(a.dumps) if a.dumps else os.path.join(out, 'dumps')
    path = os.path.join(out, 'hint-candidates.json')
    zones_path = a.zones or os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'common', 'game', 'mapzonedata.cpp')
    refuse_overwrite([out, path], [a.gamedata, a.dumps, zones_path, a.gothic_dat, a.ou])
    dat, dat_src = (open(a.gothic_dat, 'rb').read(), a.gothic_dat) if a.gothic_dat else \
        find_game_file(gd, 'Scripts/_compiled/GOTHIC.DAT', 'GOTHIC.DAT')
    if dat is None:
        sys.exit('gen-hints: GOTHIC.DAT not found under %s (_work/Data/Scripts/_compiled or Data/*.vdf); pass --gothic-dat' % gd)
    lsc, ou_src = (open(a.ou, 'rb').read(), a.ou) if a.ou else \
        find_game_file(gd, 'Scripts/content/CUTSCENE/OU.LSC', 'OU.LSC')
    if lsc is None:
        sys.exit('gen-hints: Ou.lsc not found under %s; pass --ou (the binary ou.bin is not supported yet)' % gd)
    with open(zones_path, encoding='utf-8') as f:
        zones = parse_zones(f.read())
    points, item_vobs = read_dumps(dumps)
    if not points:
        print('gen-hints: warning: no world dumps in %s; waypoints, homes, spawns and item places stay unknown' % dumps)

    sha = hashlib.sha256(dat).hexdigest()
    script = Script(dat)
    ou = parse_ou_lsc(lsc.decode('cp1252', 'replace'))
    ex = extract_script(script, ou)
    lookup = build_lookup(ex, zones, points, item_vobs)
    cands, stats = make_candidates(ex, ou, lookup)
    os.makedirs(out, exist_ok=True)
    doc = dict(schema=SCHEMA, kind='hint-candidates', gothic_dat_sha256=sha, gothic_dat=dat_src, ou=ou_src,
               note='LOCAL ONLY: contains game text. Never commit, attach or publish this file (D111 #10).',
               candidates=cands, lookup=lookup)
    write_atomic(path, json.dumps(doc, ensure_ascii=False, separators=(',', ':')))
    print('gen-hints: GOTHIC.DAT sha256 %s (%d symbols), %d output units' % (sha, len(script.syms), len(ou)))
    print('gen-hints: %d dialog lines (%d NPC), %d log entries, %d infos, %d choices' % (
        len(ex['lines']), stats['npc lines'], len(ex['logs']), len(ex['infos']), len(ex['choices'])))
    print('gen-hints: lookup: %d zones, %d places, %d NPCs (%d with home), %d monster spawns, %d items, %d points' % (
        len(lookup['zones']), sum(len(z['places']) for z in lookup['zones']), len(lookup['npcs']),
        sum(1 for v in lookup['npcs'].values() if v['home']), len(lookup['spawns']), len(lookup['items']),
        sum(len(v) for v in lookup['waypoints'].values())))
    tiers = collections.Counter(c['tier'] for c in cands)
    print('gen-hints: %d candidates (%d dialog, %d log; tiers %s), %d auto-matched (%d dialog, %d log)' % (
        len(cands), stats['candidates dialog'], stats['candidates log'], dict(sorted(tiers.items())),
        stats['auto-matched dialog'] + stats['auto-matched log'], stats['auto-matched dialog'], stats['auto-matched log']))
    print('gen-hints: wrote %s (local only, contains game text)' % path)


# ============================================================================================ AI batches

AI_PROMPT = """You classify dialog hints for a Gothic II mod. Each line of a batch file is one candidate: a
dialog line an NPC speaks (source "dialog") or a quest log entry (source "log"), with its context and a
list of candidate target keys.

A candidate is a HINT if the line tells the hero where a specific place, person, group of monsters or
item can be found, so that a marker on the world map would help: "near the lighthouse", "you'll find
him in the barracks", "wolves behind the farm". It is NOT a hint if a place is only named without
saying that something is there, if the place is the speaker's own current location without new
information, if it is too vague for a map marker ("somewhere in the forest"), or if it is a rumour
with no recognisable target.

For every candidate answer with exactly one JSON object on its own line, in the same order:
{"id": "<candidate id>", "hint": true|false, "targets": ["<target key>", ...], "note": "<short reason>"}

Rules:
- Copy "id" exactly. One answer line per candidate, nothing else in the file (no prose, no code fences).
- "targets" only from the candidate's "keys" list or from keys.tsv in this directory; never invent
  keys. Prefer the most specific key (place over zone, an NPC over his zone, the monster spawn that
  matches the described spot). Use [] when "hint" is false.
- Keys of another world are allowed when the line clearly points there.
- "note": at most 12 words in your own words. Never quote or copy the game text into any field.
- Write the answers for batch-NNN.jsonl to answers-NNN.jsonl in the same directory.
"""

LEAD_PROMPT = """Classify the dialog hint candidates in {dir}.
Read PROMPT.md there and follow it exactly. For each batch-NNN.jsonl (batches {first}-{last}) write
answers-NNN.jsonl next to it: one JSON object per candidate, ids and target keys only, no game text.
Look up keys you need in keys.tsv. Do not write any other file, do not copy texts anywhere."""


def cmd_ai_batch(a):
    out = os.path.expanduser(a.out)
    fixed = [os.path.join(out, x) for x in ('keys.tsv', 'PROMPT.md', 'README.txt')]
    refuse_overwrite([out] + fixed + glob.glob(os.path.join(out, 'batch-*.jsonl')), [a.input])
    doc = load_json(a.input, 'hint-candidates')
    cands, lookup = doc['candidates'], doc['lookup']
    idx = target_index(lookup)
    labels = {}
    for (w, k), label in idx.items():
        labels.setdefault(k, (w, label))
    batches = [os.path.join(out, 'batch-%03d.jsonl' % (i + 1)) for i in range((len(cands) + a.size - 1) // a.size)]
    os.makedirs(out, exist_ok=True)
    for old in glob.glob(os.path.join(out, 'batch-*.jsonl')):
        os.remove(old)
    zname = {(z['world'], z['id']): z['en'] for z in lookup['zones']}
    n = 0
    for i in range(0, len(cands), a.size):
        n += 1
        lines = []
        for c in cands[i:i + a.size]:
            keys = []
            for t in c['targets']:
                keys.append(t['key'])
            for m in c['mentions']:
                if m['key']:
                    keys.append(m['key'])
            h = c.get('speaker_home')
            if h and h.get('zone'):
                keys.append('zone:' + h['zone'])
            if c['speaker'] and c['speaker'] != 'HERO' and ('npc:' + c['speaker']) in labels:
                keys.append('npc:' + c['speaker'])
            keys = list(dict.fromkeys(k for k in keys if k in labels))
            rec = dict(id=c['id'], source=c['source'], speaker=c['speaker_name'] or c['speaker'],
                       speaker_home=('%s, %s' % (zname.get((h['world'], h['zone']), h['wp']), WORLD_LABELS.get(h['world'], h['world'])))
                       if h else '', topic=c['topic'], title=c['title'], question=c['question'], text=c['text'],
                       info_logs=c['info_logs'],
                       keys=[dict(key=k, world=labels[k][0], label=labels[k][1]) for k in keys])
            lines.append(json.dumps(rec, ensure_ascii=False) + '\n')
        write_atomic(batches[n - 1], ''.join(lines))
    keys = ['key\tworld\tlabel\n'] + ['%s\t%s\t%s\n' % (k, w or '', label)
                                       for (w, k), label in sorted(idx.items(), key=lambda e: (e[0][1], e[0][0] or ''))]
    write_atomic(fixed[0], ''.join(keys))
    write_atomic(fixed[1], AI_PROMPT)
    write_atomic(fixed[2], 'LOCAL ONLY: these files contain game text. Never commit, attach or publish them (D111 #10).\n\n'
                 'Prompt for the classifier agent:\n\n' + LEAD_PROMPT.format(dir=out, first='001', last='%03d' % n) + '\n')
    print('gen-hints: %d candidates -> %d batches of up to %d in %s (+ keys.tsv with %d keys, PROMPT.md, README.txt)' % (
        len(cands), n, a.size, out, len(idx)))


# ============================================================================================ merge

def load_json(path, kind=None):
    with open(os.path.expanduser(path), encoding='utf-8') as f:
        doc = json.load(f)
    if kind and doc.get('kind') != kind:
        sys.exit('gen-hints: %s is not a %s file' % (path, kind))
    if doc.get('schema') != SCHEMA:
        sys.exit('gen-hints: %s has schema %r, this script reads %d' % (path, doc.get('schema'), SCHEMA))
    return doc


def read_ai_answers(d):
    """AI answers from answers*.jsonl / answers*.json in d: {id: answer}. Bad lines are counted, not fatal."""
    answers, bad = {}, 0
    if not d or not os.path.isdir(d):
        return answers, bad
    files = sorted(glob.glob(os.path.join(d, 'answers*.jsonl')) + glob.glob(os.path.join(d, 'answers*.json')))
    for p in files:
        with open(p, encoding='utf-8') as f:
            txt = f.read().strip()
        recs = []
        if txt.startswith('['):
            try:
                recs = json.loads(txt)
            except ValueError:
                bad += 1
        else:
            for ln in txt.splitlines():
                ln = ln.strip()
                if not ln or ln.startswith('```'):
                    continue
                try:
                    recs.append(json.loads(ln))
                except ValueError:
                    bad += 1
        for r in recs:
            if isinstance(r, dict) and isinstance(r.get('id'), str) and isinstance(r.get('hint'), bool):
                t = r.get('targets') or []
                answers[r['id'].upper()] = dict(hint=r['hint'], targets=[x for x in t if isinstance(x, str)],
                                                note=str(r.get('note') or '')[:200])
            else:
                bad += 1
    return answers, bad


def key_worlds(idx):
    out = collections.defaultdict(list)
    for (w, k) in idx:
        out[k].append(w)
    return out


def unique_keys(pairs):
    """json object_pairs_hook: a key written twice would silently drop the first entry."""
    out = {}
    for k, v in pairs:
        if k in out:
            raise ValueError('duplicate key "%s"' % k)
        out[k] = v
    return out


def read_overrides(path, sha):
    """hints-overrides.json (local, hand-written corrections keyed by hint id) as {ID: {hint, targets, note}}.
    Exits with a message if it cannot be read, was written for another GOTHIC.DAT, names an id twice or an entry
    has the wrong shape or an unknown field."""
    def stop(msg):
        sys.exit('gen-hints: overrides %s: %s' % (path, msg))

    try:
        with open(os.path.expanduser(path), encoding='utf-8') as f:
            doc = json.load(f, object_pairs_hook=unique_keys)
    except (OSError, ValueError, RecursionError) as e:
        stop('cannot be read: %s' % e)
    if not isinstance(doc, dict) or doc.get('kind') != 'hints-overrides':
        stop('not a hints-overrides file')
    if doc.get('schema') != SCHEMA:
        stop('schema %r, this script reads %d' % (doc.get('schema'), SCHEMA))
    if doc.get('gothic_dat_sha256') != sha:
        stop('for another GOTHIC.DAT than the candidates')
    entries = doc.get('overrides')
    if not isinstance(entries, dict):
        stop('no "overrides" object')
    out = {}
    for hid, o in entries.items():
        if not isinstance(o, dict):
            stop('override %s is not an object' % hid)
        extra = sorted(set(o) - {'hint', 'targets', 'note'})
        if extra:
            stop('override %s has unknown field %s (known: hint, targets, note)' % (hid, ', '.join(extra)))
        if not isinstance(o.get('hint'), bool) or not isinstance(o.get('targets', []), list):
            stop('override %s needs "hint" (true or false) and a "targets" list' % hid)
        if hid.upper() in out:
            stop('hint id %s appears twice (ids differ only in case)' % hid.upper())
        out[hid.upper()] = dict(hint=o['hint'], targets=o.get('targets', []), note=str(o.get('note') or '')[:200])
    return out


def override_targets(entry, kw):
    """(valid targets without duplicates, dropped ones). A key or world the game data lacks is dropped."""
    valid, dropped = [], []
    for t in entry['targets']:
        key, world = (t.get('key'), t.get('world')) if isinstance(t, dict) else (None, None)
        if isinstance(key, str) and isinstance(world, str) and world and KEY_RE.fullmatch(key) and world in kw.get(key, ()):
            if dict(key=key, world=world) not in valid:
                valid.append(dict(key=key, world=world))
        else:
            dropped.append('%s %s' % (key, world) if isinstance(t, dict) else json.dumps(t))
    return valid, dropped


def cmd_merge(a):
    ai_dir = os.path.expanduser(a.ai) if a.ai else None
    ai_files = glob.glob(os.path.join(ai_dir, 'answers*.json*')) if ai_dir else []
    ov_path = getattr(a, 'overrides', None)
    refuse_overwrite([a.out], [a.candidates, ai_dir, ov_path] + ai_files)
    doc = load_json(a.candidates, 'hint-candidates')
    lookup = doc['lookup']
    idx = target_index(lookup)
    kw = key_worlds(idx)
    answers, bad = read_ai_answers(os.path.expanduser(a.ai) if a.ai else None)
    overrides = read_overrides(ov_path, doc['gothic_dat_sha256']) if ov_path else {}
    used, bad_targets, unchanged, problems = set(), 0, 0, []
    rows, stats = [], collections.Counter()
    invalid = 0
    for c in doc['candidates']:
        ans = answers.get(c['id'].upper())
        home_world = c['speaker_home']['world'] if c.get('speaker_home') else None

        def resolve(key):
            ws = kw.get(key)
            if not ws:
                return None
            return dict(key=key, world=home_world if home_world in ws else ws[0])

        auto = [dict(key=t['key'], world=t['world'], confidence=t['confidence']) for t in c['targets']]
        if ans is not None:
            stats['ai answered'] += 1
            proposed = []
            for k in ans['targets'] if ans['hint'] else []:
                r = resolve(k)
                if r:
                    proposed.append(r)
                else:
                    invalid += 1
            proposal = 'accept' if ans['hint'] and proposed else 'reject'
            origin = 'ai'
        else:
            proposed = [dict(key=t['key'], world=t['world']) for t in c['targets'] if t['confidence'] >= PROPOSE_MIN and t['world']]
            proposal = 'review' if proposed else 'none'
            origin = 'auto'
        extra = {}
        ov = overrides.get(c['id'].upper())
        if ov is not None:                       # wins over the AI answer and the automatic match
            used.add(c['id'].upper())
            valid, dropped = override_targets(ov, kw) if ov['hint'] else ([], [])
            bad_targets += len(dropped)
            problems += ['%s: dropped invalid target %s' % (c['id'], t) for t in dropped]
            if not ov['hint'] and ov['targets']:
                problems.append('%s: "hint" is false, its targets are not used' % c['id'])
            if ov['hint'] and not valid:         # nothing usable: keep what AI or automatic match said
                unchanged += 1
                problems.append('%s: entry ignored, no valid target' % c['id'])
            else:
                proposed, origin = valid, 'override'
                proposal = 'accept' if ov['hint'] else 'reject'
                extra = dict(override_note=ov['note'])
        stats['proposal ' + proposal] += 1
        rows.append(dict(id=c['id'], source=c['source'], tier=c['tier'], speaker=c['speaker'], speaker_name=c['speaker_name'],
                         home_world=home_world, title=c['title'], question=c['question'], text=c['text'], topic=c['topic'],
                         auto=auto, ai=ans, origin=origin, proposal=proposal, proposed=proposed, **extra))
    labels = {}
    for (w, k), label in idx.items():
        labels.setdefault(k, label)
    out = dict(schema=SCHEMA, kind='hints-review', gothic_dat_sha256=doc['gothic_dat_sha256'],
               note='LOCAL ONLY: contains game text. Never commit, attach or publish this file (D111 #10).',
               rows=rows, keys=[[k, w or '', labels[k]] for (w, k) in sorted(idx, key=lambda e: (e[1], e[0] or ''))])
    path = os.path.expanduser(a.out)
    write_atomic(path, json.dumps(out, ensure_ascii=False, separators=(',', ':')))
    print('gen-hints: %d rows, %d AI answers matched (%d unreadable lines, %d unknown target keys dropped); proposals %s' % (
        len(rows), stats['ai answered'], bad, invalid,
        {k[9:]: v for k, v in sorted(stats.items()) if k.startswith('proposal ')}))
    if ov_path:
        unknown = sorted(set(overrides) - used)
        for msg in problems + ['%s: entry ignored, unknown hint id' % u for u in unknown]:
            print('gen-hints: override %s' % msg)
        print('gen-hints: %d overrides applied, %d ignored for lack of a valid target, %d invalid targets dropped, '
              '%d unknown ids%s' % (len(used) - unchanged, unchanged, bad_targets, len(unknown),
                                    ': ' + ' '.join(unknown) if unknown else ''))
    print('gen-hints: wrote %s (local only, contains game text)' % path)


def review_stats(review, table=None):
    """Counts only (no game text): proposals, target kinds of accepted rows, AI hints without a target."""
    rows = review['rows']
    accepted = [r for r in rows if r['proposal'] == 'accept']
    kinds = [frozenset(t['key'].split(':', 1)[0] for t in r['proposed']) for r in accepted]
    out = dict(rows=len(rows), proposals=collections.Counter(r['proposal'] for r in rows),
               origins=collections.Counter(r['origin'] for r in rows),
               accepted_targets_by_kind=collections.Counter(t['key'].split(':', 1)[0] for r in accepted for t in r['proposed']),
               accepted_only_npc=sum(k == {'npc'} for k in kinds), accepted_only_zone=sum(k == {'zone'} for k in kinds),
               accepted_several_targets=sum(len(r['proposed']) > 1 for r in accepted),
               ai_hints_without_target=sum(bool(r['ai'] and r['ai']['hint'] and not r['proposed'] and r['origin'] != 'override')
                                           for r in rows))
    if table is not None:
        out.update(table_rows=len(table), table_hints=len({e[0] for e in table}))
    return out


def cmd_stats(a):
    table = read_table(os.path.expanduser(a.table))[2] if a.table else None
    print(json.dumps(review_stats(load_json(a.input, 'hints-review'), table), indent=1, sort_keys=True))


# ============================================================================================ review sheet

REVIEW_HTML = r"""<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8">
<title>Hint review (local)</title>
<style>
:root{--bg:#f6f3ec;--fg:#222;--mut:#777;--ok:#2e7d32;--no:#b3261e;--line:#ddd;--sel:#fff6d6;--chip:#e8e1d0}
@media (prefers-color-scheme:dark){:root{--bg:#1c1b19;--fg:#e8e4da;--mut:#9a958a;--line:#3a3833;--sel:#3a3424;--chip:#38342b}}
body{margin:0;font:14px/1.45 -apple-system,system-ui,sans-serif;background:var(--bg);color:var(--fg)}
header{position:sticky;top:0;background:var(--bg);border-bottom:1px solid var(--line);padding:8px 16px;z-index:2}
header h1{font-size:16px;margin:0 8px 0 0;display:inline}
header .bar{display:flex;flex-wrap:wrap;gap:8px;align-items:center;margin-top:6px}
select,input,button{font:inherit}
button{cursor:pointer;border:1px solid var(--line);background:var(--chip);color:var(--fg);border-radius:6px;padding:2px 8px}
.note{color:var(--no);font-weight:600}
.help{color:var(--mut);font-size:12px}
table{border-collapse:collapse;width:100%}
td{border-bottom:1px solid var(--line);padding:6px 8px;vertical-align:top}
tr.sel td{background:var(--sel)}
tr.accept td:first-child{border-left:4px solid var(--ok)}
tr.reject td:first-child{border-left:4px solid var(--no)}
tr.reject .txt{opacity:.55}
.id{font:12px ui-monospace,monospace;color:var(--mut);word-break:break-all;max-width:220px}
.q{color:var(--mut);font-size:12px}
.txt{font-size:15px}
.chip{display:inline-block;background:var(--chip);border-radius:10px;padding:1px 8px;margin:2px 4px 2px 0;font-size:12px}
.chip b{cursor:pointer;margin-left:6px}
.sug{position:absolute;background:var(--bg);border:1px solid var(--line);max-height:240px;overflow:auto;z-index:3;min-width:360px}
.sug div{padding:2px 8px;cursor:pointer;font-size:12px}
.sug div.on,.sug div:hover{background:var(--sel)}
.dec{white-space:nowrap}
.dec .on{outline:2px solid var(--fg)}
.ai{font-size:12px;color:var(--mut)}
.copy{font-size:11px;padding:0 6px;margin-top:4px}
.new{font-size:12px;background:var(--sel);border-radius:6px;padding:2px 6px;margin:2px 0;max-width:320px}
#toast{position:fixed;left:50%;bottom:20px;transform:translateX(-50%);background:var(--fg);color:var(--bg);border-radius:8px;padding:6px 14px;z-index:4}
#toast.fail{background:var(--no);color:#fff}
#toast[hidden]{display:none}
</style></head><body>
<header>
<h1>Hint review</h1><span class="note">Local file - contains game text, never share or upload.</span>
<div class="bar">
<label>World <select id="fWorld"><option value="">all</option></select></label>
<label>Source <select id="fSource"><option value="main" selected>dialogs + useful logs</option><option>dialog</option><option>log</option><option value="">all</option></select></label>
<label>Show <select id="fState"><option value="todo">undecided</option><option value="">all</option><option value="accept">accepted</option><option value="reject">rejected</option><option value="new">new suggestion</option></select></label>
<label><input type="checkbox" id="fAll"> also candidates without a proposal</label>
<input id="fText" placeholder="search (/)" size="18">
<span id="count"></span>
<button id="export">Export hints-decisions.json</button>
<label><button id="importBtn">Import</button><input type="file" id="import" accept=".json" hidden></label>
</div>
<div class="help">Keys: j/k or arrows move, a accept, r reject, u undecide, e add target, Backspace remove last target, Enter accept and next, c copy key (hint id), C (Shift+c) copy text. Decisions are kept in this browser (localStorage) until you export them.</div>
</header>
<table><tbody id="rows"></tbody></table>
<div id="toast" role="status" hidden></div>
<script id="data" type="application/json">__DATA__</script>
<script>
const D = JSON.parse(document.getElementById('data').textContent);
const STORE = 'og-hints-decisions:' + D.gothic_dat_sha256;
const KEYS = D.keys;                                   // [key, world, label]
// A target is "<key> <world>" here (zone ids such as "pass" exist in two worlds); exported as {key, world}.
const LABEL = {};
for (const [k, w, l] of KEYS) LABEL[k + ' ' + w] = l;
const toExport = ts => ts.map(t => { const [key, world] = t.split(' '); return {key, world}; });
const fromExport = ts => ts.map(t => typeof t === 'string' ? t : t.key + ' ' + t.world);
const WL = {'newworld.zen': 'Khorinis', 'oldworld.zen': 'Valley of Mines', 'addonworld.zen': 'Jharkendar', '*': 'any world (live lookup)'};
// <clean-decisions> (unit-tested in tools/dev/tests): keep only decisions "accept", "reject" or "" with
// "<key> <world>" string targets; anything else from localStorage or an imported file is dropped.
function cleanDecisions(raw) {
  const out = {};
  if (!raw || typeof raw !== 'object' || Array.isArray(raw)) return out;
  for (const [id, d] of Object.entries(raw)) {
    if (!d || typeof d !== 'object' || !['accept', 'reject', ''].includes(d.decision)) continue;
    const c = {decision: d.decision};
    if (Array.isArray(d.targets)) c.targets = d.targets.filter(t => typeof t === 'string' && /^\S+ \S+$/.test(t));
    out[id] = c;
  }
  return out;
}
// </clean-decisions>
// <source-filter> (unit-tested): "main" is every dialog row plus the log rows flagged useful by review-sheet. A log row
// with a stored decision, or a candidate without a proposal that was asked for (withNone), is never hidden.
const inSource = (r, src, decided, withNone) =>
  src === 'main' ? r.source !== 'log' || !!r.useful || decided || (withNone && r.proposal === 'none') : !src || r.source === src;
const dialogsFirst = rows => rows.slice().sort((a, b) => (a.source === 'log') - (b.source === 'log'));   // stable
// </source-filter>
// <suggestion> (unit-tested): a local override proposes other targets than a stored decision holds. Nothing changes
// until "use suggestion" is pressed, and that replaces the targets only: the decision itself stays.
const proposedTargets = r => r.proposed.map(t => t.key + ' ' + t.world);
const newSuggestion = (r, d) => r.origin === 'override' && !!d && !!d.targets &&
  d.targets.slice().sort().join('\n') !== proposedTargets(r).sort().join('\n');
const useSuggestion = (r, d) => ({decision: d.decision, targets: proposedTargets(r)});
// The decision as it was before "use suggestion" is kept in `prev` until `u` brings it back once.
function applySuggestion(r, dec, prev) { prev[r.id] = dec[r.id]; dec[r.id] = useSuggestion(r, dec[r.id]); }
function restorePrevious(r, dec, prev) {
  if (!prev[r.id]) return false;
  dec[r.id] = prev[r.id]; delete prev[r.id]; return true;
}
// </suggestion>
// <copy-text> (unit-tested): resolves true when copied. The textarea fallback serves file:// pages without clipboard API.
function copyText(s) {
  const fallback = () => {
    const prev = document.activeElement, sel = document.getSelection(), ranges = [];
    for (let i = 0; sel && i < sel.rangeCount; i++) ranges.push(sel.getRangeAt(i));
    const ta = document.createElement('textarea');
    ta.value = s; ta.setAttribute('readonly', ''); ta.style.cssText = 'position:fixed;left:-9999px;top:0';
    let ok = false;
    try { document.body.appendChild(ta); ta.focus({preventScroll: true}); ta.select(); ok = document.execCommand('copy'); } catch (e) { ok = false; }
    ta.remove();
    if (prev && prev.focus) prev.focus({preventScroll: true});
    if (sel) { sel.removeAllRanges(); for (const r of ranges) sel.addRange(r); }
    return ok === true;
  };
  if (typeof navigator !== 'undefined' && navigator.clipboard && navigator.clipboard.writeText) {
    try { return navigator.clipboard.writeText(s).then(() => true, fallback); } catch (e) { /* fall back below */ }
  }
  return Promise.resolve(fallback());
}
// </copy-text>
let dec = {};
try { dec = cleanDecisions(JSON.parse(localStorage.getItem(STORE) || '{}')); } catch (e) { dec = {}; }
const PREV_STORE = 'og-hints-previous:' + D.gothic_dat_sha256;        // what "use suggestion" replaced
let prev = {};
try { prev = cleanDecisions(JSON.parse(localStorage.getItem(PREV_STORE) || '{}')); } catch (e) { prev = {}; }
const save = () => { localStorage.setItem(STORE, JSON.stringify(dec)); localStorage.setItem(PREV_STORE, JSON.stringify(prev)); };
const rowTargets = r => (dec[r.id] && dec[r.id].targets) ? dec[r.id].targets : proposedTargets(r);
const rowWorlds = r => { const s = new Set(rowTargets(r).map(t => t.split(' ')[1])); if (!s.size && r.home_world) s.add(r.home_world); return s; };
const fW = document.getElementById('fWorld');
for (const w of Object.keys(WL)) { const o = document.createElement('option'); o.value = w; o.textContent = WL[w]; fW.appendChild(o); }
let visible = [], cur = 0;
const esc = s => String(s == null ? '' : s).replace(/[&<>"]/g, c => ({'&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;'}[c]));
function render() {
  const w = fW.value, src = fSource.value, st = fState.value, all = fAll.checked, q = fText.value.toLowerCase();
  const matching = D.rows.filter(r => {
    if (!all && r.proposal === 'none' && !dec[r.id]) return false;
    if (w && !rowWorlds(r).has(w)) return false;
    const d = dec[r.id] ? dec[r.id].decision : '';
    if (st === 'todo' && d) return false;
    if (st === 'new' && !newSuggestion(r, dec[r.id]) && !prev[r.id]) return false;   // a replaced row stays, for `u`
    if (st && st !== 'todo' && st !== 'new' && d !== st) return false;
    if (q && !(r.text + ' ' + r.id + ' ' + r.speaker_name + ' ' + rowTargets(r).join(' ')).toLowerCase().includes(q)) return false;
    return true;
  });
  visible = dialogsFirst(matching.filter(r => inSource(r, src, !!dec[r.id], all)));
  const hidden = src === 'main' ? matching.length - visible.length : 0;
  const n = Object.values(dec);
  document.getElementById('count').textContent = visible.length + ' shown, ' + n.filter(x => x.decision === 'accept').length +
    ' accepted, ' + n.filter(x => x.decision === 'reject').length + ' rejected of ' + D.rows.filter(r => r.proposal !== 'none').length + ' proposed' +
    (hidden ? ', ' + hidden + ' log rows hidden (Source "all" shows them)' : '');
  cur = Math.min(cur, Math.max(0, visible.length - 1));
  const tb = document.getElementById('rows');
  tb.innerHTML = visible.map((r, i) => {
    const d = dec[r.id] ? dec[r.id].decision : '';
    const chips = rowTargets(r).map(k => '<span class="chip" title="' + esc(k) + '">' + esc(LABEL[k] || k) + '<b data-rm="' + esc(k) + '">×</b></span>').join('');
    const ai = r.ai ? '<div class="ai">AI: ' + (r.ai.hint ? 'hint' : 'no hint') + (r.ai.note ? ' - ' + esc(r.ai.note) : '') + '</div>' :
      '<div class="ai">auto match (' + esc(r.tier) + ')' + (r.auto.length ? ': ' + r.auto.map(t => esc(t.key) + ' ' + t.confidence).join(', ') : '') + '</div>';
    return '<tr data-i="' + i + '" class="' + (i === cur ? 'sel ' : '') + d + '">' +
      '<td class="id">' + esc(r.id) + '<br>' + esc(r.source) + (r.speaker_name ? ' · ' + esc(r.speaker_name) : '') +
      '<br><button class="copy" data-copy="key" title="c">copy key</button></td>' +
      '<td>' + (r.question ? '<div class="q">' + esc(r.question) + '</div>' : '') + (r.topic ? '<div class="q">[' + esc(r.topic) + ']</div>' : '') +
      '<div class="txt">' + esc(r.text) + '</div><button class="copy" data-copy="text" title="Shift+c">copy text</button>' + ai + '</td>' +
      '<td>' + chips + suggestionHtml(r) + '<span style="position:relative"><input class="add" data-i="' + i + '" placeholder="+ target" size="14"></span></td>' +
      '<td class="dec"><button data-d="accept" class="' + (d === 'accept' ? 'on' : '') + '">✓ a</button> <button data-d="reject" class="' + (d === 'reject' ? 'on' : '') + '">✗ r</button></td></tr>';
  }).join('');
  const sel = tb.querySelector('tr.sel');
  if (sel) sel.scrollIntoView({block: 'nearest'});
}
function suggestionHtml(r) {
  if (!newSuggestion(r, dec[r.id])) return '';
  const label = keys => keys.map(k => LABEL[k] || k).join(', ');
  const names = proposedTargets(r);
  return '<div class="new"><b>new suggestion</b><br>yours: ' + esc(label(dec[r.id].targets) || 'no target') +
    '<br>suggested: ' + esc(label(names) || 'not a hint') +
    (r.override_note ? ' <span class="q">(' + esc(r.override_note) + ')</span>' : '') +
    (names.length ? ' <button class="copy" data-use="1" title="u restores yours">use suggestion</button>' : '') + '</div>';
}
function setDec(r, d) {
  if (!d) { delete dec[r.id]; } else { dec[r.id] = {decision: d, targets: rowTargets(r)}; }
  save(); render();
}
function setTargets(r, t) { dec[r.id] = {decision: (dec[r.id] && dec[r.id].decision) || 'accept', targets: t}; save(); render(); }
function select(i) {                                    // moves the selection without rebuilding the table (focus stays)
  cur = i;
  document.querySelectorAll('#rows tr').forEach((tr, j) => tr.classList.toggle('sel', j === i));
}
function move(n) { cur = Math.max(0, Math.min(visible.length - 1, cur + n)); render(); }
let toastTimer = 0;
function toast(msg, failed) {
  const el = document.getElementById('toast');
  el.textContent = msg; el.className = failed ? 'fail' : ''; el.hidden = false;
  clearTimeout(toastTimer); toastTimer = setTimeout(() => { el.hidden = true; }, 1500);
}
function copy(r, what) {   // what: "key" (the hint id) or "text" (the line or log entry, unescaped)
  const name = what === 'key' ? 'key' : 'text';
  copyText(what === 'key' ? r.id : r.text).then(ok => toast(ok ? name + ' copied' : name + ': copy failed', !ok));
}
let sug = null;
function closeSug() { if (sug) { sug.remove(); sug = null; } }
function suggest(inp) {
  closeSug();
  const q = inp.value.toLowerCase().trim(); if (q.length < 2) return;
  const hits = []; const seen = new Set();
  for (const [k, w, l] of KEYS) { const t = k + ' ' + w; if (seen.has(t)) continue; if (k.toLowerCase().includes(q) || l.toLowerCase().includes(q)) { hits.push([t, l]); seen.add(t); if (hits.length >= 30) break; } }
  sug = document.createElement('div'); sug.className = 'sug';
  sug.innerHTML = hits.map(([k, l], j) => '<div data-k="' + esc(k) + '" class="' + (j ? '' : 'on') + '">' + esc(l) + ' <span class="q">' + esc(k) + '</span></div>').join('');
  inp.parentNode.appendChild(sug);
  sug.addEventListener('mousedown', e => { const t = e.target.closest('[data-k]'); if (t) { e.preventDefault(); pick(inp, t.dataset.k); } });
}
function pick(inp, k) { const r = visible[+inp.dataset.i]; const t = rowTargets(r).slice(); if (!t.includes(k)) t.push(k); closeSug(); setTargets(r, t); }
document.addEventListener('input', e => { if (e.target.classList.contains('add')) suggest(e.target); else if (e.target.id === 'fText') render(); });
document.addEventListener('change', e => { if (['fWorld', 'fSource', 'fState', 'fAll'].includes(e.target.id)) { cur = 0; render(); } });
document.addEventListener('click', e => {
  const tr = e.target.closest('tr[data-i]'); if (!tr) return;
  if (e.target.dataset.copy) { select(+tr.dataset.i); copy(visible[cur], e.target.dataset.copy); return; }
  cur = +tr.dataset.i; const r = visible[cur];
  if (e.target.dataset.d) { const d = dec[r.id] && dec[r.id].decision === e.target.dataset.d ? '' : e.target.dataset.d; setDec(r, d); return; }
  if (e.target.dataset.use) { applySuggestion(r, dec, prev); save(); render(); toast('targets replaced, u restores yours'); return; }
  if (e.target.dataset.rm) { setTargets(r, rowTargets(r).filter(k => k !== e.target.dataset.rm)); return; }
  if (!e.target.classList.contains('add')) render();
});
document.addEventListener('keydown', e => {
  const t = e.target;
  if (t.classList && t.classList.contains('add')) {
    if (e.key === 'Escape') { closeSug(); t.blur(); }
    if (e.key === 'Enter' && sug) { const on = sug.querySelector('.on'); if (on) pick(t, on.dataset.k); e.preventDefault(); }
    if ((e.key === 'ArrowDown' || e.key === 'ArrowUp') && sug) {
      const items = [...sug.children]; let j = items.findIndex(x => x.classList.contains('on'));
      if (j >= 0) items[j].classList.remove('on'); j = Math.max(0, Math.min(items.length - 1, j + (e.key === 'ArrowDown' ? 1 : -1)));
      if (items[j]) { items[j].classList.add('on'); items[j].scrollIntoView({block: 'nearest'}); } e.preventDefault();
    }
    return;
  }
  if (t.tagName === 'INPUT' || t.tagName === 'SELECT') { if (e.key === 'Escape') t.blur(); return; }
  if (e.metaKey || e.ctrlKey || e.altKey) return;                       // Cmd+C, Cmd+R, Cmd+A stay the browser's
  if (e.repeat && ['Enter', 'a', 'r'].includes(e.key)) { e.preventDefault(); return; }   // a held key decides one row only
  if (e.key === 'Enter' && t.tagName === 'BUTTON') return;              // Enter on a focused button presses it
  const row = t.closest && t.closest('tr[data-i]');
  if (row) select(+row.dataset.i);                                      // keys on a focused row button act on that row
  const r = visible[cur];
  if (e.key === 'j' || e.key === 'ArrowDown') { move(1); e.preventDefault(); }
  else if (e.key === 'k' || e.key === 'ArrowUp') { move(-1); e.preventDefault(); }
  else if (e.key === '/') { fText.focus(); e.preventDefault(); }
  else if (!r) return;
  else if (e.key === 'c' || e.key === 'C') copy(r, e.shiftKey ? 'text' : 'key');   // Shift decides, not Caps Lock
  else if (e.key === 'a') setDec(r, 'accept');
  else if (e.key === 'r') { setDec(r, 'reject'); }
  else if (e.key === 'u') { if (restorePrevious(r, dec, prev)) { save(); render(); toast('previous targets restored'); } else setDec(r, ''); }
  else if (e.key === 'Enter') { setDec(r, 'accept'); move(1); }
  else if (e.key === 'e') { const inp = document.querySelector('tr.sel input.add'); if (inp) { inp.focus(); e.preventDefault(); } }
  else if (e.key === 'Backspace') { const tg = rowTargets(r); if (tg.length) setTargets(r, tg.slice(0, -1)); e.preventDefault(); }
});
document.getElementById('export').onclick = () => {
  const out = {schema: D.schema, kind: 'hints-decisions', gothic_dat_sha256: D.gothic_dat_sha256, decisions: {}};
  for (const [id, d] of Object.entries(dec)) out.decisions[id] = {decision: d.decision, targets: toExport(d.targets || [])};
  const a = document.createElement('a');
  a.href = URL.createObjectURL(new Blob([JSON.stringify(out, null, 1)], {type: 'application/json'}));
  a.download = 'hints-decisions.json'; a.click(); setTimeout(() => URL.revokeObjectURL(a.href), 1000);
};
document.getElementById('importBtn').onclick = () => document.getElementById('import').click();
document.getElementById('import').onchange = e => {
  const f = e.target.files[0]; if (!f) return;
  f.text().then(t => { const j = JSON.parse(t); if (j.gothic_dat_sha256 !== D.gothic_dat_sha256 && !confirm('Decisions are for another GOTHIC.DAT. Import anyway?')) return;
    const conv = {};
    for (const [id, d] of Object.entries(j.decisions || {}))
      if (d && typeof d === 'object') conv[id] = {decision: d.decision, targets: Array.isArray(d.targets) ? fromExport(d.targets.filter(t => t && (typeof t === 'string' || typeof t === 'object'))) : undefined};
    for (const id of Object.keys(cleanDecisions(conv))) delete prev[id];
    Object.assign(dec, cleanDecisions(conv));
    save(); render(); });
};
render();
</script></body></html>
"""


def useful_logs(rows):
    """Ids of the log rows the review page shows by default: at least one proposed target that no dialog row with
    proposal "accept" covers. Covered = same (key, world); a dialog place:<z>/... also covers zone:<z> of that world,
    a dialog zone does not cover a log place. Display only, build-table does not use it."""
    covered = set()
    for r in rows:
        if r['source'] == 'dialog' and r['proposal'] == 'accept':
            for t in r['proposed']:
                key, world = t['key'], t['world']
                covered.add((key, world))
                if key.startswith('place:'):
                    covered.add(('zone:' + key[len('place:'):].split('/')[0], world))
    return {r['id'] for r in rows
            if r['source'] == 'log' and any((t['key'], t['world']) not in covered for t in r['proposed'])}


def cmd_review_sheet(a):
    refuse_overwrite([a.out], [a.input])
    doc = load_json(a.input, 'hints-review')
    useful = useful_logs(doc['rows'])
    rows = [dict(r, useful=r['id'] in useful) if r['source'] == 'log' else r for r in doc['rows']]
    data = json.dumps(dict(schema=doc['schema'], gothic_dat_sha256=doc['gothic_dat_sha256'], rows=rows, keys=doc['keys']),
                      ensure_ascii=False, separators=(',', ':'))
    data = data.replace('<', '\\u003c')   # only occurs inside JSON strings; no "</script" or "<!--" reaches the HTML parser
    html = REVIEW_HTML.replace('__DATA__', data)
    path = os.path.expanduser(a.out)
    write_atomic(path, html)
    shown = sum(1 for r in doc['rows'] if r['proposal'] != 'none')
    print('gen-hints: wrote %s (%d rows, %d with a proposal; local file, contains game text, never publish)' % (path, len(doc['rows']), shown))


# ============================================================================================ table

# Used with fullmatch (no trailing newline slips through); ASCII only, so \w is [A-Za-z0-9_].
KEY_RE = re.compile(r'zone:\w+|place:\w+/\w+|npc:[A-Z0-9_]+|monster:[A-Z0-9_]+@[A-Z0-9_]+|item:[A-Z0-9_]+|wp:[A-Z0-9_]+', re.ASCII)
ID_RE = re.compile(r'[A-Z0-9_]+', re.ASCII)
SOURCE_RE = re.compile(r'[a-z_]+', re.ASCII)
SHA_RE = re.compile(r'[0-9a-f]{64}', re.ASCII)
TABLE_WORLDS = set(WORLD_LABELS) | {ANY_WORLD}


def table_header(sha):
    return '%s v%d gothic_dat_sha256=%s\n' % (TABLE_MAGIC, SCHEMA, sha) + 'hint_id\tsource\tworld\ttargets\n'


def build_rows(review, decisions):
    """Accepted hints -> sorted rows (hint_id, source, world, [keys]); one row per world of the targets."""
    idx = collections.defaultdict(set)
    for k, w, _label in review['keys']:
        idx[k].add(w)
    by_id = {r['id']: r for r in review['rows']}
    rows, problems = [], []
    for hid, d in sorted(decisions.items()):
        if not isinstance(d, dict) or d.get('decision') != 'accept':
            continue
        r = by_id.get(hid)
        if r is None:
            problems.append('%s: not in the review file' % hid)
            continue
        targets = d.get('targets')
        if targets is None:
            targets = r['proposed']
        per_world = collections.OrderedDict()
        for t in targets:
            if isinstance(t, str):   # a bare key: the speaker's world if the key exists there, else the first
                ws = sorted(idx.get(t, ()))
                t = dict(key=t, world=r.get('home_world') if r.get('home_world') in ws else ws[0] if ws else '')
            k, w = t.get('key', ''), t.get('world', '')
            if not isinstance(k, str) or not KEY_RE.fullmatch(k) or w not in TABLE_WORLDS or w not in idx.get(k, ()):
                problems.append('%s: unknown target %s in %s' % (hid, k, w or 'no world'))
                continue
            per_world.setdefault(w, [])
            if k not in per_world[w]:
                per_world[w].append(k)
        if not per_world:
            problems.append('%s: accepted without a valid target' % hid)
            continue
        if not ID_RE.fullmatch(hid):
            problems.append('%r: hint id is not [A-Z0-9_]' % hid)
            continue
        if not isinstance(r.get('source'), str) or not SOURCE_RE.fullmatch(r['source']):
            problems.append('%s: source %r is not [a-z_]' % (hid, r.get('source')))
            continue
        for w, ks in per_world.items():
            rows.append((hid, r['source'], w, ks))
    rows.sort(key=lambda e: (e[0], e[2]))
    return rows, problems


def table_text(sha, rows):
    """The whole hints.tsv as one string; checks every field again, so nothing malformed is ever written."""
    if not SHA_RE.fullmatch(sha or ''):
        raise ValueError('GOTHIC.DAT checksum is not 64 lower-case hex digits: %r' % sha)
    out = [table_header(sha)]
    for hid, src, w, ks in rows:
        if not ID_RE.fullmatch(hid) or not SOURCE_RE.fullmatch(src) or w not in TABLE_WORLDS or not ks \
                or not all(KEY_RE.fullmatch(k) for k in ks):
            raise ValueError('invalid table row: %r' % ((hid, src, w, ks),))
        out.append('\t'.join([hid, src, w] + ks) + '\n')
    return ''.join(out)


def write_table(path, sha, rows):
    write_atomic(path, table_text(sha, rows), encoding='ascii')


def read_table(path):
    """Parse a hints.tsv (the runtime contract, docs/tech/hints.md): (schema, sha, rows)."""
    with open(path, encoding='ascii') as f:
        lines = f.read().split('\n')
    m = re.fullmatch(r'# opengothic-hints v(\d+) gothic_dat_sha256=([0-9a-f]{64})', lines[0], re.ASCII)
    if not m or len(lines) < 2 or lines[1] != 'hint_id\tsource\tworld\ttargets':
        raise ValueError('not a hints table')
    rows = []
    for ln in lines[2:]:
        if not ln or ln.startswith('#'):
            continue
        c = ln.split('\t')
        if len(c) < 4:
            raise ValueError('short row: ' + ln)
        if not ID_RE.fullmatch(c[0]) or not SOURCE_RE.fullmatch(c[1]) or c[2] not in TABLE_WORLDS \
                or not all(KEY_RE.fullmatch(k) for k in c[3:]):
            raise ValueError('invalid row: ' + ln)
        rows.append((c[0], c[1], c[2], c[3:]))
    return int(m.group(1)), m.group(2), rows


def cmd_build_table(a):
    refuse_overwrite([a.out], [a.review, a.decisions])
    review = load_json(a.review, 'hints-review')
    dec = load_json(a.decisions, 'hints-decisions')
    if dec.get('gothic_dat_sha256') != review['gothic_dat_sha256'] and not a.force:
        sys.exit('gen-hints: decisions were made for GOTHIC.DAT %s, the review file is for %s (use --force to build anyway)' % (
            dec.get('gothic_dat_sha256'), review['gothic_dat_sha256']))
    rows, problems = build_rows(review, dec.get('decisions') or {})
    for p in problems:
        print('gen-hints: skipped %s' % p)
    path = os.path.expanduser(a.out)
    write_table(path, review['gothic_dat_sha256'], rows)
    print('gen-hints: wrote %s: %d rows for %d hints (%d skipped); ids only, no text' % (
        path, len(rows), len({r[0] for r in rows}), len(problems)))
    print('gen-hints: the table has no quest links yet, so the map shows none of its hints: run link-quests next')
    print('gen-hints: and no journal topics: run link-notes after it')


# ============================================================================================ quest links

QUEST_TAG = '#quest'            # a comment line for readers that do not know it (older builds)
LOG_CALLS = ('B_LOGENTRY', 'LOG_ADDENTRY')


def quest_topics(script):
    """Hint id -> set of mission topics (quest names) of the log calls next to it:
    - a log entry: the topics it is written to
    - a dialog line: the topics its function creates, sets running or writes to, itself or in a function it calls
      directly; without one, the topics of the function that offers the choice"""
    missions, used, entries = set(), collections.defaultdict(set), collections.defaultdict(set)
    calls, parents, lines = collections.defaultdict(set), collections.defaultdict(set), collections.defaultdict(set)
    for s in script.syms:
        if s.type != T_FUNC or s.idx not in script.ranges:
            continue
        fn = s.name.upper()
        for ev in script.walk(s):
            if ev[0] != 'call':
                continue
            if not ev[2]:
                calls[fn].add(ev[1])
                continue
            callee, args = ev[1], ev[2]
            topic = args[-2][1] if len(args) >= 2 and args[-2][0] == 's' else None
            if callee == 'AI_OUTPUT' and args[-1][0] == 's':
                lines[args[-1][1].upper()].add(fn)
            elif callee == 'INFO_ADDCHOICE' and args[-1][0] == 'i':
                parents[str(script.name_of(args[-1][1])).upper()].add(fn)
            elif callee == 'LOG_CREATETOPIC' and topic:
                used[fn].add(topic)
                if args[-1][1] == 'LOG_MISSION':
                    missions.add(topic)
            elif callee == 'LOG_SETTOPICSTATUS' and topic and args[-1][1] == 'LOG_RUNNING':
                used[fn].add(topic)
            elif callee in LOG_CALLS and topic and args[-1][0] == 's':
                used[fn].add(topic)
                entries[log_hint_id(args[-1][1])].add(topic)
            else:
                calls[fn].add(callee)

    def of(fns):
        return set().union(*(used[f] for f in fns)) & missions if fns else set()

    out = {hid: topics & missions for hid, topics in entries.items()}
    for ou, fns in lines.items():
        out[ou] = of([f for fn in fns for f in {fn} | calls[fn]]) or of([p for fn in fns for p in parents[fn]])
    return {hid: topics for hid, topics in out.items() if topics}


def link_table(text, topics):
    """The table text with its '#quest' lines replaced; every other line stays as it is."""
    lines = [ln for ln in text.rstrip('\n').split('\n') if ln.split('\t')[0] not in (QUEST_TAG, NOTE_TAG)]
    notes = [ln for ln in text.split('\n') if ln.split('\t')[0] == NOTE_TAG]   # always after the quest links
    ids = sorted({ln.split('\t')[0] for ln in lines[2:] if ln and not ln.startswith('#')})
    links = ['\t'.join([QUEST_TAG, i] + sorted('%08X' % fnv1a32(t) for t in topics[i])) for i in ids if i in topics]
    return '\n'.join(lines + links + notes) + '\n', len(links), len(ids)


def cmd_link_quests(a):
    path = os.path.expanduser(a.table)
    out = os.path.expanduser(a.out or a.table)
    refuse_overwrite([out], [a.gothic_dat])
    dat = read_dat(a)
    sha = read_table(path)[1]
    if hashlib.sha256(dat).hexdigest() != sha:
        sys.exit('gen-hints: %s was made for GOTHIC.DAT %s, not for this one' % (path, sha))
    with open(path, encoding='ascii', newline='') as f:
        text, linked, total = link_table(f.read(), quest_topics(Script(dat)))
    write_atomic(out, text, encoding='ascii')
    print('gen-hints: wrote %s: %d of %d hints belong to a quest, %d do not (never on the map)' % (
        out, linked, total, total - linked))


# ============================================================================================ journal topics

NOTE_TAG = '#note'              # a comment line for readers that do not know it (older builds)
OFFER_TOPIC = re.compile(r'TRADER|TEACHER')   # symbols of topics that list people by what they offer


def note_entries(script, ex):
    """The log entries of the note topics (LOG_CREATETOPIC with LOG_NOTE), in script order: a list of
    dict(id, text, topics, symbols, speakers, shared). speakers: the NPCs whose dialogs write the entry, directly, in a
    choice or in a function that only this one NPC calls. shared: the functions that write it otherwise (helpers of
    several NPCs, item use), which say nothing about who the entry is about."""
    notes, callers, symbols = set(), collections.defaultdict(set), collections.defaultdict(set)
    for s in script.syms:
        if s.type == T_STRING and s.value and s.name.upper().startswith('TOPIC_'):
            symbols[s.value[0]].add(s.name.upper())
        if s.type != T_FUNC or s.idx not in script.ranges:
            continue
        for ev in script.walk(s):
            if ev[0] != 'call':
                continue
            callers[ev[1]].add(s.name.upper())
            if ev[1] == 'LOG_CREATETOPIC' and len(ev[2]) >= 2 and ev[2][-2][0] == 's' and ev[2][-1][1] == 'LOG_NOTE':
                notes.add(ev[2][-2][1])
    offered = collections.defaultdict(set)
    for c in ex['choices']:
        offered[c['target']].add(c['info'])

    def speakers(fn, seen):
        """NPC instances whose dialogs run the function; None among them: something that is no dialog."""
        if fn in seen:
            return set()
        info = ex['info_by_fn'].get(fn)
        infos = {info} if info else offered.get(fn)
        if infos:
            return {ex['infos'][i]['npc'] if i in ex['infos'] else None for i in infos}
        up = callers.get(fn)
        return set().union(*(speakers(c, seen | {fn}) for c in up)) if up else {None}

    out = collections.OrderedDict()
    for log in ex['logs']:
        if log['topic'] not in notes:
            continue
        e = out.setdefault(log['text'], dict(id=log_hint_id(log['text']), text=log['text'], topics=set(), symbols=set(),
                                             speakers=set(), shared=set()))
        e['topics'].add(log['topic'])
        e['symbols'] |= symbols[log['topic']]
        who = speakers(log['fn'], frozenset())
        if len(who) == 1 and None not in who:
            e['speakers'] |= who
        else:
            e['shared'].add(log['fn'])
    return list(out.values())


def named_people(text, by_name):
    """NPC names (lower case) in an entry: whole words with a capital, the longest name first."""
    found = []
    for name in sorted(by_name, key=lambda n: (-len(n), n)):
        rx = re.compile(r'(?<!\w)%s(?!\w)' % re.escape(name), re.I)
        if any(m.group(0)[0].isupper() for m in rx.finditer(text)):
            found.append(name)
            text = rx.sub(' ', text)
    return found


def note_targets(entries, npcs):
    """Who each entry is about: {hint id: ([NPC instances], reason)}. An entry names its person as a rule, which need not
    be the speaker. Without a clear answer there is no instance: a wrong marker is worse than none."""
    by_name = collections.defaultdict(list)
    for inst, v in npcs.items():
        name = v['name'].strip().lower()
        if name and name not in GENERIC_NAMES:
            by_name[name].append(inst)
    writers = set().union(*(e['speakers'] for e in entries)) if entries else set()
    out = {}
    for e in entries:
        who = sorted(s for s in e['speakers'] if s in npcs)
        if not who:
            out[e['id']] = ([], 'written by no dialog of one person')
            continue
        named = named_people(e['text'], by_name)
        own = [s for s in who if npcs[s]['name'].strip().lower() in named]
        if len(named) == 1:
            # the same person can have an instance per world or chapter: the ones that write it, else any that writes notes
            same = by_name[named[0]]
            out[e['id']] = (own or sorted(s for s in same if s in writers) or sorted(same),
                            'names the speaker' if own else 'names somebody else')
        elif len(named) > 1:
            out[e['id']] = (own, 'names several people, among them the speaker') if len(own) == 1 else \
                ([], 'names several people')
        elif len(who) == 1 and any(OFFER_TOPIC.search(s) for s in e['symbols']):
            out[e['id']] = (who, 'names nobody, the offer of the speaker')
        else:
            out[e['id']] = ([], 'names nobody')
    return out


def read_note_overrides(path, sha):
    """note-overrides.json (local, hand-written corrections keyed by hint id) as {ID: [{key, world}]}; no targets = the
    entry shows nothing. Exits with a message on any mistake: unlike the automatic links nobody else checks them."""
    def stop(msg):
        sys.exit('gen-hints: note overrides %s: %s' % (path, msg))

    try:
        with open(os.path.expanduser(path), encoding='utf-8') as f:
            doc = json.load(f, object_pairs_hook=unique_keys)
    except (OSError, ValueError, RecursionError) as e:
        stop('cannot be read: %s' % e)
    if not isinstance(doc, dict) or doc.get('kind') != 'note-overrides' or doc.get('schema') != SCHEMA:
        stop('not a note-overrides file of schema %d' % SCHEMA)
    if doc.get('gothic_dat_sha256') != sha:
        stop('for another GOTHIC.DAT')
    entries = doc.get('overrides')
    if not isinstance(entries, dict):
        stop('no "overrides" object')
    out = {}
    for hid, o in entries.items():
        if not isinstance(o, dict) or set(o) - {'targets', 'note'} or not isinstance(o.get('targets'), list):
            stop('override %s needs a "targets" list and at most a "note"' % hid)
        out[hid] = o['targets']
    return out


def note_lines(targets):
    """'#note' lines, sorted: hint id, world, target keys of that world."""
    out = []
    for hid, pairs in sorted(targets.items()):
        per_world = collections.defaultdict(list)
        for key, world in pairs:
            if not ID_RE.fullmatch(hid) or not KEY_RE.fullmatch(key) or world not in TABLE_WORLDS:
                raise ValueError('invalid note link: %r' % ((hid, key, world),))
            if key not in per_world[world]:
                per_world[world].append(key)
        out += ['\t'.join([NOTE_TAG, hid, w] + per_world[w]) for w in sorted(per_world)]
    return out


def note_survey(entries, reasons, targets):
    """Every entry with its targets as Markdown, by topic. Contains game text: local only."""
    topics = collections.defaultdict(list)
    for e in entries:
        for t in e['topics']:
            topics[(' '.join(sorted(e['symbols'])), t)].append(e)
    out = ['# Note topics of the journal', '', 'LOCAL ONLY: contains game text. Never commit or publish this file.', '',
           '| Topic | Entries | With targets |', '|---|---|---|']
    order = sorted(topics)
    for k in order:
        out.append('| %s (%s) | %d | %d |' % (k[0], k[1], len(topics[k]), sum(1 for e in topics[k] if targets.get(e['id']))))
    for k in order:
        out += ['', '## %s (%s)' % k, '']
        for e in topics[k]:
            out.append('- %s: "%s"' % (e['id'], e['text']))
            out.append('  - targets: %s' % (', '.join('%s in %s' % p for p in targets.get(e['id'], [])) or 'none'))
            out.append('  - reason: %s; dialogs of: %s; other writers: %s' % (
                reasons[e['id']], ', '.join(sorted(map(str, e['speakers']))) or 'nobody', ', '.join(sorted(e['shared'])) or 'none'))
    return '\n'.join(out) + '\n'


def cmd_link_notes(a):
    path = os.path.expanduser(a.table)
    out = os.path.expanduser(a.out or a.table)
    survey = os.path.expanduser(a.survey) if a.survey else None
    zones_path = a.zones or os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'common', 'game', 'mapzonedata.cpp')
    refuse_overwrite([out, survey], [a.gothic_dat, a.overrides, zones_path])
    refuse_overwrite([survey], [out, path])
    dat = read_dat(a)
    sha = read_table(path)[1]
    if hashlib.sha256(dat).hexdigest() != sha:
        sys.exit('gen-hints: %s was made for GOTHIC.DAT %s, not for this one' % (path, sha))
    with open(zones_path, encoding='utf-8') as f:
        zones = parse_zones(f.read())
    points, item_vobs = read_dumps(os.path.expanduser(a.dumps))
    if not points:
        sys.exit('gen-hints: no world dumps in %s; the worlds of the people are unknown without them' % a.dumps)
    script = Script(dat)
    ex = extract_script(script, {})
    lookup = build_lookup(ex, zones, points, item_vobs)
    entries = note_entries(script, ex)

    reasons, targets = {}, {}
    for hid, (who, reason) in note_targets(entries, lookup['npcs']).items():
        homes = [lookup['npcs'][n]['home'] for n in who]
        targets[hid] = [('npc:' + n, h['world'] if h else ANY_WORLD) for n, h in zip(who, homes)]
        reasons[hid] = reason
    if a.overrides:
        kw = key_worlds(target_index(lookup))
        for hid, wanted in read_note_overrides(a.overrides, sha).items():
            if hid not in targets:
                sys.exit('gen-hints: note overrides %s: %s is no entry of a note topic' % (a.overrides, hid))
            valid, dropped = override_targets(dict(targets=wanted), kw)
            if dropped:
                sys.exit('gen-hints: note overrides %s: %s has unknown targets: %s' % (a.overrides, hid, ', '.join(dropped)))
            targets[hid] = [(t['key'], t['world']) for t in valid]
            reasons[hid] = 'override (automatic: %s)' % reasons[hid]

    with open(path, encoding='ascii', newline='') as f:
        lines = [ln for ln in f.read().rstrip('\n').split('\n') if ln.split('\t')[0] != NOTE_TAG]
    write_atomic(out, '\n'.join(lines + note_lines(targets)) + '\n', encoding='ascii')
    print('gen-hints: wrote %s: %d of %d entries of note topics have targets, %d do not (never on the map)' % (
        out, sum(1 for t in targets.values() if t), len(targets), sum(1 for t in targets.values() if not t)))
    if survey:
        write_atomic(survey, note_survey(entries, reasons, targets))
        print('gen-hints: wrote %s (local only, contains game text)' % survey)


def read_dat(a):
    if a.gothic_dat:
        with open(a.gothic_dat, 'rb') as f:
            return f.read()
    gd = os.path.expanduser(a.gamedata)
    dat, _src = find_game_file(gd, 'Scripts/_compiled/GOTHIC.DAT', 'GOTHIC.DAT')
    if dat is None:
        sys.exit('gen-hints: GOTHIC.DAT not found under %s' % gd)
    return dat


def cmd_dat_sha(a):
    """Print the SHA-256 of the GOTHIC.DAT that extract would read (make-release.sh compares it with hints.tsv)."""
    print(hashlib.sha256(read_dat(a)).hexdigest())


# ============================================================================================ main

def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest='cmd', required=True)
    p = sub.add_parser('extract', help='game data -> hint-candidates.json (local, contains text)')
    p.add_argument('--gamedata', required=True, help='game dir (with _work/ or Data/*.vdf)')
    p.add_argument('--out', required=True, help='generated dir, e.g. ~/Dev/OpenGothic-dev/generated')
    p.add_argument('--dumps', help='dir with <WORLD>.tsv from dump-world (default <out>/dumps)')
    p.add_argument('--zones', help='mapzonedata.cpp (default: this repo)')
    p.add_argument('--gothic-dat', help='GOTHIC.DAT path instead of the lookup in --gamedata')
    p.add_argument('--ou', help='Ou.lsc path instead of the lookup in --gamedata')
    p.set_defaults(func=cmd_extract)
    p = sub.add_parser('ai-batch', help='candidates -> batch files for the AI pass')
    p.add_argument('--in', dest='input', required=True)
    p.add_argument('--out', required=True)
    p.add_argument('--size', type=int, default=40)
    p.set_defaults(func=cmd_ai_batch)
    p = sub.add_parser('merge', help='candidates + AI answers -> hints-review.json')
    p.add_argument('--candidates', required=True)
    p.add_argument('--ai', help='dir with answers*.jsonl (may be empty or missing)')
    p.add_argument('--out', required=True)
    p.add_argument('--overrides', help='hints-overrides.json (local): corrections that win over AI and automatic match')
    p.set_defaults(func=cmd_merge)
    p = sub.add_parser('stats', help='counts from hints-review.json, without game text')
    p.add_argument('--in', dest='input', required=True)
    p.add_argument('--table', help='a hints.tsv to count as well')
    p.set_defaults(func=cmd_stats)
    p = sub.add_parser('review-sheet', help='hints-review.json -> local HTML review page')
    p.add_argument('--in', dest='input', required=True)
    p.add_argument('--out', required=True)
    p.set_defaults(func=cmd_review_sheet)
    p = sub.add_parser('build-table', help='review + decisions -> hints.tsv (ids only)')
    p.add_argument('--review', required=True)
    p.add_argument('--decisions', required=True)
    p.add_argument('--out', required=True)
    p.add_argument('--force', action='store_true', help='build even if the decisions are for another GOTHIC.DAT')
    p.set_defaults(func=cmd_build_table)
    p = sub.add_parser('link-quests', help='add the quests of each hint to a hints.tsv (ids and checksums only)')
    p.add_argument('--table', required=True)
    p.add_argument('--gamedata', required=True)
    p.add_argument('--gothic-dat', help='GOTHIC.DAT path instead of the lookup in --gamedata')
    p.add_argument('--out', help='default: --table, which is replaced')
    p.set_defaults(func=cmd_link_quests)
    p = sub.add_parser('link-notes', help='add the people of the journal topics to a hints.tsv (ids only)')
    p.add_argument('--table', required=True)
    p.add_argument('--gamedata', required=True)
    p.add_argument('--dumps', required=True, help='dir with <WORLD>.tsv from dump-world')
    p.add_argument('--gothic-dat', help='GOTHIC.DAT path instead of the lookup in --gamedata')
    p.add_argument('--zones', help='mapzonedata.cpp (default: this repo)')
    p.add_argument('--overrides', help='note-overrides.json (local): corrections that win over the automatic links')
    p.add_argument('--survey', help='also write every entry with its targets to this file (local, contains text)')
    p.add_argument('--out', help='default: --table, which is replaced')
    p.set_defaults(func=cmd_link_notes)
    p = sub.add_parser('dat-sha', help='print the SHA-256 of the GOTHIC.DAT in --gamedata')
    p.add_argument('--gamedata', required=True)
    p.add_argument('--gothic-dat', help='GOTHIC.DAT path instead of the lookup in --gamedata')
    p.set_defaults(func=cmd_dat_sha)
    a = ap.parse_args(argv)
    if getattr(a, 'size', 1) < 1:
        ap.error('--size must be at least 1')
    a.func(a)


if __name__ == '__main__':
    main()
