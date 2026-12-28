"""Unit tests of tools/dev/gen-hints.py on synthetic fixtures only (no game data, no game text).

  python3 -I -B -m unittest discover -s tools/dev/tests      (or: cd tools/dev/tests && python3 -I -B -m unittest)
"""

import importlib.util
import io
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from contextlib import redirect_stdout
from types import SimpleNamespace

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location('gen_hints', os.path.join(HERE, '..', 'gen-hints.py'))
gh = importlib.util.module_from_spec(spec)
sys.dont_write_bytecode = True   # no __pycache__ next to the tool
spec.loader.exec_module(gh)

# ---------------------------------------------------------------------------------------- synthetic DAT


class DatBuilder:
    """Writes a tiny GOTHIC.DAT-like binary: symbols + bytecode, the layout gen-hints.parse_dat reads."""

    def __init__(self):
        self.syms = []      # dict(name, type, flags, count, value, parent, body)
        self.index = {}
        self.strings = 0

    def sym(self, name, typ, flags=0, count=1, value=None, parent=-1, body=None):
        self.index[name] = len(self.syms)
        self.syms.append(dict(name=name, type=typ, flags=flags, count=count, value=value, parent=parent, body=body))
        return self.index[name]

    def string(self, text):
        self.strings += 1
        return self.sym('\xff%d' % (10000 + self.strings), gh.T_STRING, gh.F_CONST, 1, [text])

    def build(self):
        code = bytearray()
        addr = {}
        for i, s in enumerate(self.syms):
            if s['body'] is not None:
                addr[i] = len(code)
                for op in s['body']:
                    code += op
                code.append(gh.OP_RSR)
        out = bytearray(b'\x32')
        out += struct.pack('<I', len(self.syms))
        out += b''.join(struct.pack('<I', i) for i in range(len(self.syms)))
        for i, s in enumerate(self.syms):
            out += struct.pack('<I', 1) + s['name'].encode('cp1252') + b'\n'
            out += struct.pack('<II', 0, s['count'] | (s['type'] << 12) | (s['flags'] << 16))
            out += struct.pack('<5I', 0, 0, 0, 0, 0)
            if not s['flags'] & gh.F_MEMBER:
                if s['type'] == gh.T_INT:
                    out += struct.pack('<%di' % s['count'], *(s['value'] or [0] * s['count']))
                elif s['type'] == gh.T_STRING:
                    out += b''.join(v.encode('cp1252') + b'\n' for v in (s['value'] or [''] * s['count']))
                elif s['type'] == gh.T_CLASS:
                    out += struct.pack('<i', 0)
                elif s['type'] in (gh.T_FUNC, gh.T_PROTO, gh.T_INST):
                    out += struct.pack('<i', addr.get(i, -1))
            out += struct.pack('<i', s['parent'])
        out += struct.pack('<I', len(code)) + code
        return bytes(out)


def pushi(v):
    return bytes([gh.OP_PUSHI]) + struct.pack('<i', v)


def pushv(i):
    return bytes([gh.OP_PUSHV]) + struct.pack('<i', i)


def pushvi(i):
    return bytes([gh.OP_PUSHVI]) + struct.pack('<i', i)


def be(i):
    return bytes([gh.OP_BE]) + struct.pack('<i', i)


def op(o):
    return bytes([o])


def make_script():
    """A made-up mini game: one NPC (Zorbo) with a routine, an info with a where-question, a choice, a quest
    log entry, a monster (Snapper) spawned near his home and a mission item."""
    b = DatBuilder()
    T = gh
    c_info = b.sym('C_INFO', T.T_CLASS)
    i_npc = b.sym('C_INFO.NPC', T.T_INT, T.F_MEMBER, parent=c_info)
    i_inf = b.sym('C_INFO.INFORMATION', T.T_FUNC, T.F_MEMBER, parent=c_info)
    i_desc = b.sym('C_INFO.DESCRIPTION', T.T_STRING, T.F_MEMBER, parent=c_info)
    c_npc = b.sym('C_NPC', T.T_CLASS)
    n_name = b.sym('C_NPC.NAME', T.T_STRING, T.F_MEMBER, parent=c_npc)
    n_guild = b.sym('C_NPC.GUILD', T.T_INT, T.F_MEMBER, parent=c_npc)
    n_rtn = b.sym('C_NPC.DAILY_ROUTINE', T.T_FUNC, T.F_MEMBER, parent=c_npc)
    c_item = b.sym('C_ITEM', T.T_CLASS)
    it_name = b.sym('C_ITEM.NAME', T.T_STRING, T.F_MEMBER, parent=c_item)
    gil_vlk = b.sym('GIL_VLK', T.T_INT, T.F_CONST, value=[1])
    gil_mon = b.sym('GIL_SNAPPER', T.T_INT, T.F_CONST, value=[40])
    ext = T.F_CONST | T.F_EXTERNAL
    ai_output = b.sym('AI_OUTPUT', T.T_FUNC, ext)
    ta_sit = b.sym('TA_SIT_BENCH', T.T_FUNC, ext)
    insert_npc = b.sym('WLD_INSERTNPC', T.T_FUNC, ext)
    log_entry = b.sym('B_LOGENTRY', T.T_FUNC, ext)
    add_choice = b.sym('INFO_ADDCHOICE', T.T_FUNC, ext)
    self_ = b.sym('SELF', T.T_INST)
    other = b.sym('OTHER', T.T_INST)
    # forward indexes of the code symbols (bodies set below)
    zorbo = b.sym('VLK_1_ZORBO', T.T_INST, T.F_CONST, parent=c_npc, body=[])
    rtn = b.sym('RTN_START_1', T.T_FUNC, T.F_CONST, body=[])
    snapper = b.sym('SNAPPER', T.T_INST, T.F_CONST, parent=c_npc, body=[])
    info = b.sym('DIA_ZORBO_WHERE', T.T_INST, T.F_CONST, parent=c_info, body=[])
    info_fn = b.sym('DIA_ZORBO_WHERE_INFO', T.T_FUNC, T.F_CONST, body=[])
    choice_fn = b.sym('DIA_ZORBO_WHERE_MORE', T.T_FUNC, T.F_CONST, body=[])
    startup = b.sym('STARTUP_NEWWORLD', T.T_FUNC, T.F_CONST, body=[])
    item = b.sym('ITMI_SHELLKEY_MIS', T.T_INST, T.F_CONST, parent=c_item, body=[])

    s = b.string
    b.syms[zorbo]['body'] = [pushv(s('Zorbo')), pushv(n_name), op(T.OP_MOVS), pushv(gil_vlk), pushv(n_guild),
                             op(T.OP_MOVI), pushi(rtn), pushv(n_rtn), op(T.OP_MOVVF)]
    b.syms[rtn]['body'] = [pushvi(self_), pushi(8), pushi(0), pushi(20), pushi(0), pushv(s('TEST_WP_HOME')), be(ta_sit)]
    b.syms[snapper]['body'] = [pushv(s('Snapper')), pushv(n_name), op(T.OP_MOVS), pushv(gil_mon), pushv(n_guild),
                               op(T.OP_MOVI)]
    b.syms[info]['body'] = [pushi(zorbo), pushv(i_npc), op(T.OP_MOVI), pushi(info_fn), pushv(i_inf), op(T.OP_MOVVF),
                            pushv(s('Where can I find the shells?')), pushv(i_desc), op(T.OP_MOVS)]
    b.syms[info_fn]['body'] = [
        pushvi(other), pushvi(self_), pushv(s('DIA_ZORBO_WHERE_15_00')), be(ai_output),
        pushvi(self_), pushvi(other), pushv(s('DIA_ZORBO_WHERE_07_01')), be(ai_output),
        pushvi(self_), pushvi(other), pushv(s('DIA_ZORBO_WHERE_07_02')), be(ai_output),
        pushv(s('Shell business')), pushv(s('Zorbo hid the shells near Glimmer Cove.')), be(log_entry),
        pushi(info), pushv(s('Tell me more.')), pushi(choice_fn), be(add_choice)]
    b.syms[choice_fn]['body'] = [pushvi(self_), pushvi(other), pushv(s('DIA_ZORBO_WHERE_MORE_07_01')), be(ai_output)]
    b.syms[startup]['body'] = [pushi(snapper), pushv(s('TEST_WP_SPAWN')), be(insert_npc),
                               pushi(snapper), pushv(s('TEST_WP_FAR')), be(insert_npc)]
    b.syms[item]['body'] = [pushv(s('Shell Key')), pushv(it_name), op(T.OP_MOVS)]
    return b.build()


OU_LSC = """[% zCCSLib 0 0]
\t[% zCCSBlock 0 1]
\t\tblockName=string:DIA_ZORBO_WHERE_15_00
\t\t[% oCMsgConversation 0 2]
\t\t\ttext=string:Where are the shells?
\t\t[]
\t[]
\t[% zCCSBlock 0 3]
\t\tblockName=string:DIA_ZORBO_WHERE_07_01
\t\t[% oCMsgConversation 0 4]
\t\t\ttext=string:You will find them behind Glimmer Cove, at the Old Dock.
\t\t[]
\t[]
\t[% zCCSBlock 0 5]
\t\tblockName=string:DIA_ZORBO_WHERE_07_02
\t\t[% oCMsgConversation 0 6]
\t\t\ttext=string:And watch out for the snappers near my hut.
\t\t[]
\t[]
\t[% zCCSBlock 0 7]
\t\tblockName=string:DIA_ZORBO_WHERE_MORE_07_01
\t\t[% oCMsgConversation 0 8]
\t\t\ttext=string:I like turnips.
\t\t[]
\t[]
[]
"""

ZONES_CPP = r'''
// glimmer_cove: Glimmerbucht / Glimmer Cove
constexpr MapZones::Point NewworldGlimmerCove[] = {
  {0.f, 0.f}, {1000.f, 0.f}, {1000.f, 1000.f}, {0.f, 1000.f},
};
constexpr MapZones::Place NewworldGlimmerCovePlaces[] = {
  {"Alter Steg", "Old Dock", {500.f, 500.f}},
};

// pass: Pass / Pass
constexpr MapZones::Point OldworldPass[] = {
  {0.f, 0.f}, {50.f, 0.f}, {50.f, 50.f},
};

constexpr MapZones::Zone zoneTable[] = {
  {"newworld.zen", "glimmer_cove", "Gl\xC3\xBCmmer" "bucht", "Glimmer Cove",
   {500.f, 500.f}, NewworldGlimmerCove, NewworldGlimmerCovePlaces},
  {"oldworld.zen", "pass", "Pass", "Pass",
   {20.f, 20.f}, OldworldPass, std::span<const MapZones::Place>()},
};
'''

DUMP = ('W\tTEST_WP_HOME\t400\t0\t400\n'
        'W\tTEST_WP_SPAWN\t600\t0\t300\n'
        'W\tTEST_WP_FAR\t90000\t0\t90000\n'
        'V\t11\tFP_TEST_SPOT\t\t700\t0\t700\t0\t0\t0\t0\t0\t0\t\n'
        'V\t2\tITMI_SHELLKEY_MIS\t\t800\t0\t200\t0\t0\t0\t0\t0\t0\tKEY.3DS\n')


def read(path, encoding='utf-8'):
    with open(path, encoding=encoding) as f:
        return f.read()


def dump(obj, path):
    with open(path, 'w', encoding='utf-8') as f:
        json.dump(obj, f)


def run_quiet(fn, *args):
    buf = io.StringIO()
    with redirect_stdout(buf):
        fn(*args)
    return buf.getvalue()


class Fixture:
    def __init__(self, tmp):
        self.tmp = tmp
        self.dat = make_script()
        dumps = os.path.join(tmp, 'dumps')
        os.makedirs(dumps)
        with open(os.path.join(dumps, 'NEWWORLD.tsv'), 'w', encoding='latin-1') as f:
            f.write(DUMP)
        self.points, self.items = gh.read_dumps(dumps)
        self.zones = gh.parse_zones(ZONES_CPP)
        self.script = gh.Script(self.dat)
        self.ou = gh.parse_ou_lsc(OU_LSC)
        self.ex = gh.extract_script(self.script, self.ou)
        self.lookup = gh.build_lookup(self.ex, self.zones, self.points, self.items)
        self.cands, self.stats = gh.make_candidates(self.ex, self.ou, self.lookup)

    def write_candidates(self):
        path = os.path.join(self.tmp, 'hint-candidates.json')
        with open(path, 'w', encoding='utf-8') as f:
            json.dump(dict(schema=gh.SCHEMA, kind='hint-candidates', gothic_dat_sha256='ab' * 32,
                           candidates=self.cands, lookup=self.lookup), f)
        return path


# ---------------------------------------------------------------------------------------- tests


class ParserTests(unittest.TestCase):
    def test_dat_symbols_and_calls(self):
        s = gh.Script(make_script())
        self.assertIn('DIA_ZORBO_WHERE_INFO', s.by_name)
        self.assertEqual(s.by_name['GIL_VLK'].value, (1,))
        calls = [e for e in s.walk(s.by_name['DIA_ZORBO_WHERE_INFO']) if e[0] == 'call']
        self.assertEqual([c[1] for c in calls], ['AI_OUTPUT'] * 3 + ['B_LOGENTRY', 'INFO_ADDCHOICE'])
        self.assertEqual(calls[1][2][-1], ('s', 'DIA_ZORBO_WHERE_07_01'))
        self.assertEqual(calls[1][2][-3], ('v', 'SELF'))

    def test_instance_fields(self):
        s = gh.Script(make_script())
        d = gh.instance_fields(s, s.by_name['VLK_1_ZORBO'])
        self.assertEqual(d['NAME'], 'Zorbo')
        self.assertEqual(d['GUILD'], 'GIL_VLK')
        self.assertEqual(d['DAILY_ROUTINE'], 'RTN_START_1')
        i = gh.instance_fields(s, s.by_name['DIA_ZORBO_WHERE'])
        self.assertEqual((i['NPC'], i['INFORMATION']), ('VLK_1_ZORBO', 'DIA_ZORBO_WHERE_INFO'))

    def test_ou_lsc(self):
        ou = gh.parse_ou_lsc(OU_LSC)
        self.assertEqual(len(ou), 4)
        self.assertEqual(ou['DIA_ZORBO_WHERE_MORE_07_01'], 'I like turnips.')

    def test_zones_and_c_strings(self):
        z = gh.parse_zones(ZONES_CPP)
        self.assertEqual([(x['world'], x['id']) for x in z], [('newworld.zen', 'glimmer_cove'), ('oldworld.zen', 'pass')])
        self.assertEqual(z[0]['de'], 'Glümmerbucht')
        self.assertEqual(z[0]['places'][0]['key'], 'old_dock')
        self.assertEqual(len(z[0]['poly']), 4)
        self.assertEqual(gh.c_string('"Gro\\xC3\\x9F" "er" "\\"x\\""'), 'Großer"x"')
        idx = gh.ZoneIndex(z)
        self.assertEqual(idx.zone_at('newworld.zen', 400, 400), 'glimmer_cove')
        self.assertIsNone(idx.zone_at('newworld.zen', 4000, 400))

    def test_vdf_lookup(self):
        with tempfile.TemporaryDirectory() as tmp:
            os.makedirs(os.path.join(tmp, 'Data'))
            payload = b'hello dat'
            entries = [(b'SCRIPTS', 1, 0, 0x80000000 | 0x40000000), (b'GOTHIC.DAT', 0, len(payload), 0x40000000)]
            root = 296
            data_off = root + 80 * len(entries)
            cat = b''
            for name, off, size, typ in entries:
                cat += name.ljust(64, b' ') + struct.pack('<4I', data_off if size else off, size, typ, 0)
            head = b'test'.ljust(256, b' ') + b'PSVDSC_V2.00\r\n\r\n' + struct.pack('<6I', len(entries), 1, 0, len(payload), root, 80)
            with open(os.path.join(tmp, 'Data', 'Scripts.vdf'), 'wb') as f:
                f.write(head + cat + payload)
            data, src = gh.find_game_file(tmp, 'Scripts/_compiled/GOTHIC.DAT', 'GOTHIC.DAT')
            self.assertEqual(data, payload)
            self.assertTrue(src.endswith(':GOTHIC.DAT'))

    def test_log_ids(self):
        self.assertEqual(gh.fnv1a32(''), 0x811C9DC5)
        self.assertEqual(gh.fnv1a32('a'), 0xE40C292C)
        self.assertEqual(gh.log_hint_id('a'), 'LOG_E40C292C')


class MatcherTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.f = Fixture(self.tmp.name)

    def tearDown(self):
        self.tmp.cleanup()

    def test_lookup(self):
        lk = self.f.lookup
        self.assertEqual(lk['npcs']['VLK_1_ZORBO']['home']['zone'], 'glimmer_cove')
        self.assertEqual(lk['npcs']['VLK_1_ZORBO']['home']['wp'], 'TEST_WP_HOME')
        self.assertIn('monster:SNAPPER@TEST_WP_SPAWN', lk['spawns'])
        self.assertNotIn('SNAPPER', lk['npcs'])
        self.assertEqual(lk['items']['ITMI_SHELLKEY_MIS']['at'][0]['zone'], 'glimmer_cove')
        self.assertIn('FP_TEST_SPOT', lk['waypoints']['newworld.zen'])

    def test_candidates(self):
        by_id = {c['id']: c for c in self.f.cands}
        self.assertNotIn('DIA_ZORBO_WHERE_15_00', by_id)          # hero line: context only
        self.assertNotIn('DIA_ZORBO_WHERE_MORE_07_01', by_id)     # no place cue
        c = by_id['DIA_ZORBO_WHERE_07_01']
        self.assertEqual((c['speaker'], c['info'], c['context'], c['tier']), ('VLK_1_ZORBO', 'DIA_ZORBO_WHERE', 'info', 'A'))
        self.assertEqual(c['question'], 'Where are the shells?')
        keys = {t['key']: t['confidence'] for t in c['targets']}
        self.assertGreaterEqual(keys['zone:glimmer_cove'], gh.PROPOSE_MIN)
        self.assertIn('place:glimmer_cove/old_dock', keys)
        m = by_id['DIA_ZORBO_WHERE_07_02']
        self.assertEqual([t['key'] for t in m['targets']], ['monster:SNAPPER@TEST_WP_SPAWN'])  # near home, not the far one
        log = by_id[gh.log_hint_id('Zorbo hid the shells near Glimmer Cove.')]
        self.assertEqual((log['source'], log['speaker'], log['topic']), ('log', 'VLK_1_ZORBO', 'Shell business'))

    def test_world_preference(self):
        m = gh.Matcher(self.f.lookup)
        home_ow = dict(world='oldworld.zen', x=0, z=0, zone='pass', wp='X')
        _c, _m, t = m.match('The cove is beyond Glimmer Cove.', home_ow)
        other = t[0]['confidence']
        _c, _m, t = m.match('The cove is beyond Glimmer Cove.', None)
        self.assertGreaterEqual(t[0]['confidence'], gh.PROPOSE_MIN)
        self.assertLess(other, t[0]['confidence'])                # other world than the speaker's: lowered
        _c, _m, t = m.match('I like the cove.', None)
        self.assertEqual(t, [])


class PipelineTests(unittest.TestCase):
    def setUp(self):
        self.tmpd = tempfile.TemporaryDirectory()
        self.tmp = self.tmpd.name
        self.f = Fixture(self.tmp)
        self.cpath = self.f.write_candidates()

    def tearDown(self):
        self.tmpd.cleanup()

    def test_end_to_end(self):
        ai = os.path.join(self.tmp, 'ai')
        run_quiet(gh.cmd_ai_batch, SimpleNamespace(input=self.cpath, out=ai, size=2))
        batches = sorted(x for x in os.listdir(ai) if x.startswith('batch-'))
        self.assertEqual(len(batches), (len(self.f.cands) + 1) // 2)
        for x in ('PROMPT.md', 'keys.tsv', 'README.txt'):
            self.assertTrue(os.path.exists(os.path.join(ai, x)))
        first = json.loads(read(os.path.join(ai, batches[0])).split('\n')[0])
        self.assertTrue(all(k['key'] for k in first['keys']))
        # fake AI answers: one hint with a place, one rejected, one broken line
        with open(os.path.join(ai, 'answers-001.jsonl'), 'w', encoding='utf-8') as f:
            f.write(json.dumps(dict(id='DIA_ZORBO_WHERE_07_01', hint=True, targets=['place:glimmer_cove/old_dock', 'zone:nope'],
                                    note='place hint')) + '\n')
            f.write(json.dumps(dict(id='DIA_ZORBO_WHERE_07_02', hint=False, targets=[], note='vague')) + '\n')
            f.write('not json\n')
        review = os.path.join(self.tmp, 'hints-review.json')
        out = run_quiet(gh.cmd_merge, SimpleNamespace(candidates=self.cpath, ai=ai, out=review))
        self.assertIn('1 unreadable lines, 1 unknown target keys dropped', out)
        rv = json.loads(read(review))
        rows = {r['id']: r for r in rv['rows']}
        self.assertEqual(rows['DIA_ZORBO_WHERE_07_01']['proposal'], 'accept')
        self.assertEqual(rows['DIA_ZORBO_WHERE_07_01']['proposed'], [dict(key='place:glimmer_cove/old_dock', world='newworld.zen')])
        self.assertEqual(rows['DIA_ZORBO_WHERE_07_02']['proposal'], 'reject')
        log_id = gh.log_hint_id('Zorbo hid the shells near Glimmer Cove.')
        self.assertEqual(rows[log_id]['origin'], 'auto')

        html = os.path.join(self.tmp, 'hints-review.html')
        run_quiet(gh.cmd_review_sheet, SimpleNamespace(input=review, out=html))
        page = read(html, 'utf-8')
        self.assertIn('hints-decisions.json', page)
        self.assertIn('DIA_ZORBO_WHERE_07_01', page)
        self.assertNotIn('__DATA__', page)

        dec = dict(schema=gh.SCHEMA, kind='hints-decisions', gothic_dat_sha256='ab' * 32, decisions={
            'DIA_ZORBO_WHERE_07_01': dict(decision='accept', targets=[dict(key='place:glimmer_cove/old_dock', world='newworld.zen'),
                                                                     dict(key='zone:pass', world='oldworld.zen')]),
            'DIA_ZORBO_WHERE_07_02': dict(decision='reject', targets=[]),
            log_id: dict(decision='accept'),   # no targets given: the proposed ones
        })
        dpath = os.path.join(self.tmp, 'hints-decisions.json')
        dump(dec, dpath)
        table = os.path.join(self.tmp, 'hints.tsv')
        run_quiet(gh.cmd_build_table, SimpleNamespace(review=review, decisions=dpath, out=table, force=False))
        schema, sha, trows = gh.read_table(table)
        self.assertEqual((schema, sha), (gh.SCHEMA, 'ab' * 32))
        self.assertEqual(trows, sorted([
            ('DIA_ZORBO_WHERE_07_01', 'dialog', 'newworld.zen', ['place:glimmer_cove/old_dock']),
            ('DIA_ZORBO_WHERE_07_01', 'dialog', 'oldworld.zen', ['zone:pass']),
            (log_id, 'log', 'newworld.zen', ['zone:glimmer_cove', 'npc:VLK_1_ZORBO']),
        ]))
        text = read(table, 'ascii')
        self.assertNotIn('Glimmer Cove', text)                    # ids only
        self.assertNotIn('shells', text)

    def test_merge_without_ai_and_sha_guard(self):
        review = os.path.join(self.tmp, 'r.json')
        run_quiet(gh.cmd_merge, SimpleNamespace(candidates=self.cpath, ai=os.path.join(self.tmp, 'missing'), out=review))
        rv = json.loads(read(review))
        self.assertTrue(all(r['origin'] == 'auto' for r in rv['rows']))
        self.assertIn('review', {r['proposal'] for r in rv['rows']})
        dpath = os.path.join(self.tmp, 'd.json')
        dump(dict(schema=gh.SCHEMA, kind='hints-decisions', gothic_dat_sha256='cd' * 32, decisions={}), dpath)
        with self.assertRaises(SystemExit):
            run_quiet(gh.cmd_build_table, SimpleNamespace(review=review, decisions=dpath, out=os.path.join(self.tmp, 't.tsv'), force=False))

    def test_review_sheet_escapes_script_end(self):
        review = dict(schema=gh.SCHEMA, kind='hints-review', gothic_dat_sha256='ab' * 32, keys=[],
                      rows=[dict(id='X_01', source='dialog', tier='A', speaker='', speaker_name='', home_world=None,
                                 title='', question='', text='</script><b>', topic='', auto=[], ai=None, origin='auto',
                                 proposal='review', proposed=[])])
        rp, hp = os.path.join(self.tmp, 'r.json'), os.path.join(self.tmp, 'r.html')
        dump(review, rp)
        run_quiet(gh.cmd_review_sheet, SimpleNamespace(input=rp, out=hp))
        page = read(hp, 'utf-8')
        self.assertEqual(page.count('</script>'), 2)               # only the page's own two script ends

    def test_review_sheet_data_survives_markup(self):
        text = 'a <!-- b <script> </script> <\\ c'
        review = dict(schema=gh.SCHEMA, kind='hints-review', gothic_dat_sha256='ab' * 32, keys=[],
                      rows=[dict(id='X_01', source='dialog', proposal='review', proposed=[], text=text)])
        rp, hp = os.path.join(self.tmp, 'r.json'), os.path.join(self.tmp, 'r.html')
        dump(review, rp)
        run_quiet(gh.cmd_review_sheet, SimpleNamespace(input=rp, out=hp))
        data = re.search(r'<script id="data" type="application/json">(.*?)</script>', read(hp, 'utf-8'), re.S).group(1)
        self.assertNotIn('<', data)
        self.assertEqual(json.loads(data)['rows'][0]['text'], text)

    def test_table_format(self):
        p = os.path.join(self.tmp, 'h.tsv')
        gh.write_table(p, 'ef' * 32, [('A_01', 'dialog', 'newworld.zen', ['zone:x', 'npc:Y'])])
        lines = read(p, 'ascii').split('\n')
        self.assertEqual(lines[0], '# opengothic-hints v1 gothic_dat_sha256=' + 'ef' * 32)
        self.assertEqual(lines[1], 'hint_id\tsource\tworld\ttargets')
        self.assertEqual(lines[2], 'A_01\tdialog\tnewworld.zen\tzone:x\tnpc:Y')



class SafetyTests(unittest.TestCase):
    """Review fixes: atomic writes, strict ids and keys, no output over an input, clean sheet decisions."""

    def setUp(self):
        self.tmpd = tempfile.TemporaryDirectory()
        self.tmp = self.tmpd.name

    def tearDown(self):
        self.tmpd.cleanup()

    def test_atomic_write_keeps_old_file_on_failure(self):
        p = os.path.join(self.tmp, 'hints.tsv')
        gh.write_table(p, 'ab' * 32, [('A_01', 'dialog', 'newworld.zen', ['zone:x'])])
        before = read(p, 'ascii')
        self.assertEqual(os.listdir(self.tmp), ['hints.tsv'])            # no .tmp left behind
        with self.assertRaises(ValueError):                              # invalid row: nothing written
            gh.write_table(p, 'ab' * 32, [('A_01', 'dialog', 'mars.zen', ['zone:x'])])
        self.assertEqual(read(p, 'ascii'), before)
        real_replace = gh.os.replace
        gh.os.replace = lambda *a: (_ for _ in ()).throw(OSError('simulated crash'))
        try:
            with self.assertRaises(OSError):
                gh.write_table(p, 'cd' * 32, [('B_01', 'log', 'oldworld.zen', ['wp:X'])])
        finally:
            gh.os.replace = real_replace
        self.assertEqual(read(p, 'ascii'), before)                       # the old table is intact

    def test_strict_keys_ids_sources_worlds(self):
        self.assertTrue(gh.KEY_RE.fullmatch('place:city/old_dock'))
        for bad in ('zone:x\n', 'zone:x ', 'zone:\u00e9', 'npc:abc', 'monster:A@', 'item:A\tB', 'zone:x\tnpc:Y'):
            self.assertIsNone(gh.KEY_RE.fullmatch(bad), bad)
        self.assertIsNone(gh.ID_RE.fullmatch('DIA_A_01\n'))
        self.assertIsNone(gh.ID_RE.fullmatch('DIA_\u00c4_01'))
        keys = [['zone:x', 'newworld.zen', 'X'], ['zone:y', 'mars.zen', 'Y']]
        rows = [dict(id='A_01', source='dialog', home_world=None, proposed=[]),
                dict(id='B_01', source='Dia log', home_world=None, proposed=[]),
                dict(id='C_01', source='dialog', home_world=None, proposed=[]),
                dict(id='D_01\n', source='dialog', home_world=None, proposed=[])]
        dec = {'A_01': dict(decision='accept', targets=[dict(key='zone:x', world='newworld.zen')]),
               'B_01': dict(decision='accept', targets=[dict(key='zone:x', world='newworld.zen')]),
               'C_01': dict(decision='accept', targets=[dict(key='zone:y', world='mars.zen')]),
               'D_01\n': dict(decision='accept', targets=[dict(key='zone:x', world='newworld.zen')])}
        out, problems = gh.build_rows(dict(keys=keys, rows=rows), dec)
        self.assertEqual(out, [('A_01', 'dialog', 'newworld.zen', ['zone:x'])])
        self.assertEqual(sorted({x.split(':')[0] for x in problems}), ["'D_01\\n'", 'B_01', 'C_01'])
        p = os.path.join(self.tmp, 't.tsv')
        with open(p, 'w', encoding='ascii') as f:
            f.write(gh.table_header('ab' * 32) + 'A_01\tdialog\tmars.zen\tzone:x\n')
        with self.assertRaises(ValueError):
            gh.read_table(p)
        with self.assertRaises(ValueError):
            gh.table_text('AB' * 32, [])

    def test_refuse_output_over_input(self):
        f = Fixture(self.tmp)
        cpath = f.write_candidates()
        review = os.path.join(self.tmp, 'r.json')
        run_quiet(gh.cmd_merge, SimpleNamespace(candidates=cpath, ai=None, out=review))
        link = os.path.join(self.tmp, 'link.json')
        os.symlink(cpath, link)
        size = os.path.getsize(cpath)
        batch = os.path.join(self.tmp, 'batch-001.jsonl')
        with open(batch, 'w', encoding='utf-8') as fh:
            fh.write('{}\n')
        cases = [
            (gh.cmd_merge, SimpleNamespace(candidates=cpath, ai=None, out=cpath)),
            (gh.cmd_merge, SimpleNamespace(candidates=cpath, ai=None, out=link)),          # same file through a link
            (gh.cmd_review_sheet, SimpleNamespace(input=review, out=review)),
            (gh.cmd_build_table, SimpleNamespace(review=review, decisions=review, out=review, force=False)),
            (gh.cmd_ai_batch, SimpleNamespace(input=cpath, out=cpath, size=40)),
            (gh.cmd_ai_batch, SimpleNamespace(input=batch, out=self.tmp, size=40)),                 # would delete its input
            (gh.cmd_extract, SimpleNamespace(gamedata=self.tmp, out=self.tmp, dumps=None, zones=None, gothic_dat=None, ou=None)),
        ]
        for fn, args in cases:
            with self.assertRaises(SystemExit, msg=fn.__name__) as cm:
                run_quiet(fn, args)
            self.assertIn('refusing to write', str(cm.exception))
        self.assertEqual(os.path.getsize(cpath), size)

    def test_dat_sha(self):
        p = os.path.join(self.tmp, 'GOTHIC.DAT')
        with open(p, 'wb') as f:
            f.write(make_script())
        out = run_quiet(gh.cmd_dat_sha, SimpleNamespace(gamedata=self.tmp, gothic_dat=p))
        import hashlib
        self.assertEqual(out.strip(), hashlib.sha256(make_script()).hexdigest())

    @unittest.skipUnless(shutil.which('node'), 'node not installed')
    def test_review_sheet_cleans_decisions(self):
        js = re.search(r'// <clean-decisions>.*?// </clean-decisions>', gh.REVIEW_HTML, re.S).group(0)
        raw = {'A': {'decision': 'accept', 'targets': ['zone:x newworld.zen', 5, 'bad', {'key': 'k'}]},
               'B': {'decision': 'reject'}, 'C': {'decision': ''}, 'D': {'decision': 'maybe'},
               'E': {'decision': 1}, 'F': 'accept', 'G': None, 'H': {'targets': []}}
        prog = js + '\nprocess.stdout.write(JSON.stringify(cleanDecisions(JSON.parse(process.argv[1]))));' \
                    '\nprocess.stdout.write("|" + JSON.stringify(cleanDecisions([1])) + JSON.stringify(cleanDecisions("x")));'
        res = subprocess.run(['node', '-e', prog, json.dumps(raw)], capture_output=True, text=True, timeout=60)
        self.assertEqual(res.returncode, 0, res.stderr)
        got, rest = res.stdout.split('|')
        self.assertEqual(json.loads(got), {'A': {'decision': 'accept', 'targets': ['zone:x newworld.zen']},
                                           'B': {'decision': 'reject'}, 'C': {'decision': ''}})
        self.assertEqual(rest, '{}{}')
        self.assertIn('cleanDecisions(JSON.parse(localStorage', gh.REVIEW_HTML)
        self.assertIn('Object.assign(dec, cleanDecisions(conv))', gh.REVIEW_HTML)

    def test_log_rule(self):
        def row(rid, source, proposal, *targets):
            return dict(id=rid, source=source, proposal=proposal, proposed=[dict(key=k, world=w) for k, w in targets])
        nw, ow = 'newworld.zen', 'oldworld.zen'
        rows = [row('D_1', 'dialog', 'accept', ('npc:A', nw), ('place:cove/dock', nw)),
                row('D_2', 'dialog', 'accept', ('zone:wood', nw)),
                row('D_3', 'dialog', 'reject', ('npc:REJECTED', nw)),
                row('L_SAME', 'log', 'accept', ('npc:A', nw)),
                row('L_PLACE_ZONE', 'log', 'accept', ('zone:cove', nw)),          # covered by the dialog place
                row('L_NARROWER', 'log', 'accept', ('place:wood/hut', nw)),       # a dialog zone does not cover a place
                row('L_OTHER_WORLD', 'log', 'accept', ('npc:A', ow)),
                row('L_ZONE_OTHER_WORLD', 'log', 'accept', ('zone:cove', ow)),
                row('L_ONE_NEW', 'log', 'accept', ('npc:A', nw), ('npc:B', nw)),
                row('L_REJECTED_DIALOG', 'log', 'accept', ('npc:REJECTED', nw)),
                row('L_NONE', 'log', 'reject')]
        self.assertEqual(gh.useful_logs(rows), {'L_NARROWER', 'L_OTHER_WORLD', 'L_ZONE_OTHER_WORLD', 'L_ONE_NEW',
                                                'L_REJECTED_DIALOG'})

    def test_review_sheet_page_controls(self):
        base = dict(tier='A', speaker='', speaker_name='', home_world=None, title='', question='', text='t', topic='',
                    auto=[], ai=None, origin='auto', proposal='accept', proposed=[dict(key='npc:A', world='newworld.zen')])
        review = dict(schema=gh.SCHEMA, kind='hints-review', gothic_dat_sha256='ab' * 32, keys=[],
                      rows=[dict(base, id='LOG_A', source='log'), dict(base, id='D_A', source='dialog')])
        rp, hp = os.path.join(self.tmp, 'r.json'), os.path.join(self.tmp, 'r.html')
        dump(review, rp)
        run_quiet(gh.cmd_review_sheet, SimpleNamespace(input=rp, out=hp))
        page = read(hp, 'utf-8')
        data = json.loads(re.search(r'<script id="data" type="application/json">(.*?)</script>', page, re.S).group(1))
        self.assertEqual({r['id']: r.get('useful') for r in data['rows']}, {'LOG_A': False, 'D_A': None})
        for needle in ('data-copy="key"', 'data-copy="text"', 'c copy key',
                       'e.metaKey || e.ctrlKey || e.altKey', '<option value="main" selected>',
                       # stored decisions must survive regeneration: storage key and export format
                       "const STORE = 'og-hints-decisions:' + D.gothic_dat_sha256;",
                       "kind: 'hints-decisions', gothic_dat_sha256: D.gothic_dat_sha256, decisions: {}",
                       'out.decisions[id] = {decision: d.decision, targets: toExport(d.targets || [])};'):
            self.assertIn(needle, page)

    def node(self, block, prog):
        js = re.search(r'// <%s>.*?// </%s>' % (block, block), gh.REVIEW_HTML, re.S).group(0)
        res = subprocess.run(['node', '-e', js + prog], capture_output=True, text=True, timeout=60)
        self.assertEqual(res.returncode, 0, res.stderr)
        return json.loads(res.stdout)

    @unittest.skipUnless(shutil.which('node'), 'node not installed')
    def test_review_sheet_source_filter(self):
        got = self.node('source-filter', '''
const rows = [{id: 'l1', source: 'log', useful: true}, {id: 'd1', source: 'dialog'}, {id: 'l2', source: 'log', useful: false},
              {id: 'd2', source: 'dialog'}];
const none = {source: 'log', useful: false, proposal: 'none'}, rej = {source: 'log', useful: false, proposal: 'reject'};
const res = ['main', '', 'dialog', 'log'].map(s => dialogsFirst(rows.filter(r => inSource(r, s, false, false))).map(r => r.id));
res.push([inSource(rej, 'main', false, false), inSource(rej, 'main', true, false), inSource(rej, 'main', false, true),
          inSource(none, 'main', false, false), inSource(none, 'main', false, true)]);
process.stdout.write(JSON.stringify(res));''')
        self.assertEqual(got, [['d1', 'd2', 'l1'], ['d1', 'd2', 'l1', 'l2'], ['d1', 'd2'], ['l1', 'l2'],
                               [False, True, False, False, True]])   # hidden unless decided or explicitly included

    @unittest.skipUnless(shutil.which('node'), 'node not installed')
    def test_review_sheet_copy_fallback(self):
        got = self.node('copy-text', '''
const log = [];
let exec = true, focused = {focus: () => log.push('refocus')};
globalThis.document = {
  activeElement: focused,
  getSelection: () => ({rangeCount: 1, getRangeAt: () => 'range', removeAllRanges: () => {}, addRange: r => log.push('restore ' + r)}),
  createElement: () => ({style: {}, setAttribute() {}, focus() {}, select() {}, remove() { log.push('remove'); }}),
  body: {appendChild: ta => log.push('append ' + ta.value)},
  execCommand: c => { log.push(c); if (exec === 'throw') throw new Error('no'); return exec; },
};
const setClipboard = v => Object.defineProperty(globalThis, 'navigator', {value: {clipboard: v}, configurable: true});
(async () => {
  const res = [];
  setClipboard({writeText: s => { log.push('api ' + s); return Promise.resolve(); }});
  res.push(await copyText('<a & "b">'));
  setClipboard({writeText: () => Promise.reject(new Error('denied'))});
  res.push(await copyText('two'));
  setClipboard(undefined);
  exec = false; res.push(await copyText('three'));
  exec = 'throw'; res.push(await copyText('four'));
  process.stdout.write(JSON.stringify([res, log]));
})();''')
        res, log = got
        self.assertEqual(res, [True, True, False, False])
        self.assertEqual(log[0], 'api <a & "b">')                       # unescaped, no textarea when the API works
        self.assertEqual(log[1:6], ['append two', 'copy', 'remove', 'refocus', 'restore range'])
        self.assertEqual(log.count('remove'), 3)                        # the textarea is removed on failure too

    @unittest.skipUnless(shutil.which('node'), 'node not installed')
    def test_review_sheet_keys_and_focus(self):
        """Runs the page's whole script against a minimal DOM stub and drives its real click and key handlers."""
        script = re.search(r'<script>\n(.*)</script>', gh.REVIEW_HTML, re.S).group(1)
        rows = [dict(id='D_%d' % i, source='dialog', tier='A', speaker_name='', home_world=None, title='', question='',
                     text='line %d' % i, topic='', auto=[], ai=None, proposal='accept', proposed=[]) for i in range(4)]
        data = json.dumps(dict(schema=gh.SCHEMA, gothic_dat_sha256='ab' * 32, rows=rows, keys=[]))
        stub = '''
const handlers = {}, els = {}, copied = [], res = {};
let builds = 0, trs = [];
const el = id => els[id] || (els[id] = {id, value: '', textContent: '', checked: false, appendChild() {}, click() {}});
const classes = () => { const s = new Set(); return {contains: c => s.has(c), toggle: (c, on) => on ? s.add(c) : s.delete(c)}; };
Object.defineProperty(el('rows'), 'innerHTML', {set(h) {
  builds++;
  trs = (h.match(/<tr /g) || []).map((_, i) => ({dataset: {i: String(i)}, classList: classes()}));
}});
el('rows').querySelector = () => null;
for (const id of ['fWorld', 'fSource', 'fState', 'fAll', 'fText']) globalThis[id] = el(id);
el('fSource').value = 'main';                                        // "Show" stays on all rows
el('data').textContent = %s;
globalThis.localStorage = {getItem: () => null, setItem() {}};
Object.defineProperty(globalThis, 'navigator', {value: {clipboard: {writeText: s => (copied.push(s), Promise.resolve())}}, configurable: true});
globalThis.document = {getElementById: el, createElement: () => ({}), querySelector: () => null,
  querySelectorAll: () => trs, addEventListener: (n, f) => { handlers[n] = f; }};
''' % json.dumps(data)
        drive = '''
const button = (i, dataset) => ({tagName: 'BUTTON', dataset, classList: classes(),
  closest: () => i === null ? null : trs[i]});
const body = {tagName: 'BODY', dataset: {}, classList: classes(), closest: () => null};
const key = (k, target, more) => handlers.keydown(Object.assign({key: k, target, preventDefault() {}}, more));
const decided = () => Object.keys(dec);
const copyBtn = button(0, {copy: 'key'});
const before = builds;
handlers.click({target: copyBtn});
res.rebuiltOnCopy = builds - before;                                  // a rebuild would drop the button's focus
key('Enter', copyBtn);
res.enterOnCopy = decided();
key('Enter', button(null, {}));                                       // Export / Import
res.enterOnExport = decided();
for (const k of ['Enter', 'a', 'r']) key(k, body, {repeat: true});
res.held = decided();
key('c', button(2, {d: 'accept'}));
key('C', button(3, {copy: 'key'}), {shiftKey: true});
key('C', body);                                                       // Caps Lock without Shift: the key
key('c', body, {shiftKey: true});                                     // Caps Lock with Shift: the text
res.copied = copied;
key('r', button(1, {copy: 'text'}));
res.rowKey = decided();
process.stdout.write(JSON.stringify(res));
'''
        res = subprocess.run(['node', '-e', stub + script + drive], capture_output=True, text=True, timeout=60)
        self.assertEqual(res.returncode, 0, res.stderr)
        self.assertEqual(json.loads(res.stdout), dict(rebuiltOnCopy=0, enterOnCopy=[], enterOnExport=[], held=[],
                                                      copied=['D_0', 'D_2', 'line 3', 'D_3', 'line 3'], rowKey=['D_1']))


class OverrideTests(unittest.TestCase):
    def setUp(self):
        self.tmpd = tempfile.TemporaryDirectory()
        self.tmp = self.tmpd.name
        self.cpath = Fixture(self.tmp).write_candidates()

    def tearDown(self):
        self.tmpd.cleanup()

    def merge(self, name, overrides=None):
        out = os.path.join(self.tmp, name)
        args = SimpleNamespace(candidates=self.cpath, ai=None, out=out, overrides=overrides)
        return out, run_quiet(gh.cmd_merge, args)

    def overrides(self, entries, sha='ab' * 32):
        path = os.path.join(self.tmp, 'hints-overrides.json')
        dump(dict(schema=gh.SCHEMA, kind='hints-overrides', gothic_dat_sha256=sha, overrides=entries), path)
        return path

    def test_overrides_win_and_are_validated(self):
        plain, _ = self.merge('plain.json')
        rows = json.loads(read(plain))['rows']
        hinted = [r['id'] for r in rows if r['proposal'] == 'review']
        self.assertGreaterEqual(len(hinted), 2)
        other = [r['id'] for r in rows if r['id'] not in hinted[:2]]
        dock = dict(key='place:glimmer_cove/old_dock', world='newworld.zen')
        path = self.overrides({
            hinted[0].lower(): dict(hint=True, note='made up', targets=[
                dock, dock, dict(key='zone:nope', world='newworld.zen'), dict(key='zone:pass', world='addonworld.zen'),
                dict(key='place:glimmer_cove/old_dock'), 'zone:pass']),
            hinted[1]: dict(hint=False, targets=[dock]),
            other[0]: dict(hint=True, targets=[dict(key='zone:nope', world='newworld.zen')]),
            'NO_SUCH_ID': dict(hint=True, targets=[dock]),
        })
        first, out = self.merge('a.json', path)
        second, _ = self.merge('b.json', path)
        self.assertEqual(read(first), read(second))
        self.assertIn('2 overrides applied, 1 ignored for lack of a valid target, 5 invalid targets dropped, '
                      '1 unknown ids: NO_SUCH_ID', out)
        got = {r['id']: r for r in json.loads(read(first))['rows']}
        self.assertEqual((got[hinted[0]]['proposal'], got[hinted[0]]['origin'], got[hinted[0]]['proposed']),
                         ('accept', 'override', [dock]))
        self.assertEqual(got[hinted[0]]['override_note'], 'made up')
        self.assertEqual((got[hinted[1]]['proposal'], got[hinted[1]]['proposed']), ('reject', []))
        for r in rows:                                               # every other row is as without overrides
            if r['id'] not in hinted[:2]:
                self.assertEqual(got[r['id']], r)
        self.assertEqual(sorted(got), sorted(r['id'] for r in rows))  # no ids added

    def test_empty_overrides_change_nothing(self):
        plain, _ = self.merge('plain.json')
        empty, _ = self.merge('empty.json', self.overrides({}))
        self.assertEqual(read(plain), read(empty))

    def test_overrides_guards(self):
        for path in (self.overrides({}, sha='cd' * 32), self.overrides({'X': dict(targets=[])}),
                     self.overrides({'X': dict(hint=True, targets='zone:pass')})):
            with self.assertRaises(SystemExit):
                self.merge('x.json', path)
        path = self.overrides({})
        with self.assertRaises(SystemExit) as cm:
            run_quiet(gh.cmd_merge, SimpleNamespace(candidates=self.cpath, ai=None, out=path, overrides=path))
        self.assertIn('refusing to write', str(cm.exception))

    def test_overrides_problems_name_id_and_key(self):
        plain, _ = self.merge('plain.json')
        hid = [r['id'] for r in json.loads(read(plain))['rows'] if r['proposal'] == 'review'][0]
        _, out = self.merge('a.json', self.overrides({
            hid: dict(hint=True, targets=[dict(key='zone:nope', world='newworld.zen'), 'zone:pass']),
            'NO_SUCH_ID': dict(hint=True)}))
        for line in ('%s: dropped invalid target zone:nope newworld.zen' % hid, '%s: dropped invalid target "zone:pass"' % hid,
                     '%s: entry ignored, no valid target' % hid, 'NO_SUCH_ID: entry ignored, unknown hint id'):
            self.assertIn('gen-hints: override ' + line, out)
        _, out = self.merge('b.json', self.overrides({
            hid: dict(hint=False, targets=[dict(key='zone:pass', world='oldworld.zen')])}))
        self.assertIn('%s: "hint" is false, its targets are not used' % hid, out)

    def stops(self, path):
        with self.assertRaises(SystemExit) as cm:
            self.merge('x.json', path)
        msg = str(cm.exception)
        self.assertTrue(msg.startswith('gen-hints: overrides '), msg)
        self.assertFalse(os.path.exists(os.path.join(self.tmp, 'x.json')))
        return msg

    def test_overrides_reject_misspelled_field_and_duplicates(self):
        self.assertIn('override X has unknown field target', self.stops(self.overrides({'X': dict(hint=True, target=[])})))
        self.assertIn('X appears twice', self.stops(self.overrides({'x': dict(hint=False), 'X': dict(hint=False)})))
        path = os.path.join(self.tmp, 'dup.json')
        with open(path, 'w', encoding='utf-8') as f:
            f.write('{"schema": 1, "kind": "hints-overrides", "gothic_dat_sha256": "%s", '
                    '"overrides": {"X": {"hint": false}, "X": {"hint": true}}}' % ('ab' * 32))
        self.assertIn('duplicate key "X"', self.stops(path))

    def test_overrides_unreadable_file_gives_a_message(self):
        self.assertIn('cannot be read', self.stops(os.path.join(self.tmp, 'missing.json')))
        self.assertIn('cannot be read', self.stops(self.tmp))                # a directory
        path = os.path.join(self.tmp, 'bad.json')
        for data in (b'{"schema": 1,', b'\xff\xfe'):
            with open(path, 'wb') as f:
                f.write(data)
            self.assertIn('cannot be read', self.stops(path))
        dump([], path)
        self.assertIn('not a hints-overrides file', self.stops(path))

    @unittest.skipUnless(shutil.which('node'), 'node not installed')
    def test_review_sheet_use_suggestion_can_be_undone(self):
        """Runs the page's whole script against a DOM stub: old and new are shown, `u` brings the old targets back."""
        script = re.search(r'<script>\n(.*)</script>', gh.REVIEW_HTML, re.S).group(1)
        rows = [dict(id='D_0', source='dialog', tier='A', speaker_name='', home_world=None, title='', question='', text='t',
                     topic='', auto=[], ai=None, origin='override', proposal='accept',
                     proposed=[dict(key='zone:new', world='w')])]
        data = json.dumps(dict(schema=gh.SCHEMA, gothic_dat_sha256='ab' * 32, rows=rows, keys=[]))
        stub = '''
const handlers = {}, els = {}, store = {}, res = {};
let html = '', trs = [];
const el = id => els[id] || (els[id] = {id, value: '', textContent: '', checked: false, appendChild() {}, click() {},
  classList: {toggle() {}, add() {}, remove() {}}});
const classes = () => ({contains: () => false, toggle() {}, add() {}, remove() {}});
Object.defineProperty(el('rows'), 'innerHTML', {set(h) { html = h; trs = (h.match(/<tr /g) || []).map((_, i) => ({dataset: {i: String(i)}, classList: classes()})); }});
el('rows').querySelector = () => null;
for (const id of ['fWorld', 'fSource', 'fState', 'fAll', 'fText']) globalThis[id] = el(id);
el('fState').value = 'new';
el('data').textContent = %s;
store['og-hints-decisions:' + 'ab'.repeat(32)] = JSON.stringify({D_0: {decision: 'reject', targets: ['zone:mine w']}});
globalThis.localStorage = {getItem: k => store[k] || null, setItem: (k, v) => { store[k] = v; }};
globalThis.document = {getElementById: el, createElement: () => ({}), querySelector: () => null,
  querySelectorAll: () => trs, addEventListener: (n, f) => { handlers[n] = f; }};
''' % json.dumps(data)
        drive = '''
const stored = () => JSON.parse(store['og-hints-decisions:' + D.gothic_dat_sha256]).D_0 || null;
res.shown = html.includes('yours: zone:mine w') && html.includes('suggested: zone:new w');
handlers.click({target: {tagName: 'BUTTON', dataset: {use: '1'}, classList: classes(), closest: () => trs[0]}});
res.used = stored();
res.rowStays = trs.length;
const key = k => handlers.keydown({key: k, target: {tagName: 'BODY', dataset: {}, classList: classes(), closest: () => null}, preventDefault() {}});
key('u');
res.restored = stored();
key('u');
res.cleared = stored();
process.stdout.write(JSON.stringify(res));
process.exit(0);
'''
        res = subprocess.run(['node', '-e', stub + script + drive], capture_output=True, text=True, timeout=60)
        self.assertEqual(res.returncode, 0, res.stderr)
        self.assertEqual(json.loads(res.stdout), dict(shown=True, rowStays=1, used=dict(decision='reject', targets=['zone:new w']),
                                                      restored=dict(decision='reject', targets=['zone:mine w']), cleared=None))

    def test_stats_counts_without_text(self):
        review, _ = self.merge('r.json')
        out = run_quiet(gh.cmd_stats, SimpleNamespace(input=review, table=None))
        self.assertEqual(json.loads(out)['rows'], len(json.loads(read(review))['rows']))
        self.assertNotIn('Glimmer Cove', out)

    @unittest.skipUnless(shutil.which('node'), 'node not installed')
    def test_review_sheet_new_suggestion(self):
        js = re.search(r'// <suggestion>.*?// </suggestion>', gh.REVIEW_HTML, re.S).group(0)
        prog = js + '''
const row = {origin: 'override', proposed: [{key: 'zone:a', world: 'w'}, {key: 'zone:b', world: 'w'}]};
const ai = Object.assign({}, row, {origin: 'ai'});
const old = {decision: 'reject', targets: ['zone:c w']};
process.stdout.write(JSON.stringify([newSuggestion(row, old), newSuggestion(ai, old), newSuggestion(row, undefined),
  newSuggestion(row, {decision: 'accept'}), newSuggestion(row, {decision: 'accept', targets: ['zone:b w', 'zone:a w']}),
  useSuggestion(row, old), old]));'''
        res = subprocess.run(['node', '-e', prog], capture_output=True, text=True, timeout=60)
        self.assertEqual(res.returncode, 0, res.stderr)
        self.assertEqual(json.loads(res.stdout), [True, False, False, False, False,
                                                  {'decision': 'reject', 'targets': ['zone:a w', 'zone:b w']},
                                                  {'decision': 'reject', 'targets': ['zone:c w']}])


def make_quest_script():
    """Made-up functions with quest log calls: own topic, two topics, a note, a callee, a choice, nothing."""
    b = DatBuilder()
    T = gh
    ext = T.F_CONST | T.F_EXTERNAL
    calls = {n: b.sym(n, T.T_FUNC, ext) for n in ('AI_OUTPUT', 'LOG_CREATETOPIC', 'LOG_SETTOPICSTATUS', 'B_LOGENTRY',
                                                  'INFO_ADDCHOICE')}
    consts = {n: b.sym(n, T.T_INT, T.F_CONST, value=[v]) for n, v in (('LOG_MISSION', 0), ('LOG_NOTE', 1),
                                                                      ('LOG_RUNNING', 1), ('LOG_SUCCESS', 2))}
    s = b.string

    def fn(name):
        return b.sym(name, T.T_FUNC, T.F_CONST, body=[])

    def say(line):
        return [pushv(s(line)), be(calls['AI_OUTPUT'])]

    def log(topic, entry):
        return [pushv(s(topic)), pushv(s(entry)), be(calls['B_LOGENTRY'])]

    def topic(call, name, const):
        return [pushv(s(name)), pushv(consts[const]), be(calls[call])]

    own, two, helper, caller, choice, none, late = (fn(n) for n in (
        'FN_OWN', 'FN_TWO', 'FN_HELPER', 'FN_CALLER', 'FN_CHOICE', 'FN_NONE', 'FN_LATE'))
    b.syms[own]['body'] = topic('LOG_CREATETOPIC', 'Shells', 'LOG_MISSION') + \
        topic('LOG_SETTOPICSTATUS', 'Shells', 'LOG_RUNNING') + say('OWN_01') + \
        [pushi(0), pushv(s('More')), pushi(choice), be(calls['INFO_ADDCHOICE'])]
    b.syms[two]['body'] = topic('LOG_CREATETOPIC', 'Turnips', 'LOG_MISSION') + log('Shells', 'By the dock.') + \
        log('Turnips', 'On the field.') + topic('LOG_CREATETOPIC', 'Traders', 'LOG_NOTE') + \
        log('Traders', 'Zorbo sells hats.') + say('TWO_01')
    # helper: called without arguments, right after a call that has some
    b.syms[helper]['body'] = log('Turnips', 'Ask again.')
    b.syms[caller]['body'] = say('CALLER_01') + [be(helper)]
    b.syms[choice]['body'] = say('CHOICE_01')
    b.syms[none]['body'] = say('NONE_01') + log('Traders', 'Zorbo sells boots.')
    b.syms[late]['body'] = say('LATE_01') + topic('LOG_SETTOPICSTATUS', 'Shells', 'LOG_SUCCESS')
    return b.build()


class QuestLinkTests(unittest.TestCase):
    def setUp(self):
        self.tmpd = tempfile.TemporaryDirectory()
        self.tmp = self.tmpd.name
        self.dat = os.path.join(self.tmp, 'GOTHIC.DAT')
        with open(self.dat, 'wb') as f:
            f.write(make_quest_script())
        self.sha = run_quiet(gh.cmd_dat_sha, SimpleNamespace(gamedata=self.tmp, gothic_dat=self.dat)).strip()
        self.table = os.path.join(self.tmp, 'hints.tsv')

    def tearDown(self):
        self.tmpd.cleanup()

    def link(self, out=None):
        return run_quiet(gh.cmd_link_quests,
                         SimpleNamespace(table=self.table, gamedata=self.tmp, gothic_dat=self.dat, out=out))

    def test_topics(self):
        self.assertEqual(gh.quest_topics(gh.Script(make_quest_script())), {
            'OWN_01': {'Shells'},
            'TWO_01': {'Shells', 'Turnips'},                 # a hint can belong to several quests; notes are none
            'CALLER_01': {'Turnips'},                        # logged by a function it calls
            'CHOICE_01': {'Shells'},                         # logged by the function that offers the choice
            gh.log_hint_id('By the dock.'): {'Shells'},      # a log entry: only the topic it is written to
            gh.log_hint_id('On the field.'): {'Turnips'},
            gh.log_hint_id('Ask again.'): {'Turnips'},
        })

    def test_link_keeps_the_rows(self):
        rows = [('CHOICE_01', 'dialog', 'newworld.zen', ['zone:x', 'npc:Y']), ('NONE_01', 'dialog', '*', ['item:Z']),
                ('TWO_01', 'dialog', 'newworld.zen', ['zone:x']), ('TWO_01', 'dialog', 'oldworld.zen', ['zone:y'])]
        gh.write_table(self.table, self.sha, rows)
        before = read(self.table, 'ascii')
        self.assertIn('2 of 3 hints belong to a quest, 1 do not', self.link())
        text = read(self.table, 'ascii')
        shells, turnips = '%08X' % gh.fnv1a32('Shells'), '%08X' % gh.fnv1a32('Turnips')
        self.assertEqual(text, before + '#quest\tCHOICE_01\t%s\n#quest\tTWO_01\t%s\n' % (
            shells, '\t'.join(sorted([shells, turnips]))))
        self.assertEqual(gh.read_table(self.table), (gh.SCHEMA, self.sha, rows))
        self.assertNotIn('Shells', text)                     # checksums only, no quest names
        self.link()                                          # again: the links are replaced, not added twice
        self.assertEqual(read(self.table, 'ascii'), text)

    def test_link_refuses_another_dat(self):
        gh.write_table(self.table, 'ab' * 32, [('OWN_01', 'dialog', '*', ['zone:x'])])
        before = read(self.table, 'ascii')
        with self.assertRaises(SystemExit):
            self.link()
        self.assertEqual(read(self.table, 'ascii'), before)


def make_note_script():
    """Made-up people (Zorbo in two worlds, Milla, Quinn and a generic 'Trader'), their dialogs and journal notes."""
    b = DatBuilder()
    T = gh
    c_info = b.sym('C_INFO', T.T_CLASS)
    i_npc = b.sym('C_INFO.NPC', T.T_INT, T.F_MEMBER, parent=c_info)
    i_inf = b.sym('C_INFO.INFORMATION', T.T_FUNC, T.F_MEMBER, parent=c_info)
    c_npc = b.sym('C_NPC', T.T_CLASS)
    n_name = b.sym('C_NPC.NAME', T.T_STRING, T.F_MEMBER, parent=c_npc)
    n_guild = b.sym('C_NPC.GUILD', T.T_INT, T.F_MEMBER, parent=c_npc)
    gil = b.sym('GIL_VLK', T.T_INT, T.F_CONST, value=[1])
    ext = T.F_CONST | T.F_EXTERNAL
    calls = {n: b.sym(n, T.T_FUNC, ext) for n in ('LOG_CREATETOPIC', 'B_LOGENTRY', 'INFO_ADDCHOICE', 'WLD_INSERTNPC')}
    kinds = {n: b.sym(n, T.T_INT, T.F_CONST, value=[v]) for n, v in (('LOG_MISSION', 0), ('LOG_NOTE', 1))}
    names = dict(TOPIC_TOWNTRADER='Town trade', TOPIC_SKILLS='Skills', TOPIC_SHELLS='Shells')
    for k, v in names.items():
        b.sym(k, T.T_STRING, T.F_CONST, value=[v])
    s = b.string

    def fn(name, *body):
        return b.sym(name, T.T_FUNC, T.F_CONST, body=list(body))

    def note(topic, entry):
        return [pushv(s(names[topic])), pushv(s(entry)), be(calls['B_LOGENTRY'])]

    npcs = {}
    spawns = {'STARTUP_NEWWORLD': [], 'STARTUP_ADDONWORLD': []}
    for inst, name, wp in (('NPC_ZORBO_A', 'Zorbo', 'TEST_WP_HOME'), ('NPC_ZORBO_B', 'Zorbo', 'TEST_WP_ISLE'),
                           ('NPC_ZORBO_C', 'Zorbo', None), ('NPC_MILLA', 'Milla', 'TEST_WP_HOME'),
                           ('NPC_QUINN', 'Quinn Reed', None), ('NPC_TRADER', 'Trader', 'TEST_WP_HOME'),
                           ('NPC_REED', 'Reed', 'TEST_WP_HOME')):
        npcs[inst] = b.sym(inst, T.T_INST, T.F_CONST, parent=c_npc, body=[
            pushv(s(name)), pushv(n_name), op(T.OP_MOVS), pushv(gil), pushv(n_guild), op(T.OP_MOVI)])
        if wp:
            spawns['STARTUP_ADDONWORLD' if wp == 'TEST_WP_ISLE' else 'STARTUP_NEWWORLD'] += [
                pushi(npcs[inst]), pushv(s(wp)), be(calls['WLD_INSERTNPC'])]
    for k, body in spawns.items():
        fn(k, *body)

    def dialog(inst, tag, body):
        f = fn('DIA_%s_%s_INFO' % (inst, tag), *body)
        return b.sym('DIA_%s_%s' % (inst, tag), T.T_INST, T.F_CONST, parent=c_info, body=[
            pushi(npcs[inst]), pushv(i_npc), op(T.OP_MOVI), pushi(f), pushv(i_inf), op(T.OP_MOVVF)])

    topics = [op_ for name, kind in (('TOPIC_TOWNTRADER', 'LOG_NOTE'), ('TOPIC_SKILLS', 'LOG_NOTE'),
                                     ('TOPIC_SHELLS', 'LOG_MISSION'))
              for op_ in (pushv(s(names[name])), pushv(kinds[kind]), be(calls['LOG_CREATETOPIC']))]
    own = fn('B_ZORBO_LATER', *note('TOPIC_SKILLS', 'Zorbo teaches juggling.'))
    shared = fn('B_LEARN', *note('TOPIC_SKILLS', 'Milla likes to juggle, too.'))
    fn('USE_BOOK', *note('TOPIC_SKILLS', 'Zorbo wrote a book.'))
    choice = fn('DIA_MILLA_MORE', *note('TOPIC_TOWNTRADER', 'Milla sells hats.'))
    dialog('NPC_ZORBO_A', 'A', topics + note('TOPIC_TOWNTRADER', 'Milla sells hats.') + note('TOPIC_SKILLS', 'Zorbo is rich.') +
           note('TOPIC_SHELLS', 'Milla has a shell.') + [be(shared), be(own)])
    dialog('NPC_ZORBO_B', 'B', note('TOPIC_SKILLS', 'Zorbo is rich.') + note('TOPIC_TOWNTRADER', 'Zorbo sells sand.'))
    info = dialog('NPC_MILLA', 'A', [be(shared)])
    b.syms[b.index['DIA_NPC_MILLA_A_INFO']]['body'] += [pushi(info), pushv(s('More')), pushi(choice),
                                                        be(calls['INFO_ADDCHOICE'])]
    dialog('NPC_TRADER', 'A', note('TOPIC_TOWNTRADER', 'The trader has zorbos and nails.') +
           note('TOPIC_SKILLS', 'I can count.') + note('TOPIC_SKILLS', 'Ask Zorbo or Milla.') +
           note('TOPIC_TOWNTRADER', 'Quinn Reed sells maps.'))
    dialog('NPC_REED', 'A', note('TOPIC_TOWNTRADER', "Reed sells nets at Milla's farm."))
    return b.build()


class NoteLinkTests(unittest.TestCase):
    EXPECTED = {
        'Milla sells hats.': [('newworld.zen', 'npc:NPC_MILLA')],              # the person named, not who tells it
        'Zorbo is rich.': [('addonworld.zen', 'npc:NPC_ZORBO_B'),              # one person, an instance per world
                           ('newworld.zen', 'npc:NPC_ZORBO_A')],
        'Zorbo sells sand.': [('addonworld.zen', 'npc:NPC_ZORBO_B')],          # only the instance that writes it
        'Zorbo teaches juggling.': [('newworld.zen', 'npc:NPC_ZORBO_A')],      # a function of one person's dialogs only
        'The trader has zorbos and nails.': [('newworld.zen', 'npc:NPC_TRADER')],   # generic name: the speaker's offer
        'Quinn Reed sells maps.': [('*', 'npc:NPC_QUINN')],                    # the longest name; no home: any world
        "Reed sells nets at Milla's farm.": [('newworld.zen', 'npc:NPC_REED')],     # several: the speaker
        # not linked: written by several people's dialogs or an item, naming nobody or several others, a mission
        'Milla likes to juggle, too.': [], 'Zorbo wrote a book.': [], 'I can count.': [], 'Ask Zorbo or Milla.': [],
    }

    def setUp(self):
        self.tmpd = tempfile.TemporaryDirectory()
        self.tmp = self.tmpd.name
        self.dat = os.path.join(self.tmp, 'GOTHIC.DAT')
        with open(self.dat, 'wb') as f:
            f.write(make_note_script())
        self.zones = os.path.join(self.tmp, 'zones.cpp')
        with open(self.zones, 'w', encoding='utf-8') as f:
            f.write(ZONES_CPP)
        self.dumps = os.path.join(self.tmp, 'dumps')
        os.makedirs(self.dumps)
        for world, line in (('NEWWORLD', 'W\tTEST_WP_HOME\t400\t0\t400\n'), ('ADDONWORLD', 'W\tTEST_WP_ISLE\t5\t0\t5\n')):
            with open(os.path.join(self.dumps, world + '.tsv'), 'w', encoding='latin-1') as f:
                f.write(line)
        self.sha = run_quiet(gh.cmd_dat_sha, SimpleNamespace(gamedata=self.tmp, gothic_dat=self.dat)).strip()
        self.table = os.path.join(self.tmp, 'hints.tsv')
        gh.write_table(self.table, self.sha, [('OWN_01', 'dialog', 'newworld.zen', ['zone:x'])])

    def tearDown(self):
        self.tmpd.cleanup()

    def link(self, **kw):
        args = dict(table=self.table, gamedata=self.tmp, gothic_dat=self.dat, dumps=self.dumps, zones=self.zones,
                    overrides=None, survey=None, out=None)
        return run_quiet(gh.cmd_link_notes, SimpleNamespace(**dict(args, **kw)))

    def overrides(self, entries, **kw):
        path = os.path.join(self.tmp, 'note-overrides.json')
        dump(dict(dict(schema=gh.SCHEMA, kind='note-overrides', gothic_dat_sha256=self.sha, overrides=entries), **kw), path)
        return path

    def lines(self, expected):
        return ''.join(sorted('#note\t%s\t%s\t%s\n' % (gh.log_hint_id(e), w, k) for e, t in expected.items() for w, k in t))

    def test_targets(self):
        before = read(self.table, 'ascii')
        self.assertIn('7 of 11 entries of note topics have targets, 4 do not', self.link())
        text = read(self.table, 'ascii')
        self.assertEqual(text, before + self.lines(self.EXPECTED))
        self.assertNotIn(gh.log_hint_id('Milla has a shell.'), text)      # a mission topic is no note
        self.assertEqual(gh.read_table(self.table)[2], [('OWN_01', 'dialog', 'newworld.zen', ['zone:x'])])
        self.link()                                                       # again: replaced, not added twice
        self.assertEqual(read(self.table, 'ascii'), text)

    def test_quest_links_and_notes_keep_each_other(self):
        quest = '#quest\tOWN_01\t%08X\n' % gh.fnv1a32('Shells')
        with open(self.table, 'a', encoding='ascii') as f:
            f.write(quest)
        self.link()
        text = read(self.table, 'ascii')
        self.assertIn(quest + '#note\t', text)
        linked, _n, _all = gh.link_table(text, {'OWN_01': {'Shells'}})
        self.assertEqual(linked, text)

    def test_overrides(self):
        out = os.path.join(self.tmp, 'out.tsv')
        before = read(self.table, 'ascii')
        dock = dict(key='place:glimmer_cove/old_dock', world='newworld.zen')
        self.link(out=out, overrides=self.overrides({
            gh.log_hint_id('I can count.'): dict(targets=[dock], note='made up'),
            gh.log_hint_id('Milla sells hats.'): dict(targets=[])}))
        self.assertEqual(read(out, 'ascii'), before + self.lines(dict(self.EXPECTED, **{
            'I can count.': [('newworld.zen', 'place:glimmer_cove/old_dock')], 'Milla sells hats.': []})))
        self.assertEqual(read(self.table, 'ascii'), before)
        hid = gh.log_hint_id('I can count.')
        for bad in (dict(entries={hid: dict(targets=[dict(key='npc:NOBODY', world='newworld.zen')])}),
                    dict(entries={hid: dict(targets=[dict(key='npc:NPC_MILLA', world='oldworld.zen')])}),
                    dict(entries={hid: dict(targets=[dock], typo=1)}), dict(entries={hid: dict()}),
                    dict(entries={'LOG_00000000': dict(targets=[dock])}), dict(entries=[]),
                    dict(entries={}, gothic_dat_sha256='ab' * 32), dict(entries={}, kind='hints-overrides')):
            with self.assertRaises(SystemExit):
                self.link(out=out, overrides=self.overrides(**bad))

    def test_survey_and_guards(self):
        survey = os.path.join(self.tmp, 'survey.md')
        self.link(survey=survey)
        text = read(survey)
        self.assertIn('| TOPIC_TOWNTRADER (Town trade) | 5 | 5 |', text)
        self.assertIn('| TOPIC_SKILLS (Skills) | 6 | 2 |', text)
        before = read(self.table, 'ascii')
        for kw in (dict(survey=self.table), dict(dumps=os.path.join(self.tmp, 'none')), dict(out=self.zones)):
            with self.assertRaises(SystemExit):
                self.link(**kw)
        self.assertEqual(read(self.table, 'ascii'), before)
        gh.write_table(self.table, 'ab' * 32, [('OWN_01', 'dialog', '*', ['zone:x'])])
        with self.assertRaises(SystemExit):
            self.link()


if __name__ == '__main__':
    unittest.main()
