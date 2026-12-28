#include "hinttable.h"

#include <algorithm>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <iterator>

#include "maphints.h"
#include "mappins.h"

static bool isUpperName(std::string_view s) {
  if(s.empty())
    return false;
  for(char c : s)
    if(!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'))
      return false;
  return true;
  }

static bool isWord(std::string_view s) {
  if(s.empty())
    return false;
  for(char c : s)
    if(!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'))
      return false;
  return true;
  }

static bool isSource(std::string_view s) {
  if(s.empty())
    return false;
  for(char c : s)
    if(!((c >= 'a' && c <= 'z') || c == '_'))
      return false;
  return true;
  }

static bool isWorld(std::string_view w) {
  return w == "newworld.zen" || w == "oldworld.zen" || w == "addonworld.zen" || w == "*";
  }

// gen-hints.py KEY_RE (ASCII, full match)
static bool isKey(std::string_view k) {
  const auto colon = k.find(':');
  if(colon == std::string_view::npos)
    return false;
  const auto kind = k.substr(0, colon);
  const auto rest = k.substr(colon + 1);
  if(kind == "zone")
    return isWord(rest);
  if(kind == "place") {
    const auto slash = rest.find('/');
    return slash != std::string_view::npos && isWord(rest.substr(0, slash)) && isWord(rest.substr(slash + 1));
    }
  if(kind == "npc" || kind == "item" || kind == "wp")
    return isUpperName(rest);
  if(kind == "monster") {
    const auto at = rest.find('@');
    return at != std::string_view::npos && isUpperName(rest.substr(0, at)) && isUpperName(rest.substr(at + 1));
    }
  return false;
  }

static bool isLowerHex(std::string_view s) {
  for(char c : s)
    if(!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
      return false;
  return true;
  }

static bool isLogId(std::string_view s) {
  if(s.size() != 12 || s.substr(0, 4) != "LOG_")
    return false;
  for(char c : s.substr(4))
    if(!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F')))
      return false;
  return true;
  }

static std::vector<std::string_view> split(std::string_view s, char sep) {
  std::vector<std::string_view> ret;
  for(size_t start = 0;;) {
    const auto end = s.find(sep, start);
    ret.push_back(s.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start));
    if(end == std::string_view::npos)
      return ret;
    start = end + 1;
    }
  }

void HintTable::clear() {
  hints.clear();
  notes.clear();
  rows = 0;
  }

// Quest links are optional: a malformed line or one of an unknown hint is skipped and never turns the table off.
size_t HintTable::readLinks(const std::vector<std::string_view>& lines) {
  for(auto ln : lines) {
    if(ln.substr(0, QuestTag.size()) != QuestTag)
      continue;
    const auto c = split(ln, '\t');
    if(c.size() < 3 || c[0] != QuestTag)
      continue;
    auto it =
      std::lower_bound(hints.begin(), hints.end(), c[1], [](const Hint& h, std::string_view v) { return h.id < v; });
    if(it == hints.end() || it->id != c[1])
      continue;
    for(size_t i = 2; i < c.size(); ++i) {
      uint32_t   v   = 0;
      const auto end = c[i].data() + c[i].size();
      const auto r   = std::from_chars(c[i].data(), end, v, 16);
      if(c[i].size() == 8 && r.ec == std::errc() && r.ptr == end &&
         std::find(it->quests.begin(), it->quests.end(), v) == it->quests.end())
        it->quests.push_back(v);
      }
    }
  return size_t(std::count_if(hints.begin(), hints.end(), [](const Hint& h) { return !h.quests.empty(); }));
  }

// As the quest links: a malformed line, or a second one for the same entry and world, is skipped as a whole.
size_t HintTable::readNotes(const std::vector<std::string_view>& lines) {
  for(auto ln : lines) {
    if(ln.substr(0, NoteTag.size()) != NoteTag)
      continue;
    const auto c = split(ln, '\t');
    if(c.size() < 4 || c[0] != NoteTag || !isLogId(c[1]) || !isWorld(c[2]))
      continue;
    Row row;
    row.world = std::string(c[2]);
    for(size_t i = 3; i < c.size(); ++i)
      if(isKey(c[i]) && std::find(row.targets.begin(), row.targets.end(), c[i]) == row.targets.end())
        row.targets.emplace_back(c[i]);
    if(row.targets.size() + 3 != c.size())
      continue;
    auto it =
      std::lower_bound(notes.begin(), notes.end(), c[1], [](const Hint& h, std::string_view v) { return h.id < v; });
    if(it == notes.end() || it->id != c[1]) {
      Hint h;
      h.id     = std::string(c[1]);
      h.source = Source::Log;
      it       = notes.insert(it, std::move(h));
      }
    if(std::none_of(it->rows.begin(), it->rows.end(), [&row](const Row& r) { return r.world == row.world; }))
      it->rows.push_back(std::move(row));
    }
  return notes.size();
  }

HintTable::LoadResult HintTable::parse(std::string_view text, std::string_view gothicDatSha) {
  clear();
  LoadResult ret;
  auto       fail = [&](std::string reason) {
    clear();
    ret        = LoadResult();
    ret.reason = std::move(reason);
    return ret;
    };

  for(char c : text)
    if(uint8_t(c) >= 0x80)
      return fail("unreadable");

  const auto lines = split(text, '\n');
  // line 1: "# opengothic-hints v<schema> gothic_dat_sha256=<64 lower-case hex>"
  auto first = lines[0];
  if(first.substr(0, Magic.size()) != Magic)
    return fail("bad header");
  first          = first.substr(Magic.size());
  const auto num = first.find_first_not_of("0123456789");
  if(num == 0 || num == std::string_view::npos)
    return fail("bad header");
  const auto shaKey = std::string_view(" gothic_dat_sha256=");
  const auto sha    = first.substr(num);
  if(sha.substr(0, shaKey.size()) != shaKey || sha.size() != shaKey.size() + 64 ||
     !isLowerHex(sha.substr(shaKey.size())))
    return fail("bad header");
  if(lines.size() < 2 || lines[1] != Header)
    return fail("bad header");
  const auto schema = first.substr(0, num);
  if(schema.find_first_not_of('0') == std::string_view::npos || schema.substr(schema.find_first_not_of('0')) != "1")
    return fail("schema v" + std::string(schema) + " not supported");
  if(sha.substr(shaKey.size()) != gothicDatSha)
    return fail("GOTHIC.DAT checksum differs from hints.tsv");

  // rows in file order, then sorted by id (stable: a hint keeps its rows in file order); a sorted insert per row
  // would be quadratic in the table size
  struct Entry {
    std::string_view id;
    Source           source = Source::Dialog;
    Row              row;
    size_t           line = 0;
    };
  std::vector<Entry> entries;
  size_t             rejected = 0;
  for(size_t i = 2; i < lines.size(); ++i) {
    const auto ln = lines[i];
    if(ln.empty() || ln[0] == '#')
      continue;
    const auto bad = "bad row " + std::to_string(i + 1);
    const auto c   = split(ln, '\t');
    if(c.size() < 4 || !isUpperName(c[0]) || !isSource(c[1]) || !isWorld(c[2]))
      return fail(bad);
    Entry e;
    e.id        = c[0];
    e.line      = i + 1;
    e.row.world = std::string(c[2]);
    bool fits   = MapHints::isValidId(c[0]);
    for(size_t k = 3; k < c.size(); ++k) {
      if(!isKey(c[k]) || std::find(e.row.targets.begin(), e.row.targets.end(), c[k]) != e.row.targets.end())
        return fail(bad);
      // the store holds what it can normalise: zone ids in lower case, keys up to MapHints::MaxTargetSize
      fits = fits && !storeTarget(c[k]).empty();
      e.row.targets.emplace_back(c[k]);
      }
    // readers ignore sources they do not know (docs/tech/hints.md)
    if(c[1] == "dialog")
      e.source = Source::Dialog;
    else if(c[1] == "log")
      e.source = Source::Log;
    else
      continue;
    if(!fits) {
      ++rejected;
      continue;
      }
    entries.push_back(std::move(e));
    }

  std::stable_sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) { return a.id < b.id; });
  size_t badLine = 0; // the first line of a duplicate (hint, world) or of a second source for one id
  for(auto& e : entries) {
    if(hints.empty() || hints.back().id != e.id) {
      Hint h;
      h.id     = std::string(e.id);
      h.source = e.source;
      hints.push_back(std::move(h));
      }
    auto& h  = hints.back();
    bool  ok = h.source == e.source;
    for(auto& r : h.rows)
      ok = ok && r.world != e.row.world;
    if(!ok) {
      badLine = badLine == 0 ? e.line : std::min(badLine, e.line);
      continue;
      }
    h.rows.push_back(std::move(e.row));
    ++rows;
    }
  if(badLine != 0)
    return fail("bad row " + std::to_string(badLine));

  ret.ok       = true;
  ret.count    = rows;
  ret.rejected = rejected;
  ret.linked   = readLinks(lines);
  ret.notes    = readNotes(lines);
  return ret;
  }

HintTable::LoadResult HintTable::load(const std::u16string& path, std::string_view gothicDatSha) {
  clear();
  LoadResult ret;
  try {
    const std::filesystem::path p(path);
    std::error_code             ec;
    if(!std::filesystem::is_regular_file(p, ec)) {
      ret.reason = "no table";
      return ret;
      }
    if(std::filesystem::file_size(p, ec) > MaxFileSize && !ec) {
      ret.reason = "too large";
      return ret;
      }
    std::ifstream f(p, std::ios::binary);
    std::string   text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if(!f.good() && !f.eof()) {
      ret.reason = "unreadable";
      return ret;
      }
    return parse(text, gothicDatSha);
    }
  catch(...) {
    clear();
    ret        = LoadResult();
    ret.reason = "unreadable";
    return ret;
    }
  }

const HintTable::Hint* HintTable::find(std::string_view id) const {
  auto it =
    std::lower_bound(hints.begin(), hints.end(), id, [](const Hint& h, std::string_view v) { return h.id < v; });
  return it != hints.end() && it->id == id ? &*it : nullptr;
  }

const HintTable::Hint* HintTable::findNote(std::string_view id) const {
  auto it =
    std::lower_bound(notes.begin(), notes.end(), id, [](const Hint& h, std::string_view v) { return h.id < v; });
  return it != notes.end() && it->id == id ? &*it : nullptr;
  }

const HintTable::Row* HintTable::rowFor(const Hint& h, std::string_view worldKey) {
  for(auto& r : h.rows)
    if(r.world == worldKey)
      return &r;
  for(auto& r : h.rows)
    if(r.world == "*")
      return &r;
  return nullptr;
  }

bool HintTable::hasAnyWorldRow(const Hint& h) {
  for(auto& r : h.rows)
    if(r.world == "*")
      return true;
  return false;
  }

bool HintTable::belongsTo(const Hint& h, std::string_view quest) {
  return !h.quests.empty() && std::find(h.quests.begin(), h.quests.end(), fnv1a32(quest)) != h.quests.end();
  }

std::vector<std::string> HintTable::unseen(const MapHints& store) const {
  std::vector<std::string> ret;
  for(auto& rec : store.hints())
    if((rec.flags & MapHints::FlagSeen) == 0 && find(rec.id) != nullptr)
      ret.push_back(rec.id);
  return ret;
  }

std::string HintTable::storeTarget(std::string_view key) {
  if(key.substr(0, 6) != "place:")
    return MapHints::normalizeTarget(key);
  const auto zone = key.substr(6, key.find('/') - 6);
  return MapHints::normalizeTarget("zone:" + std::string(zone));
  }

HintTable::Unlock HintTable::unlock(MapHints& store, std::string_view id, Source source, std::string_view world,
                                    int64_t time) const {
  Unlock ret;
  auto*  h = find(id);
  if(h == nullptr || h->source != source || h->rows.empty() || store.contains(id))
    return ret;

  // the row of the current world first, then the any-world row (*), else the first row
  const auto here = MapPins::key(world);
  const Row* row  = rowFor(*h, here);
  ret.inWorld     = row != nullptr;
  if(row == nullptr)
    row = &h->rows[0];

  std::string target;
  for(auto& k : row->targets)
    if(target = storeTarget(k); !target.empty())
      break;
  const auto recWorld = row->world == "*" ? here : row->world;
  if(target.empty() || recWorld.empty() || !store.unlock(id, target, recWorld, time))
    return ret;
  ret.stored = true;

  // a target counts as known when an earlier hint has the same key in the same world (table rows, or the stored
  // record of a hint that is no longer in the table); * matches any world on either side
  auto sameWorld = [](std::string_view a, std::string_view b) { return a == b || a == "*" || b == "*"; };
  auto covered   = [&](std::string_view w, std::string_view key) {
    for(auto& rec : store.hints()) {
      if(rec.id == h->id)
        continue;
      if(auto* other = find(rec.id)) {
        for(auto& r : other->rows)
          if(sameWorld(r.world, w) && std::find(r.targets.begin(), r.targets.end(), key) != r.targets.end())
            return true;
        }
      else if(rec.target == storeTarget(key) && sameWorld(rec.world, w)) {
        return true;
        }
      }
    return false;
    };
  for(auto& r : h->rows)
    for(auto& k : r.targets)
      if(!covered(r.world, k))
        ret.notify = true;
  if(!ret.notify)
    store.markSeen(id);
  return ret;
  }

uint32_t HintTable::fnv1a32(std::string_view cp1252) {
  uint32_t h = 0x811C9DC5u;
  for(char ch : cp1252) {
    uint8_t b = uint8_t(ch);
    // gen-hints.py decodes the script strings as cp1252 and encodes them again with 'replace': the five bytes
    // cp1252 leaves undefined come back as '?', so the ids only match if the engine hashes them the same way
    if(b == 0x81 || b == 0x8D || b == 0x8F || b == 0x90 || b == 0x9D)
      b = '?';
    h = (h ^ b) * 0x01000193u;
    }
  return h;
  }

std::string HintTable::logId(std::string_view cp1252) {
  static const char digits[] = "0123456789ABCDEF";
  const uint32_t    h        = fnv1a32(cp1252);
  std::string       ret      = "LOG_";
  for(int i = 7; i >= 0; --i)
    ret.push_back(digits[(h >> (i * 4)) & 0xF]);
  return ret;
  }

static constexpr uint32_t sha256K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

static uint32_t rotr(uint32_t x, uint32_t n) {
  return (x >> n) | (x << (32 - n));
  }

HintSha256::HintSha256()
  :h{0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19} {}

void HintSha256::block(const uint8_t* p) {
  uint32_t w[64];
  for(int i = 0; i < 16; ++i)
    w[i] =
        uint32_t(p[i * 4]) << 24 | uint32_t(p[i * 4 + 1]) << 16 | uint32_t(p[i * 4 + 2]) << 8 | uint32_t(p[i * 4 + 3]);
  for(int i = 16; i < 64; ++i) {
    const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
    const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
    w[i]              = w[i - 16] + s0 + w[i - 7] + s1;
    }
  uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], k = h[7];
  for(int i = 0; i < 64; ++i) {
    const uint32_t t1 = k + (rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25)) + ((e & f) ^ (~e & g)) + sha256K[i] + w[i];
    const uint32_t t2 = (rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));

    k = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;
    }
  h[0] += a;
  h[1] += b;
  h[2] += c;
  h[3] += d;
  h[4] += e;
  h[5] += f;
  h[6] += g;
  h[7] += k;
  }

void HintSha256::update(const void* data, size_t size) {
  auto* p = static_cast<const uint8_t*>(data);
  total += size;
  while(size > 0) {
    const size_t n = std::min(size, buf.size() - used);
    std::copy(p, p + n, buf.begin() + ptrdiff_t(used));
    used += n;
    p += n;
    size -= n;
    if(used == buf.size()) {
      block(buf.data());
      used = 0;
      }
    }
  }

std::string HintSha256::hex() {
  const uint64_t bits = total * 8;
  const uint8_t  pad  = 0x80;
  update(&pad, 1);
  const uint8_t zero = 0;
  while(used != 56)
    update(&zero, 1);
  uint8_t len[8];
  for(int i = 0; i < 8; ++i)
    len[i] = uint8_t(bits >> (56 - i * 8));
  update(len, 8);

  static const char digits[] = "0123456789abcdef";
  std::string       ret;
  for(uint32_t v : h)
    for(int i = 7; i >= 0; --i)
      ret.push_back(digits[(v >> (i * 4)) & 0xF]);
  return ret;
  }
