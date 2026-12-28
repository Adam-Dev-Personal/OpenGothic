// Unit tests of the dialog hint table (L15-H2, docs/tech/hints.md): strict parsing as tools/dev/gen-hints.py reads
// it, GOTHIC.DAT binding, LOG_ ids, and the unlock rules (once per hint id, one notification per target). Synthetic
// tables with made-up ids only.

#include "hinttests.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <string_view>

#include "game/hinttable.h"
#include "game/maphintmarkers.h"
#include "game/mapnotetopics.h"
#include "game/mapzones.h"
#include "game/maphints.h"
#include "ui/maplistpanel.h"

namespace fs = std::filesystem;

namespace {
int failures = 0;
}

#define CHECK(cond)                                                                                                    \
  do {                                                                                                                 \
    if(!(cond)) {                                                                                                      \
      std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond);                                   \
      ++failures;                                                                                                      \
      }                                                                                                                \
    } while(false)

static const std::string Sha = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";

static std::string header(std::string_view schema = "1", std::string_view sha = Sha) {
  return "# opengothic-hints v" + std::string(schema) + " gothic_dat_sha256=" + std::string(sha) +
         "\nhint_id\tsource\tworld\ttargets\n";
  }

static const std::string Rows = "# made-up rows\n"
                                "DIA_TEST_ALPHA_01\tdialog\tnewworld.zen\tnpc:TST_100_ALPHA\tzone:test_harbour\n"
                                "DIA_TEST_ALPHA_01\tdialog\toldworld.zen\twp:TST_OW_01\n"
                                "DIA_TEST_BETA_02\tdialog\tnewworld.zen\tnpc:TST_100_ALPHA\n"
                                "LOG_E40C292C\tlog\t*\titem:TST_ITEM_KEY\n"
                                "DIA_TEST_PLACE_03\tdialog\tnewworld.zen\tplace:test_farm/well\n"
                                "DIA_TEST_MONSTER_05\tdialog\tnewworld.zen\tmonster:TST_WOLF@TST_WP_07\n"
                                "DIA_TEST_FUTURE_04\tfuture_kind\tnewworld.zen\tzone:test_harbour\n"
                                "\n";

static bool rejects(const std::string& text, std::string_view reason = {}) {
  HintTable t;
  auto      r = t.parse(text, Sha);
  if(r.ok || t.hintCount() != 0 || r.count != 0)
    return false;
  return reason.empty() || r.reason.find(reason) != std::string::npos;
  }

static void testLogIds() {
  CHECK(HintTable::fnv1a32("") == 0x811C9DC5u);
  CHECK(HintTable::fnv1a32("a") == 0xE40C292Cu);
  CHECK(HintTable::logId("") == "LOG_811C9DC5");
  CHECK(HintTable::logId("a") == "LOG_E40C292C");
  CHECK(HintTable::logId("Zorbo hid the shells near Glimmer Cove.") == "LOG_B7B7207A");
  // cp1252 bytes as the script passes them: "Grüße aus dem Tal"
  CHECK(HintTable::logId("Gr\xFC\xDF" "e aus dem Tal") == "LOG_AC219DF8");
  // a byte cp1252 leaves undefined hashes as '?', like gen-hints.py's encode(errors='replace')
  CHECK(HintTable::logId("x\x81y") == "LOG_C2F50C03");
  CHECK(HintTable::logId("x\x81y") == HintTable::logId("x?y"));
  }

static void testSha256() {
  auto hex = [](std::string_view s) {
    HintSha256 h;
    h.update(s.data(), s.size());
    return h.hex();
    };
  CHECK(hex("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
  CHECK(hex("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  HintSha256        h;
  const std::string chunk(1000, 'a');
  for(int i = 0; i < 1000; ++i)
    h.update(chunk.data(), chunk.size());
  CHECK(h.hex() == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
  }

static void testParse() {
  HintTable t;
  auto      r = t.parse(header() + Rows, Sha);
  CHECK(r.ok);
  CHECK(r.reason.empty());
  CHECK(r.count == 6); // the unknown source is ignored, comments and empty lines skipped
  CHECK(t.hintCount() == 5);
  auto alpha = t.find("DIA_TEST_ALPHA_01");
  CHECK(alpha != nullptr && alpha->source == HintTable::Source::Dialog && alpha->rows.size() == 2);
  if(alpha != nullptr && alpha->rows.size() == 2) {
    CHECK(alpha->rows[0].world == "newworld.zen" && alpha->rows[0].targets.size() == 2);
    CHECK(alpha->rows[1].world == "oldworld.zen" && alpha->rows[1].targets[0] == "wp:TST_OW_01");
    }
  CHECK(t.find("LOG_E40C292C") != nullptr && t.find("LOG_E40C292C")->source == HintTable::Source::Log);
  CHECK(t.find("DIA_TEST_FUTURE_04") == nullptr);
  CHECK(t.find("dia_test_alpha_01") == nullptr);

  // header
  CHECK(rejects("", "bad header"));
  CHECK(rejects("# opengothic-hint v1 gothic_dat_sha256=" + Sha + "\nhint_id\tsource\tworld\ttargets\n", "bad header"));
  CHECK(rejects(header("2") + Rows, "schema v2"));
  CHECK(rejects(header("") + Rows, "bad header"));
  CHECK(rejects(header("1", Sha.substr(1)) + Rows, "bad header"));
  CHECK(rejects(header("1", "0123456789ABCDEF0123456789abcdef0123456789abcdef0123456789abcdef") + Rows, "bad header"));
  CHECK(rejects("# opengothic-hints v1 gothic_dat_sha256=" + Sha + "\n", "bad header"));
  CHECK(rejects("# opengothic-hints v1 gothic_dat_sha256=" + Sha + "\nhint_id\tsource\tworld\n", "bad header"));
  CHECK(rejects("# opengothic-hints v1 gothic_dat_sha256=" + Sha + "\r\nhint_id\tsource\tworld\ttargets\r\n",
                "bad header"));
  CHECK(rejects(header() + "DIA_TEST_ALPHA_01\tdialog\tnewworld.zen\tnpc:TST_100_ALPHA\r\n", "bad row"));
  CHECK(rejects(header() + "DIA_T\xC3\xA4ST\tdialog\tnewworld.zen\tnpc:TST\n", "unreadable"));

  // rows
  CHECK(rejects(header() + "dia_test_lower\tdialog\tnewworld.zen\tnpc:TST\n", "bad row 3"));
  CHECK(rejects(header() + "DIA-TEST\tdialog\tnewworld.zen\tnpc:TST\n", "bad row"));
  CHECK(rejects(header() + "DIA_TEST\tDialog\tnewworld.zen\tnpc:TST\n", "bad row"));
  CHECK(rejects(header() + "DIA_TEST\tdialog\tsurface.zen\tnpc:TST\n", "bad row"));
  CHECK(rejects(header() + "DIA_TEST\tdialog\tNEWWORLD.ZEN\tnpc:TST\n", "bad row"));
  CHECK(rejects(header() + "DIA_TEST\tdialog\tnewworld.zen\n", "bad row"));
  CHECK(rejects(header() + "DIA_TEST\tdialog\tnewworld.zen\t\n", "bad row"));
  for(auto target : {"npc:tst_lower", "zone:", "zone:a-b", "place:test_farm", "place:/well", "monster:TST_WOLF",
                     "monster:TST_WOLF@", "item:TST ITEM", "wp:", "chest:TST", "NPC:TST"})
    CHECK(rejects(header() + "DIA_TEST\tdialog\tnewworld.zen\t" + target + "\n", "bad row"));
  // duplicates: a (hint, world) pair twice, a target twice in a row, one id with two sources
  CHECK(rejects(header() + "DIA_TEST\tdialog\tnewworld.zen\tnpc:TST\nDIA_TEST\tdialog\tnewworld.zen\tnpc:TST2\n",
                "bad row 4"));
  CHECK(rejects(header() + "DIA_TEST\tdialog\tnewworld.zen\tnpc:TST\tnpc:TST\n", "bad row"));
  CHECK(rejects(header() + "DIA_TEST\tdialog\tnewworld.zen\tnpc:TST\nDIA_TEST\tlog\toldworld.zen\tnpc:TST\n",
                "bad row"));
  // a bad row after good ones leaves the whole table off
  HintTable bad;
  CHECK(!bad.parse(header() + Rows + "DIA_TEST\tdialog\tnewworld.zen\tnpc:lower\n", Sha).ok && bad.hintCount() == 0);
  // only the header: on, no rows
  HintTable empty;
  CHECK(empty.parse(header(), Sha).ok && empty.rowCount() == 0);
  }

static void testChecksumAndFiles() {
  HintTable t;
  auto      r = t.parse(header() + Rows, "fedcba9876543210fedcba9876543210fedcba9876543210fedcba9876543210");
  CHECK(!r.ok && r.reason == "GOTHIC.DAT checksum differs from hints.tsv" && t.hintCount() == 0);
  CHECK(!t.parse(header() + Rows, "").ok);

  std::random_device rd;
  const auto         dir = fs::temp_directory_path() / ("og-hints-" + std::to_string(rd()));
  std::error_code    ec;
  fs::create_directories(dir, ec);
  const auto path = dir / "hints.tsv";

  r = t.load((dir / "missing.tsv").u16string(), Sha);
  CHECK(!r.ok && r.reason == "no table");
  r = t.load(dir.u16string(), Sha); // a directory
  CHECK(!r.ok && r.reason == "no table");
  {
  std::ofstream f(path, std::ios::binary);
  f << header() << Rows;
  }
  r = t.load(path.u16string(), Sha);
  CHECK(r.ok && r.count == 6 && t.find("DIA_TEST_BETA_02") != nullptr);
  r = t.load(path.u16string(), "fedcba9876543210fedcba9876543210fedcba9876543210fedcba9876543210");
  CHECK(!r.ok && r.reason == "GOTHIC.DAT checksum differs from hints.tsv");
  fs::remove_all(dir, ec);
  }

static void testUnlock() {
  HintTable t;
  CHECK(t.parse(header() + Rows, Sha).ok);
  using S = HintTable::Source;

  CHECK(HintTable::storeTarget("place:test_farm/well") == "zone:test_farm");
  CHECK(HintTable::storeTarget("npc:TST_100_ALPHA") == "npc:TST_100_ALPHA");
  CHECK(HintTable::storeTarget("monster:TST_WOLF@TST_WP_07") == "monster:TST_WOLF@TST_WP_07");

  {
  MapHints store;
  auto     u = t.unlock(store, "DIA_TEST_ALPHA_01", S::Dialog, "NEWWORLD.ZEN", 1000);
  CHECK(u.stored && u.notify && u.inWorld);
  auto rec = store.find("DIA_TEST_ALPHA_01");
  CHECK(rec != nullptr && rec->target == "npc:TST_100_ALPHA" && rec->world == "newworld.zen" && rec->unlocked == 1000);
  // once per hint id: a second trigger does nothing
  u = t.unlock(store, "DIA_TEST_ALPHA_01", S::Dialog, "newworld.zen", 2000);
  CHECK(!u.stored && !u.notify && store.count() == 1);
  // once per target: BETA only points at ALPHA's NPC, so it is stored without a banner
  u = t.unlock(store, "DIA_TEST_BETA_02", S::Dialog, "newworld.zen", 3000);
  CHECK(u.stored && !u.notify && store.count() == 2);
  // wrong source, unknown id, unknown source in the table: nothing
  CHECK(!t.unlock(store, "LOG_E40C292C", S::Dialog, "newworld.zen", 0).stored);
  CHECK(!t.unlock(store, "DIA_TEST_UNKNOWN", S::Dialog, "newworld.zen", 0).stored);
  CHECK(!t.unlock(store, "DIA_TEST_FUTURE_04", S::Dialog, "newworld.zen", 0).stored);
  CHECK(store.count() == 2);
  }

  {
  // multi-world rows: the record takes the row of the current world, else the first row
  MapHints store;
  auto     u = t.unlock(store, "DIA_TEST_ALPHA_01", S::Dialog, "oldworld.zen", 0);
  CHECK(u.stored && u.notify && u.inWorld);
  CHECK(store.find("DIA_TEST_ALPHA_01") != nullptr && store.find("DIA_TEST_ALPHA_01")->target == "wp:TST_OW_01" &&
        store.find("DIA_TEST_ALPHA_01")->world == "oldworld.zen");
  // BETA's NPC is in ALPHA's newworld row, which counts as known too
  u = t.unlock(store, "DIA_TEST_BETA_02", S::Dialog, "oldworld.zen", 0);
  CHECK(u.stored && !u.notify && !u.inWorld);
  }

  {
  MapHints store;
  auto     u = t.unlock(store, "DIA_TEST_ALPHA_01", S::Dialog, "addonworld.zen", 0);
  CHECK(u.stored && u.notify && !u.inWorld);
  CHECK(store.find("DIA_TEST_ALPHA_01")->world == "newworld.zen");
  // a row for any world (*) is stored with the current world
  u = t.unlock(store, "LOG_E40C292C", S::Log, "addonworld.zen", 0);
  CHECK(u.stored && u.notify && u.inWorld);
  CHECK(store.find("LOG_E40C292C") != nullptr && store.find("LOG_E40C292C")->world == "addonworld.zen" &&
        store.find("LOG_E40C292C")->target == "item:TST_ITEM_KEY");
  u = t.unlock(store, "DIA_TEST_PLACE_03", S::Dialog, "newworld.zen", 0);
  CHECK(u.stored && u.notify && store.find("DIA_TEST_PLACE_03")->target == "zone:test_farm");
  u = t.unlock(store, "DIA_TEST_MONSTER_05", S::Dialog, "newworld.zen", 0);
  CHECK(u.stored && u.notify && store.find("DIA_TEST_MONSTER_05")->target == "monster:TST_WOLF@TST_WP_07");
  }

  {
  // a hint the loaded save has unlocked already does not notify again
  MapHints store;
  CHECK(store.unlock("DIA_TEST_ALPHA_01", "npc:TST_100_ALPHA", "newworld.zen", 5));
  auto u = t.unlock(store, "DIA_TEST_ALPHA_01", S::Dialog, "newworld.zen", 10);
  CHECK(!u.stored && !u.notify && store.count() == 1 && store.find("DIA_TEST_ALPHA_01")->unlocked == 5);
  // a stored hint the table no longer has still covers its target
  CHECK(store.unlock("DIA_TEST_GONE_09", "npc:TST_GONE", "newworld.zen", 5));
  HintTable t2;
  CHECK(t2.parse(header() + "DIA_TEST_NEW_10\tdialog\tnewworld.zen\tnpc:TST_GONE\n", Sha).ok);
  u = t2.unlock(store, "DIA_TEST_NEW_10", S::Dialog, "newworld.zen", 10);
  CHECK(u.stored && !u.notify);
  }
  }

// review of PR #28: store limits, size cap, sort, any-world rows, the seen flag
static void testReviewFixes() {
  using S = HintTable::Source;
  // NIST FIPS 180-2 two-block message (448 bits)
  {
  HintSha256        h;
  const std::string m = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
  h.update(m.data(), m.size());
  CHECK(h.hex() == "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
  }

  // rows the store cannot hold: skipped and counted, the rest of the table stays on
  {
  const std::string longId(65, 'X');
  const std::string longNpc = "npc:" + std::string(160, 'N');
  HintTable         t;
  auto r = t.parse(header() + "DIA_TEST_OK_11\tdialog\tnewworld.zen\tnpc:TST_OK\n" + longId +
                     "\tdialog\tnewworld.zen\tnpc:TST_LONG\n"
                     "DIA_TEST_ZONE_12\tdialog\tnewworld.zen\tzone:Test_Farm\n"
                     "DIA_TEST_PLACE_13\tdialog\tnewworld.zen\tplace:Test_Farm/well\n"
                     "DIA_TEST_FAR_14\tdialog\tnewworld.zen\tnpc:TST_OK\t" + longNpc + "\n"
                     "DIA_TEST_FUTURE_15\tfuture_kind\tnewworld.zen\tzone:Test_Farm\n",
                   Sha);
  CHECK(r.ok && r.count == 1 && r.rejected == 4 && t.hintCount() == 1);
  CHECK(t.find("DIA_TEST_OK_11") != nullptr && t.find("DIA_TEST_ZONE_12") == nullptr);
  // an id of 64 characters and an instance name of 64 (the store's limits) are fine
  const std::string id64(64, 'Y');
  const std::string npc64 = "npc:" + std::string(64, 'N');
  r = t.parse(header() + id64 + "\tdialog\tnewworld.zen\t" + npc64 + "\n", Sha);
  CHECK(r.ok && r.count == 1 && r.rejected == 0);
  MapHints store;
  CHECK(t.unlock(store, id64, S::Dialog, "newworld.zen", 0).stored);
  }

  // many rows in reverse order: sorted by id, a hint keeps its rows in file order, the first duplicate line is named
  {
  std::string text = header();
  for(int i = 2999; i >= 0; --i) {
    const auto n = std::to_string(i);
    text += "DIA_TEST_N_" + n + "\tdialog\tnewworld.zen\tnpc:TST_" + n + "\n";
    text += "DIA_TEST_N_" + n + "\tdialog\toldworld.zen\twp:TST_" + n + "\n";
    }
  HintTable t;
  auto      r = t.parse(text, Sha);
  CHECK(r.ok && r.count == 6000 && t.hintCount() == 3000);
  auto h = t.find("DIA_TEST_N_1234");
  CHECK(h != nullptr && h->rows.size() == 2 && h->rows[0].world == "newworld.zen" &&
        h->rows[1].targets[0] == "wp:TST_1234");
  CHECK(t.find("DIA_TEST_N_0") != nullptr && t.find("DIA_TEST_N_2999") != nullptr);
  CHECK(rejects(header() + "DIA_TEST_Z\tdialog\tnewworld.zen\tnpc:A\nDIA_TEST_A\tdialog\tnewworld.zen\tnpc:A\n"
                           "DIA_TEST_A\tlog\toldworld.zen\tnpc:A\nDIA_TEST_Z\tdialog\tnewworld.zen\tnpc:B\n",
                "bad row 5"));
  }

  // the size cap
  {
  std::random_device rd;
  const auto         dir = fs::temp_directory_path() / ("og-hints-" + std::to_string(rd()));
  std::error_code    ec;
  fs::create_directories(dir, ec);
  const auto path = dir / "hints.tsv";
  {
  std::ofstream f(path, std::ios::binary);
  f << header() << Rows;
  }
  fs::resize_file(path, HintTable::MaxFileSize + 1, ec); // sparse
  HintTable t;
  auto      r = t.load(path.u16string(), Sha);
  CHECK(!ec && !r.ok && r.reason == "too large" && t.hintCount() == 0);
  fs::remove_all(dir, ec);
  }

  // the row of the current world wins over *; * matches any world when checking coverage
  {
  HintTable t;
  CHECK(t.parse(header() + "DIA_TEST_GAMMA_06\tdialog\t*\titem:TST_ANY\n"
                           "DIA_TEST_GAMMA_06\tdialog\tnewworld.zen\tnpc:TST_GAMMA\n"
                           "DIA_TEST_DELTA_07\tdialog\tnewworld.zen\titem:TST_ANY\n"
                           "DIA_TEST_EPS_08\tdialog\t*\tnpc:TST_EPS\n"
                           "DIA_TEST_ZETA_09\tdialog\taddonworld.zen\tnpc:TST_EPS\n",
                  Sha)
          .ok);
  auto gamma = t.find("DIA_TEST_GAMMA_06");
  CHECK(gamma != nullptr && HintTable::hasAnyWorldRow(*gamma));
  CHECK(gamma != nullptr && HintTable::rowFor(*gamma, "newworld.zen")->world == "newworld.zen");
  CHECK(gamma != nullptr && HintTable::rowFor(*gamma, "oldworld.zen")->world == "*");
  CHECK(t.find("DIA_TEST_DELTA_07") != nullptr &&
        HintTable::rowFor(*t.find("DIA_TEST_DELTA_07"), "oldworld.zen") == nullptr);

  MapHints store;
  auto     u = t.unlock(store, "DIA_TEST_GAMMA_06", S::Dialog, "newworld.zen", 0);
  CHECK(u.stored && u.notify && u.inWorld && store.find("DIA_TEST_GAMMA_06")->target == "npc:TST_GAMMA");
  MapHints other;
  u = t.unlock(other, "DIA_TEST_GAMMA_06", S::Dialog, "oldworld.zen", 0);
  CHECK(u.stored && u.inWorld && other.find("DIA_TEST_GAMMA_06")->target == "item:TST_ANY" &&
        other.find("DIA_TEST_GAMMA_06")->world == "oldworld.zen");
  // GAMMA's * row covers DELTA's newworld item; EPS's * row covers ZETA's addonworld NPC
  u = t.unlock(store, "DIA_TEST_DELTA_07", S::Dialog, "newworld.zen", 0);
  CHECK(u.stored && !u.notify);
  u = t.unlock(store, "DIA_TEST_EPS_08", S::Dialog, "newworld.zen", 0);
  CHECK(u.stored && u.notify);
  u = t.unlock(store, "DIA_TEST_ZETA_09", S::Dialog, "newworld.zen", 0);
  CHECK(u.stored && !u.notify);
  // and the other way round: a world row covers a later * row
  MapHints rev;
  CHECK(t.unlock(rev, "DIA_TEST_ZETA_09", S::Dialog, "addonworld.zen", 0).notify);
  CHECK(!t.unlock(rev, "DIA_TEST_EPS_08", S::Dialog, "addonworld.zen", 0).notify);
  }

  // the seen flag: silent records are seen at once; unseen() lists what a loaded save queues again
  {
  HintTable t;
  CHECK(t.parse(header() + Rows, Sha).ok);
  MapHints store;
  CHECK(t.unlock(store, "DIA_TEST_ALPHA_01", S::Dialog, "newworld.zen", 0).notify);
  CHECK(t.unlock(store, "DIA_TEST_BETA_02", S::Dialog, "newworld.zen", 0).stored);
  CHECK((store.find("DIA_TEST_ALPHA_01")->flags & MapHints::FlagSeen) == 0);
  CHECK((store.find("DIA_TEST_BETA_02")->flags & MapHints::FlagSeen) != 0);
  CHECK(t.unlock(store, "DIA_TEST_PLACE_03", S::Dialog, "newworld.zen", 0).notify);
  CHECK(store.unlock("DIA_TEST_GONE_09", "npc:TST_GONE", "newworld.zen", 0)); // not in the table
  auto ids = t.unseen(store);
  CHECK(ids.size() == 2 && ids[0] == "DIA_TEST_ALPHA_01" && ids[1] == "DIA_TEST_PLACE_03");
  CHECK(store.markSeen("DIA_TEST_ALPHA_01"));
  ids = t.unseen(store);
  CHECK(ids.size() == 1 && ids[0] == "DIA_TEST_PLACE_03");
  }
  }

// marker rules of L15-H3 (common/game/maphintmarkers.h)
static void testMarkerParse() {
  using namespace MapHintMarkers;
  auto is = [](std::string_view key, Kind kind, std::string_view name, std::string_view extra) {
    Target t;
    return parse(key, t) && t.kind == kind && t.name == name && t.extra == extra;
    };
  CHECK(is("zone:test_harbour", Kind::Zone, "test_harbour", ""));
  CHECK(is("place:test_farm/old_well", Kind::Place, "test_farm", "old_well"));
  CHECK(is("npc:TST_100_ALPHA", Kind::Npc, "TST_100_ALPHA", ""));
  CHECK(is("monster:TST_WOLF@TST_WP_07", Kind::Monster, "TST_WOLF", "TST_WP_07"));
  CHECK(is("item:TST_ITEM_KEY", Kind::Item, "TST_ITEM_KEY", ""));
  CHECK(is("wp:TST_OW_01", Kind::Waypoint, "", "TST_OW_01"));
  Target t;
  for(std::string_view bad : {"", "zone", "zone:", "npc:", "wp:", "place:test_farm", "place:/well", "place:test_farm/",
                              "monster:TST_WOLF", "monster:@TST_WP_07", "monster:TST_WOLF@", "door:x", ":x"})
    CHECK(!parse(bad, t));
  CHECK(std::string(kindId(Kind::Waypoint)) == "wp" && std::string(kindId(Kind::Monster)) == "monster");
  }

static void testMarkerSlug() {
  using MapHintMarkers::slug;
  CHECK(slug("Old Well") == "old_well");
  CHECK(slug("Zorbo's Mill (upper)") == "zorbos_mill_upper");
  CHECK(slug("  -- ") == "");
  CHECK(slug("Gate 2") == "gate_2");
  // every notable place of the shipped zone table has its own key inside its zone
  for(auto& zone : MapZones::all()) {
    std::vector<std::string> keys;
    for(auto& place : zone.places) {
      auto key = slug(place.nameEn);
      if(key.empty())
        key = slug(place.nameDe);
      CHECK(!key.empty() && std::find(keys.begin(), keys.end(), key) == keys.end());
      keys.push_back(key);
      }
    }
  }

static void testMarkerTargets() {
  using MapHintMarkers::targetsFor;
  using List = std::vector<std::string>;
  HintTable t;
  CHECK(t.parse(header() + Rows, Sha).ok);
  const auto* alpha = t.find("DIA_TEST_ALPHA_01");
  const auto* log   = t.find("LOG_E40C292C");
  CHECK(alpha != nullptr && log != nullptr);
  if(alpha == nullptr || log == nullptr)
    return;
  // table off or id unknown: the one stored target, only in the record's world
  CHECK((targetsFor(nullptr, "newworld.zen", "newworld.zen", "zone:a", false) == List{"zone:a"}));
  CHECK(targetsFor(nullptr, "oldworld.zen", "newworld.zen", "zone:a", false).empty());
  CHECK(targetsFor(nullptr, "oldworld.zen", "newworld.zen", "zone:a", true).empty());
  // table loaded: all targets of the record's world
  CHECK((targetsFor(alpha, "newworld.zen", "newworld.zen", "npc:TST_100_ALPHA", false) ==
         List{"npc:TST_100_ALPHA", "zone:test_harbour"}));
  CHECK(targetsFor(alpha, "oldworld.zen", "newworld.zen", "wp:TST_OW_01", false).empty());
  CHECK(targetsFor(alpha, "oldworld.zen", "newworld.zen", "wp:TST_OW_01", true).empty());
  // any-world rows: in the record's world; elsewhere only while the hint is pending
  CHECK((targetsFor(log, "newworld.zen", "newworld.zen", "item:TST_ITEM_KEY", false) == List{"item:TST_ITEM_KEY"}));
  CHECK(targetsFor(log, "oldworld.zen", "newworld.zen", "item:TST_ITEM_KEY", false).empty());
  CHECK((targetsFor(log, "oldworld.zen", "newworld.zen", "item:TST_ITEM_KEY", true) == List{"item:TST_ITEM_KEY"}));
  }

// L25-T1: "#quest" lines link hints to quests by the checksum of the quest name; builds before skip them as comments
static void testQuestLinks() {
  auto hash = [](std::string_view quest) {
    char buf[9] = {};
    std::snprintf(buf, sizeof(buf), "%08X", HintTable::fnv1a32(quest));
    return std::string(buf);
    };
  const std::string shells = "The Lost Shells", tower = "The T\xFCrm Keeper";
  HintTable         t;
  auto              r = t.parse(header() + Rows, Sha);
  CHECK(r.ok && r.linked == 0);

  const std::string links = "#quest\tDIA_TEST_ALPHA_01\t" + hash(shells) + "\t" + hash(tower) + "\n" +
                            "#quest\tLOG_E40C292C\t" + hash(tower) + "\n";
  r = t.parse(header() + Rows + links, Sha);
  CHECK(r.ok && r.count == 6 && r.linked == 2 && t.hintCount() == 5);
  const auto* alpha = t.find("DIA_TEST_ALPHA_01");
  const auto* beta  = t.find("DIA_TEST_BETA_02");
  const auto* log   = t.find("LOG_E40C292C");
  CHECK(alpha != nullptr && beta != nullptr && log != nullptr);
  if(alpha == nullptr || beta == nullptr || log == nullptr)
    return;
  CHECK(HintTable::belongsTo(*alpha, shells) && HintTable::belongsTo(*alpha, tower));
  CHECK(HintTable::belongsTo(*log, tower) && !HintTable::belongsTo(*log, shells));
  CHECK(!HintTable::belongsTo(*beta, shells) && !HintTable::belongsTo(*beta, "") && !HintTable::belongsTo(*alpha, ""));

  // the map shows the hints of the tracked quest, and once the hint it was opened for
  using MapHintMarkers::isShown;
  CHECK(isShown(alpha, shells, false) && isShown(alpha, tower, false) && isShown(log, tower, false));
  CHECK(!isShown(log, shells, false));
  CHECK(!isShown(alpha, "", false) && !isShown(log, "", false));     // nothing tracked
  CHECK(!isShown(beta, shells, false) && !isShown(beta, "", false)); // no quest: never
  CHECK(!isShown(nullptr, shells, false));                           // not in the table
  CHECK(isShown(beta, "", true) && isShown(alpha, "", true) && isShown(log, shells, true) &&
        isShown(nullptr, "", true));

  // links never turn the table off: bad checksums, unknown hints and other comments are skipped
  r = t.parse(header() + "#quest\tDIA_TEST_BETA_02\t" + hash(shells) + "\n" + Rows +
                  "#quest\n#quest\tDIA_TEST_ALPHA_01\n#quest\tDIA_TEST_ALPHA_01\t\t123\tXYZ45678\t+1234567\n"
                  "#quest\tDIA_TEST_NOWHERE\t" + hash(shells) + "\n#quests\tLOG_E40C292C\t" + hash(shells) + "\n",
              Sha);
  CHECK(r.ok && r.count == 6 && r.linked == 1);
  beta = t.find("DIA_TEST_BETA_02");
  CHECK(beta != nullptr && HintTable::belongsTo(*beta, shells));
  }

// note topics (L32-T1): targets of journal entries, which are no hints
static void testNoteLinks() {
  const std::string alpha = "Alpha sells shells.", beta = "Beta teaches knots.", both = "Two of them fish.";
  const std::string a = HintTable::logId(alpha), b = HintTable::logId(beta), c = HintTable::logId(both);
  const std::string notes = "#note\t" + a + "\tnewworld.zen\tnpc:TST_100_ALPHA\n" +              //
                            "#note\t" + b + "\toldworld.zen\tnpc:TST_200_BETA\n" +               //
                            "#note\t" + c + "\tnewworld.zen\tnpc:TST_1_A\tzone:test_harbour\n" + //
                            "#note\t" + c + "\toldworld.zen\tnpc:TST_2_B\n";
  HintTable t;
  auto      r = t.parse(header() + Rows, Sha);
  CHECK(r.ok && r.notes == 0 && t.findNote(a) == nullptr);
  r = t.parse(header() + Rows + notes, Sha);
  CHECK(r.ok && r.count == 6 && r.notes == 3 && t.hintCount() == 5);
  CHECK(t.find(a) == nullptr && t.findNote("LOG_E40C292C") == nullptr); // neither is the other
  const auto* n = t.findNote(c);
  CHECK(n != nullptr && n->rows.size() == 2);
  if(n == nullptr)
    return;
  using Keys = std::vector<std::string>;
  CHECK(MapNoteTopics::targets(*n, "newworld.zen") == Keys({"npc:TST_1_A", "zone:test_harbour"}));
  CHECK(MapNoteTopics::targets(*n, "oldworld.zen") == Keys({"npc:TST_2_B"}));
  CHECK(MapNoteTopics::targets(*n, "addonworld.zen").empty());

  // only what was learned, unlinked entries do not count, a repeated one counts once
  const Keys learned = {beta, "Nothing on the map.", both, beta};
  CHECK(MapNoteTopics::linked(&t, learned) == std::vector<const HintTable::Hint*>({t.findNote(b), n}));
  auto num = MapNoteTopics::count(&t, learned, "newworld.zen");
  CHECK(num.entries == 2 && num.entriesHere == 1);
  num = MapNoteTopics::count(&t, learned, "addonworld.zen");
  CHECK(num.entries == 2 && num.entriesHere == 0);
  CHECK(MapNoteTopics::count(&t, {"Nothing on the map."}, "newworld.zen").entries == 0);
  CHECK(MapNoteTopics::count(&t, {}, "newworld.zen").entries == 0);
  CHECK(MapNoteTopics::count(nullptr, learned, "newworld.zen").entries == 0);

  // bad lines are skipped and never turn the table off
  r = t.parse(header() + Rows + "#note\n#note\t" + a + "\n#note\t" + a + "\tnewworld.zen\n" +       //
                  "#note\t" + a + "\tnowhere.zen\tnpc:TST_1_A\n#note\tDIA_TEST\t*\tnpc:TST_1_A\n" + //
                  "#note\tLOG_e40c292c\t*\tnpc:TST_1_A\n#notes\t" + a + "\t*\tnpc:TST_1_A\n" +      //
                  "#note\t" + a + "\t*\tnpc:TST_1_A\tbogus\n#note\t" + b + "\t*\tnpc:TST_1_A\n" +   //
                  "#note\t" + b + "\t*\tnpc:TST_2_B\n",
              Sha);
  CHECK(r.ok && r.count == 6 && r.notes == 1 && t.findNote(a) == nullptr);
  n = t.findNote(b);
  CHECK(n != nullptr && MapNoteTopics::targets(*n, "newworld.zen") == Keys({"npc:TST_1_A"})); // the first one
  CHECK(!t.parse("no table", Sha).ok && t.findNote(b) == nullptr);
  }

// the panel with quests and note topics (L25-T1, L32-T1)
static void testListPanel() {
  using namespace MapListPanel;
  States st;
  Counts count = {3, 2};
  auto   l = layout(20, count, st);
  CHECK(l.head[Quests] == 0 && l.rows[Quests] == 3 && l.head[Notes] == 4 && l.rows[Notes] == 2 && l.lines == 7);
  CHECK(hit(l, count, 0) == Hit({Quests, Hit::Header}) && hit(l, count, 3) == Hit({Quests, 2}));
  CHECK(hit(l, count, 4) == Hit({Notes, Hit::Header}) && hit(l, count, 5) == Hit({Notes, 0}));
  CHECK(!hit(l, count, 7).onPanel() && !hit(l, count, -1).onPanel());

  // empty: a line that says so, nothing to click
  const Counts none = {0, 0};
  l = layout(20, none, st);
  CHECK(l.lines == 4 && hit(l, none, 1) == Hit({Quests, Hit::Panel}) && hit(l, none, 3) == Hit({Notes, Hit::Panel}));

  // little room: both keep rows and never use more than there is
  count = {30, 25};
  for(int space = 4; space < 70; ++space) {
    l = layout(space, count, st);
    CHECK(l.lines <= space && l.rows[Quests] >= 1 && l.rows[Notes] >= 1);
    CHECK(l.lines == std::min(space, 57));
    }
  l = layout(12, count, st);
  CHECK(l.rows[Quests] == 5 && l.rows[Notes] == 5);
  l = layout(12, {30, 2}, st);
  CHECK(l.rows[Quests] == 8 && l.rows[Notes] == 2);
  l = layout(12, {2, 30}, st);
  CHECK(l.rows[Quests] == 2 && l.rows[Notes] == 8);
  l = layout(-5, count, st);
  CHECK(l.rows[Quests] == 1 && l.rows[Notes] == 1);

  // each section scrolls on its own, within its rows
  scroll(12, count, st, Notes, -120);
  l = layout(12, count, st);
  CHECK(l.first[Notes] == 3 && l.first[Quests] == 0 && hit(l, count, 7) == Hit({Notes, 3}));
  scroll(12, count, st, Notes, -30);
  CHECK(layout(12, count, st).first[Notes] == 3);
  scroll(12, count, st, Notes, -10);
  CHECK(layout(12, count, st).first[Notes] == 4);
  scroll(12, count, st, Notes, -12000);
  CHECK(layout(12, count, st).first[Notes] == 20);
  scroll(12, count, st, Quests, -40);
  l = layout(12, count, st);
  CHECK(l.first[Notes] == 20 && l.first[Quests] == 1);
  scroll(12, count, st, Quests, 4000);
  CHECK(layout(12, count, st).first[Quests] == 0);

  // and folds on its own; the other one gets the room, a folded one does not scroll
  st[Quests].open = false;
  l               = layout(12, count, st);
  CHECK(l.rows[Quests] == 0 && l.head[Notes] == 1 && l.rows[Notes] == 10 && l.lines == 12);
  scroll(12, count, st, Quests, -400);
  CHECK(st[Quests].scroll == 0 && st[Quests].wheel == 0);
  st[Notes].open = false;
  l              = layout(12, count, st);
  CHECK(l.lines == 2 && hit(l, count, 0) == Hit({Quests, Hit::Header}) && hit(l, count, 1) == Hit({Notes, Hit::Header}));
  }

static void testMarkerGeometry() {
  MapHintMarkers::Bounds b;
  b.pad(100);
  CHECK(b.empty);
  b.add(10, -20);
  CHECK(!b.empty && b.x0 == 10 && b.x1 == 10 && b.z0 == -20 && b.z1 == -20);
  b.pad(100);
  CHECK(b.x0 == -40 && b.x1 == 60 && b.z0 == -70 && b.z1 == 30);
  b.add(500, -300);
  CHECK(b.x0 == -40 && b.x1 == 500 && b.z0 == -300 && b.z1 == 30);

  struct M {
    int   kind     = 0;
    float x        = 0;
    float z        = 0;
    bool  resolved = true;
    bool  pending  = false;
    };
  std::vector<M> list = {{0, 1, 1, true, false}, {0, 1.2f, 1, true, true}, {1, 1, 1, true, false},
                         {0, 9, 9, true, false}, {0, 0, 0, false, false}, {0, 0, 0, false, false}};
  MapHintMarkers::dedupe(list);
  CHECK(list.size() == 5 && list[0].pending && !list[1].pending);
  }

// area rules of L15-T7b
static void testMarkerAreas() {
  using MapHintMarkers::Kind;
  struct M {
    std::string id;
    Kind        kind = Kind::Zone;
    std::string zone;
    float       x        = 0;
    float       z        = 0;
    bool        pending  = false;
    bool        resolved = true;
    bool        approx   = false;
    };
  // made-up zones: "a" is x in [0,10), "b" x in [10,20)
  auto inside = [](std::string_view zone, float x, float) { return zone == (x < 10 ? "a" : "b"); };
  auto run    = [&](const std::vector<M>& l) { return MapHintMarkers::areas(l, inside); };

  // several zones of one hint; the same zone of two hints once, pending passed on
  auto ret = run({{"h1", Kind::Zone, "a", 1}, {"h1", Kind::Zone, "b", 11}, {"h2", Kind::Zone, "a", 1, 0, true}});
  CHECK(ret.size() == 2 && ret[0].zone == "a" && ret[0].pending && !ret[1].pending);
  CHECK(ret.size() == 2 && (ret[0].hints == std::vector<std::string>{"h1", "h2"}));
  // a precise marker of the same hint inside the zone suppresses it, every precise kind
  for(Kind k : {Kind::Place, Kind::Npc, Kind::Monster, Kind::Item, Kind::Waypoint})
    CHECK(run({{"h1", Kind::Zone, "a", 1}, {"h1", k, "", 2}}).empty());
  // outside the zone, of another hint, unresolved or approximate: the area stays
  CHECK(run({{"h1", Kind::Zone, "a", 1}, {"h1", Kind::Npc, "", 15}}).size() == 1);
  CHECK(run({{"h1", Kind::Zone, "a", 1}, {"h2", Kind::Npc, "", 2}}).size() == 1);
  CHECK(run({{"h1", Kind::Zone, "a", 1}, {"h1", Kind::Npc, "", 2, 0, false, false}}).size() == 1);
  CHECK(run({{"h1", Kind::Zone, "a", 1}, {"h1", Kind::Place, "a", 1, 0, false, true, true}}).size() == 1);
  // only resolved zone markers make areas
  CHECK(run({{"h1", Kind::Zone, "a", 1, 0, false, false}, {"h1", Kind::Place, "a", 1}}).empty());

  struct P { float x, z; };
  const std::vector<P> square = {{0, 0}, {10, 0}, {10, 10}, {0, 10}};
  auto outline = [&](std::string_view zone) { return zone == "a" ? square : std::vector<P>(); };
  const auto b = MapHintMarkers::focusBounds(
      std::vector<M>{{"h1", Kind::Zone, "a", 5, 5, true}, {"h1", Kind::Npc, "", 30, -5, true},
                     {"h2", Kind::Npc, "", 99, 99}, {"h1", Kind::Npc, "", 99, 99, true, false}},
      outline);
  CHECK(!b.empty && b.x0 == 0 && b.x1 == 30 && b.z0 == -5 && b.z1 == 10);
  CHECK(MapHintMarkers::focusBounds(std::vector<M>{{"h1", Kind::Zone, "a", 5, 5}}, outline).empty);
  }

int runHintTests() {
  failures = 0;
  testLogIds();
  testSha256();
  testParse();
  testChecksumAndFiles();
  testUnlock();
  testReviewFixes();
  testMarkerParse();
  testMarkerSlug();
  testMarkerTargets();
  testQuestLinks();
  testNoteLinks();
  testListPanel();
  testMarkerGeometry();
  testMarkerAreas();
  return failures;
  }
