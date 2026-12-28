#pragma once

#include <algorithm>
#include <array>
#include <cstddef>

// The list panel on the left of the map (docs/tech/map.md "Quest list"): two sections below each other, "Quests"
// (L25-T1) and "General information" (L32-T1), that fold and scroll on their own. The rules in lines of equal height;
// no Tempest or game code (unit-tested in tests/debuginterface). Drawing and input are DocumentMenu's.
namespace MapListPanel {

enum Section : int {
  Quests       = 0,
  Notes        = 1,
  SectionCount = 2,
  };

static constexpr int DeltaPerRow = 40; // wheel: three rows per notch of 120

struct State {
  bool open   = true;
  int  scroll = 0; // first visible row, as asked for; Layout::first is what fits
  int  wheel  = 0; // wheel movement below one row
  };
using States = std::array<State, SectionCount>;
using Counts = std::array<int, SectionCount>;

// What is under the pointer; row is an index into the section's list.
struct Hit {
  static constexpr int Header = -1; // the title row of the section
  static constexpr int Panel  = -2; // on the panel, but on nothing to click
  static constexpr int None   = -3; // not on the panel

  int section = Quests;
  int row     = None;

  bool onPanel() const { return row != None; }
  bool operator==(const Hit&) const = default;
  };

struct Layout {
  std::array<int, SectionCount> head  = {}; // line of the title row
  std::array<int, SectionCount> rows  = {}; // visible rows below it; an empty open list has one for its "none" text
  std::array<int, SectionCount> first = {}; // index of the first visible row
  int                           lines = 0;  // of the whole panel
  };

// space: lines there are for the panel. Each open section gets at least one row, whatever the space; a section that
// needs less than half of the rest leaves its share to the other one.
inline Layout layout(int space, const Counts& count, const States& st) {
  Layout    ret;
  const int q     = st[Quests].open ? std::max(1, count[Quests]) : 0;
  const int n     = st[Notes].open ? std::max(1, count[Notes]) : 0;
  const int avail = std::max(space - SectionCount, (q > 0 ? 1 : 0) + (n > 0 ? 1 : 0));

  ret.rows[Notes]  = std::min(n, std::max(avail / 2, avail - q));
  ret.rows[Quests] = std::min(q, avail - ret.rows[Notes]);
  int line         = 0;
  for(size_t i = 0; i < SectionCount; ++i) {
    ret.head[i]  = line;
    ret.first[i] = std::clamp(st[i].scroll, 0, std::max(0, count[i] - ret.rows[i]));
    line += 1 + ret.rows[i];
    }
  ret.lines = line;
  return ret;
  }

// line: counted from the top of the panel
inline Hit hit(const Layout& l, const Counts& count, int line) {
  if(line < 0 || line >= l.lines)
    return Hit();
  const int  s = line < l.head[Notes] ? Quests : Notes;
  const auto i = size_t(s);
  if(line == l.head[i])
    return Hit{s, Hit::Header};
  const int row = l.first[i] + line - l.head[i] - 1;
  return Hit{s, row < count[i] ? row : Hit::Panel};
  }

// The wheel over a section scrolls that one only, a folded one not at all.
inline void scroll(int space, const Counts& count, States& st, int section, int delta) {
  auto& s = st[size_t(section)];
  if(!s.open)
    return;
  s.wheel += delta;
  s.scroll = layout(space, count, st).first[size_t(section)] - s.wheel / DeltaPerRow;
  s.scroll = layout(space, count, st).first[size_t(section)];
  s.wheel %= DeltaPerRow;
  }

} // namespace MapListPanel
