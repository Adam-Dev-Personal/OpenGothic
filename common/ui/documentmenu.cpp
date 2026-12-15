#include "documentmenu.h"
#include "safearea.h"

#include <Tempest/Brush>
#include <Tempest/Pixmap>

#include "game/gamesession.h"
#include "game/mapfog.h"
#include "ui/mapprojection.h"
#include "world/objects/interactive.h"
#include "world/objects/npc.h"
#include "world/world.h"
#include "utils/gthfont.h"
#include "utils/keycodec.h"
#include "gothic.h"

using namespace Tempest;

DocumentMenu::DocumentMenu(const KeyCodec& key)
  :keycodec(key) {
  setFocusPolicy(NoFocus);
  cursor = Resources::loadTexture("U.TGA");
  }

static MapProjection::Rect projRect(const Rect& r) {
  return MapProjection::Rect{r.x, r.y, r.w, r.h};
  }

void DocumentMenu::show(const DocumentMenu::Show &doc) {
  document = doc;
  active   = true;
  fogValid = false;
  // pins belong to the world of the hero when the document opened
  pinWorld.clear();
  auto world = Gothic::inst().world();
  if(document.showPlayer && world != nullptr && MapProjection::isMapBounds(projRect(document.wbounds)))
    pinWorld = MapPins::key(world->name());
  resetPinUi();
  update();
  }

void DocumentMenu::close() {
  if(!active)
    return;
  active=false;
  resetPinUi();

  if(document.mapView)
    return;
  if(auto pl = Gothic::inst().player())
    pl->setInteraction(nullptr);
  }

void DocumentMenu::keyDownEvent(KeyEvent &e) {
  if(!active){
    e.ignore();
    return;
    }

  syncPins();
  // the label editor takes every key; Esc cancels it
  if(editingLabel) {
    labelKey(e);
    update();
    return;
    }
  if(pickerOpen && e.key == Event::K_ESCAPE) {
    resetPinUi();
    update();
    return;
    }
  if(hasPins() && (e.key == Event::K_Delete || e.key == Event::K_Back)) {
    const int pin = selectedPin >= 0 ? selectedPin : hoverPin;
    if(pin >= 0) {
      removePin(pin);
      update();
      return;
      }
    }
  // with the picker open, Return or a letter starts the label
  if(pickerOpen && (e.key == Event::K_Return || MapPins::isLabelChar(char32_t(e.code)))) {
    startLabelEdit();
    if(e.key != Event::K_Return)
      MapPins::appendLabelChar(editText, char32_t(e.code));
    update();
    return;
    }

  const auto act = keycodec.tr(e);
  if(e.key!=Event::K_ESCAPE && act!=KeyCodec::Inventory && act!=KeyCodec::Map){
    e.ignore();
    return;
    }
  close();
  }

void DocumentMenu::keyUpEvent(KeyEvent&) {
  }

void DocumentMenu::mouseDownEvent(MouseEvent& e) {
  if(!active) {
    e.ignore();
    return;
    }
  if(pinPress(e.pos(), e.button))
    return;
  if(e.button == Event::ButtonRight)
    close();
  }

void DocumentMenu::mouseMoveEvent(MouseEvent& e) {
  if(!active) {
    e.ignore();
    return;
    }
  pinHover(e.pos());
  }

auto DocumentMenu::pageLayout() const -> std::vector<PageRect> {
  std::vector<PageRect> ret;
  const float scale = Gothic::interfaceScale(this);
  float mw = 0, mh = 0;
  for(auto& i:document.pages){
    auto back = Resources::loadTexture((i.flg&F_Backgr) ? i.img : document.img);
    if(!back)
      continue;
    mw += float(back->w())*scale;
    mh = std::max(mh,float(back->h())*scale);
    }

  float k  = std::min(1.f,float(800.f+float(document.margins.xMargin()))*scale/std::max(mw,1.f));

  int   x  = SafeArea::center(w(),int(k*mw),margins().left,margins().right);
  int   y  = SafeArea::center(h(),int(mh),margins().top,margins().bottom);

  for(auto& i:document.pages) {
    auto back = Resources::loadTexture((i.flg&F_Backgr) ? i.img : document.img);
    if(!back)
      continue;
    const int w = int(k*scale*float(back->w()));
    const int h = int(  scale*float(back->h()));
    ret.push_back(PageRect{&i, back, Rect(x, y, w, h)});
    x+=w;
    }
  return ret;
  }

void DocumentMenu::paintEvent(PaintEvent &e) {
  if(!active)
    return;

  syncPins();
  const float scale = Gothic::interfaceScale(this);

  Painter p(e);
  for(auto& pg:pageLayout()) {
    auto& i = *pg.page;
    const GthFont* fnt = nullptr;
    if(i.flg&F_Font)
      fnt = &Resources::font(i.font, Resources::FontType::Normal, scale); else
      fnt = &Resources::font(document.font, Resources::FontType::Normal, scale);
    if(fnt==nullptr)
      fnt = &Resources::font(scale);
    auto back = pg.back;

    auto mgr = (i.flg&F_Margin) ? i.margins : document.margins;
    mgr.left   = int(float(mgr.left)  *scale);
    mgr.right  = int(float(mgr.right) *scale);
    mgr.top    = int(float(mgr.top)   *scale);
    mgr.bottom = int(float(mgr.bottom)*scale);

    const int x = pg.rect.x;
    const int y = pg.rect.y;
    const int w = pg.rect.w;
    const int h = pg.rect.h;

    p.setBrush(*back);
    p.drawRect(x,y,w,h,
               0,0,back->w(),back->h());

    p.setBrush(Color(0.04f,0.04f,0.04f,1));

    fnt->drawText(p,x+mgr.left,
                  y+mgr.top+fnt->pixelSize(),
                  w - mgr.xMargin(),
                  h - mgr.yMargin(),
                  i.text, Tempest::AlignLeft);

    // overlays per page: fog, own pins, hero arrow
    if(document.mapView && document.fog)
      drawFog(p, pg.rect);
    drawPins(p, pg.rect);
    drawPlayer(p, pg.rect);
    }
  drawPicker(p);
  drawTooltip(p);
  }

void DocumentMenu::drawPlayer(Painter& p, const Rect& page) {
  auto pl = Gothic::inst().player();
  if(!document.showPlayer || cursor == nullptr || pl == nullptr)
    return;

  auto  pos = pl->position();
  float wx  = (pos.x - float(document.wbounds.x)) / float(document.wbounds.w);
  float wy  = (pos.z - float(document.wbounds.y)) / float(document.wbounds.h);

  p.setBrush(*cursor);
  int cx = page.x + int(wx * float(page.w));
  int cy = page.y + int(wy * float(page.h));

  p.pushState();
  p.translate(cx, cy);
  p.rotate(-pl->rotation() - 90);
  p.drawRect(-cursor->w() / 2, -cursor->h() / 2, cursor->w(), cursor->h());
  p.popState();
  }

void DocumentMenu::updateFog() {
  auto game  = Gothic::inst().gameSession();
  auto world = Gothic::inst().world();
  if(game == nullptr || world == nullptr)
    return;
  auto& fog = game->mapFog();
  if(fogValid && fogRevision == fog.revision())
    return;

  // one texel per fog cell, oriented like the page; bilinear sampling softens the edges
  const auto&   wb = document.wbounds;
  const int32_t x0 = MapFog::cellOf(float(std::min(wb.x, wb.x + wb.w)));
  const int32_t x1 = MapFog::cellOf(float(std::max(wb.x, wb.x + wb.w)));
  const int32_t z0 = MapFog::cellOf(float(std::min(wb.y, wb.y + wb.h)));
  const int32_t z1 = MapFog::cellOf(float(std::max(wb.y, wb.y + wb.h)));
  const int32_t nx = x1 - x0 + 1;
  const int32_t nz = z1 - z0 + 1;
  if(nx <= 0 || nz <= 0 || nx > 4096 || nz > 4096)
    return;

  auto cellX = [&](int32_t i) { return wb.w > 0 ? x0 + i : x1 - i; };
  auto cellZ = [&](int32_t j) { return wb.h > 0 ? z0 + j : z1 - j; };

  const auto name = world->name();

  std::vector<uint8_t> open(size_t(nx * nz));
  for(int32_t j = 0; j < nz; ++j)
    for(int32_t i = 0; i < nx; ++i) {
      const int32_t cx = cellX(i), cz = cellZ(j);
      bool          o  = fog.isRevealed(name, cx, cz);
      const float   wx = (float(cx) + 0.5f) * float(MapFog::CellSize);
      const float   wz = (float(cz) + 0.5f) * float(MapFog::CellSize);
      for(auto& r : document.fogRegions)
        o |= wx >= float(std::min(r.x, r.x + r.w)) && wx <= float(std::max(r.x, r.x + r.w)) &&
             wz >= float(std::min(r.y, r.y + r.h)) && wz <= float(std::max(r.y, r.y + r.h));
      open[size_t(j * nx + i)] = o ? 1 : 0;
      }

  // dark parchment; fog next to explored cells is lighter, so the border fades over about two cells
  Pixmap pm(uint32_t(nx), uint32_t(nz), TextureFormat::RGBA8);
  auto   px = reinterpret_cast<uint8_t*>(pm.data());
  for(int32_t j = 0; j < nz; ++j)
    for(int32_t i = 0; i < nx; ++i) {
      int closed = 0;
      for(int32_t dj = -1; dj <= 1; ++dj)
        for(int32_t di = -1; di <= 1; ++di) {
          const int32_t ii = i + di, jj = j + dj;
          if(ii < 0 || jj < 0 || ii >= nx || jj >= nz || open[size_t(jj * nx + ii)] == 0)
            ++closed;
          }
      const float a = open[size_t(j * nx + i)] ? 0.f : 0.88f * (0.35f + 0.65f * float(closed - 1) / 8.f);
      auto        p = px + 4 * size_t(j * nx + i);
      p[0]          = 41;
      p[1]          = 31;
      p[2]          = 20;
      p[3]          = uint8_t(a * 255.f);
      }
  fogTex = Resources::loadTexturePm(pm);

  auto texel = [](float v, int32_t c0, int32_t c1, bool up) {
    return up ? (v - float(c0) * float(MapFog::CellSize)) / float(MapFog::CellSize)
              : (float(c1 + 1) * float(MapFog::CellSize) - v) / float(MapFog::CellSize);
    };
  fogUv[0]    = texel(float(wb.x), x0, x1, wb.w > 0);
  fogUv[1]    = texel(float(wb.y), z0, z1, wb.h > 0);
  fogUv[2]    = texel(float(wb.x + wb.w), x0, x1, wb.w > 0);
  fogUv[3]    = texel(float(wb.y + wb.h), z0, z1, wb.h > 0);
  fogRevision = fog.revision();
  fogValid    = true;
  }

void DocumentMenu::drawFog(Painter& p, const Rect& page) {
  updateFog();
  if(!fogValid)
    return;
  p.setBrush(Brush(fogTex, PaintDevice::Alpha, ClampMode::ClampToEdge));
  p.drawRect(page.x, page.y, page.w, page.h, fogUv[0], fogUv[1], fogUv[2], fogUv[3]);
  }

// --- own map pins (T2c) ---

// display names in the Gothic fonts' code page (Windows-1252)
static const char* pinTypeName(MapPins::Type t) {
  switch(t) {
    case MapPins::Type::Merchant: return "H\xE4ndler";
    case MapPins::Type::Teacher:  return "Lehrer";
    case MapPins::Type::Loot:     return "Truhe";
    case MapPins::Type::Quest:    return "Auftrag";
    case MapPins::Type::Danger:   return "Gefahr";
    case MapPins::Type::Note:     return "Notiz";
    case MapPins::Type::Count:    break;
    }
  return "";
  }

static void fillPolygon(Painter& p, const PointF* pt, size_t n, const Color& cl) {
  p.setBrush(Brush(cl, PaintDevice::Alpha));
  for(size_t i = 1; i + 1 < n; ++i)
    p.drawTriangle(pt[0].x, pt[0].y, 0.f, 0.f, pt[i].x, pt[i].y, 0.f, 0.f, pt[i + 1].x, pt[i + 1].y, 0.f, 0.f);
  }

static void fillCircle(Painter& p, float cx, float cy, float r, const Color& cl) {
  PointF pt[16];
  for(size_t i = 0; i < 16; ++i) {
    const float a = float(i) * 6.2831853f / 16.f;
    pt[i]         = PointF(cx + r * std::cos(a), cy + r * std::sin(a));
    }
  fillPolygon(p, pt, 16, cl);
  }

static void fillBox(Painter& p, float x0, float y0, float x1, float y1, const Color& cl) {
  const PointF pt[4] = {PointF(x0, y0), PointF(x1, y0), PointF(x1, y1), PointF(x0, y1)};
  fillPolygon(p, pt, 4, cl);
  }

MapPins* DocumentMenu::pinStore() const {
  auto game = Gothic::inst().gameSession();
  return game != nullptr ? &game->mapPins() : nullptr;
  }

bool DocumentMenu::hasPins() const {
  return active && !pinWorld.empty() && pinStore() != nullptr;
  }

float DocumentMenu::pinRadius() const {
  return 7.f * Gothic::interfaceScale(this);
  }

bool DocumentMenu::pinPos(const Rect& page, const MapPins::Pin& pin, PointF& out) const {
  return MapProjection::worldToPage(projRect(page), projRect(document.wbounds), pin.x, pin.z, out.x, out.y);
  }

int DocumentMenu::pinAt(const Point& pos, int* page) const {
  auto store = pinStore();
  if(!hasPins() || store == nullptr)
    return -1;
  // the nearest pin within the hit radius; pins drawn later (higher index) win ties
  const float hit  = pinRadius() + 4.f * Gothic::interfaceScale(this);
  float       best = hit * hit;
  int         ret  = -1;
  auto&       list = store->pins(pinWorld);
  auto        pgs  = pageLayout();
  for(size_t pg = 0; pg < pgs.size(); ++pg)
    for(size_t i = 0; i < list.size(); ++i) {
      PointF c;
      if(!pinPos(pgs[pg].rect, list[i], c) || !MapProjection::inPage(projRect(pgs[pg].rect), c.x, c.y))
        continue;
      const float dx = c.x - float(pos.x), dy = c.y - float(pos.y);
      if(dx * dx + dy * dy <= best) {
        best = dx * dx + dy * dy;
        ret  = int(i);
        if(page != nullptr)
          *page = int(pg);
        }
      }
  return ret;
  }

bool DocumentMenu::pickerLayout(Rect& panel, int& cell) const {
  auto store = pinStore();
  if(!pickerOpen || store == nullptr || selectedPin < 0 || size_t(selectedPin) >= store->count(pinWorld))
    return false;
  auto pgs = pageLayout();
  if(pgs.empty())
    return false;
  const auto& page = pgs[size_t(std::clamp(pickerPage, 0, int(pgs.size()) - 1))].rect;
  PointF      c;
  if(!pinPos(page, store->pins(pinWorld)[size_t(selectedPin)], c))
    return false;

  const float scale = Gothic::interfaceScale(this);
  const auto& fnt   = Resources::font(scale);
  const int   pad   = int(3.f * scale);
  cell              = int(22.f * scale);
  panel.w           = PickerCells * cell + 2 * pad;
  panel.h           = cell + 3 * pad + fnt.pixelSize();
  const int gap     = int(pinRadius()) + pad * 2;
  // right of the pin, or left of it near the right edge; kept inside the widget
  panel.x = int(c.x) + gap;
  if(panel.x + panel.w > w())
    panel.x = int(c.x) - gap - panel.w;
  panel.y = std::clamp(int(c.y) - (cell + 2 * pad) / 2, 0, std::max(0, h() - panel.h));
  panel.x = std::clamp(panel.x, 0, std::max(0, w() - panel.w));
  return true;
  }

int DocumentMenu::pickerCellAt(const Point& pos) const {
  Rect panel;
  int  cell = 0;
  if(!pickerLayout(panel, cell))
    return -1;
  const int pad = int(3.f * Gothic::interfaceScale(this));
  if(pos.y < panel.y + pad || pos.y >= panel.y + pad + cell || pos.x < panel.x + pad)
    return -1;
  const int i = (pos.x - panel.x - pad) / std::max(cell, 1);
  return i < PickerCells ? i : -1;
  }

void DocumentMenu::resetPinUi() {
  hoverPin     = -1;
  selectedPin  = -1;
  pickerPage   = 0;
  pickerHover  = -1;
  pickerOpen   = false;
  editingLabel = false;
  editText.clear();
  if(auto store = pinStore())
    pinRevision = store->revision();
  }

void DocumentMenu::markPinsChanged() {
  if(auto store = pinStore())
    pinRevision = store->revision();
  }

void DocumentMenu::syncPins() {
  // pins changed elsewhere (debug interface, a load): indices may be stale
  auto store = pinStore();
  if(store != nullptr && store->revision() != pinRevision)
    resetPinUi();
  }

void DocumentMenu::removePin(int index) {
  auto store = pinStore();
  if(store != nullptr && index >= 0)
    store->remove(pinWorld, size_t(index));
  resetPinUi();
  }

void DocumentMenu::startLabelEdit() {
  auto store = pinStore();
  if(store == nullptr || selectedPin < 0 || size_t(selectedPin) >= store->count(pinWorld))
    return;
  editingLabel = true;
  editText     = store->pins(pinWorld)[size_t(selectedPin)].label;
  }

void DocumentMenu::commitLabelEdit() {
  auto store = pinStore();
  if(editingLabel && store != nullptr && selectedPin >= 0)
    store->setLabel(pinWorld, size_t(selectedPin), editText);
  editingLabel = false;
  editText.clear();
  markPinsChanged();
  }

bool DocumentMenu::labelKey(KeyEvent& e) {
  if(e.key == Event::K_ESCAPE) {
    editingLabel = false;
    editText.clear();
    return true;
    }
  if(e.key == Event::K_Return) {
    commitLabelEdit();
    resetPinUi();
    return true;
    }
  if(e.key == Event::K_Back) {
    MapPins::popLabelChar(editText);
    return true;
    }
  return MapPins::appendLabelChar(editText, char32_t(e.code));
  }

void DocumentMenu::pickCell(int cell) {
  auto store = pinStore();
  if(store == nullptr || selectedPin < 0)
    return;
  if(cell == PickerDelete) {
    removePin(selectedPin);
    return;
    }
  if(cell == PickerLabel) {
    if(editingLabel)
      commitLabelEdit();
    else
      startLabelEdit();
    return;
    }
  if(cell < 0 || cell >= int(MapPins::Type::Count))
    return;
  if(editingLabel)
    commitLabelEdit();
  lastType = MapPins::Type(cell);
  store->setType(pinWorld, size_t(selectedPin), lastType);
  resetPinUi();
  }

bool DocumentMenu::pinPress(const Point& pos, Event::MouseButton button) {
  syncPins();
  auto store = pinStore();
  if(!hasPins() || store == nullptr)
    return false;
  mousePos = pos;

  if(button == Event::ButtonLeft) {
    const int cell = pickerCellAt(pos);
    if(cell >= 0) {
      pickCell(cell);
      update();
      return true;
      }
    int        page    = 0;
    const int  pin     = pinAt(pos, &page);
    const bool wasOpen = pickerOpen;
    if(pickerOpen) {
      // a click outside the picker closes it (and keeps a typed label); a click on a pin selects that one
      if(editingLabel)
        commitLabelEdit();
      resetPinUi();
      }
    if(pin >= 0) {
      selectedPin = pin;
      pickerPage  = page;
      pickerOpen  = true;
      hoverPin    = pin;
      update();
      return true;
      }
    if(wasOpen) {
      update();
      return true;
      }
    // an empty spot of a page inside the world bounds: a new pin
    auto pgs = pageLayout();
    for(size_t pg = 0; pg < pgs.size(); ++pg) {
      const auto pr = projRect(pgs[pg].rect);
      float      wx = 0, wz = 0;
      if(!MapProjection::inPage(pr, float(pos.x), float(pos.y)) ||
         !MapProjection::pageToWorld(pr, projRect(document.wbounds), float(pos.x), float(pos.y), wx, wz) ||
         !MapProjection::inWorld(projRect(document.wbounds), wx, wz))
        continue;
      MapPins::Pin p;
      p.x           = wx;
      p.z           = wz;
      p.type        = lastType;
      const int idx = store->add(pinWorld, p);
      if(idx >= 0) {
        markPinsChanged();
        selectedPin = idx;
        pickerPage  = int(pg);
        pickerOpen  = true;
        hoverPin    = idx;
        }
      break;
      }
    update();
    return true;
    }

  if(button == Event::ButtonRight) {
    // on a pin: delete it and keep the document open; with the picker open: close the picker
    const int pin = pinAt(pos);
    if(pin >= 0) {
      removePin(pin);
      update();
      return true;
      }
    if(pickerOpen) {
      if(editingLabel)
        commitLabelEdit();
      resetPinUi();
      update();
      return true;
      }
    return false;
    }
  return true;
  }

void DocumentMenu::pinHover(const Point& pos) {
  syncPins();
  mousePos       = pos;
  const int cell = pickerCellAt(pos);
  const int pin  = cell >= 0 ? -1 : pinAt(pos);
  if(cell != pickerHover || pin != hoverPin)
    update();
  pickerHover = cell;
  hoverPin    = pin;
  if(hoverPin >= 0)
    update();
  }

bool DocumentMenu::pointerAt(float u, float v, Event::MouseButton button) {
  auto pgs = pageLayout();
  if(!active || pgs.empty())
    return false;
  float px = 0, py = 0;
  MapProjection::fractionToPage(projRect(pgs[0].rect), u, v, px, py);
  const Point pos(int(std::lround(px)), int(std::lround(py)));
  pinHover(pos);
  if(button == Event::ButtonNone)
    return true;
  if(pinPress(pos, button))
    return true;
  if(button == Event::ButtonRight)
    close();
  return true;
  }

auto DocumentMenu::pinUiState() const -> PinUiState {
  PinUiState st;
  st.hover    = hoverPin;
  st.selected = pickerOpen ? selectedPin : -1;
  st.picker   = pickerOpen;
  st.editing  = editingLabel;
  Rect panel;
  int  cell = 0;
  auto pgs  = pageLayout();
  if(!pgs.empty() && pickerLayout(panel, cell)) {
    const auto& page = pgs[0].rect;
    const int   pad  = int(3.f * Gothic::interfaceScale(this));
    for(int i = 0; i < PickerCells; ++i) {
      const float cx = float(panel.x + pad + i * cell) + float(cell) * 0.5f;
      const float cy = float(panel.y + pad) + float(cell) * 0.5f;
      std::string id = i == PickerLabel ? "label" : i == PickerDelete ? "delete" : MapPins::typeId(MapPins::Type(i));
      st.cells.emplace_back(std::move(id), PointF((cx - float(page.x)) / float(std::max(page.w, 1)),
                                                  (cy - float(page.y)) / float(std::max(page.h, 1))));
      }
    }
  return st;
  }

void DocumentMenu::drawPinIcon(Painter& p, float cx, float cy, float r, MapPins::Type type, bool highlight) const {
  const Color dark(0.08f, 0.06f, 0.04f, 1.f);
  const float o = std::max(1.5f, r * 0.22f); // outline width
  if(highlight)
    fillCircle(p, cx, cy, r + o * 2.5f, Color(1.f, 1.f, 0.85f, 0.85f));

  switch(type) {
    case MapPins::Type::Merchant: {
      // gold coin
      fillCircle(p, cx, cy, r + o, dark);
      fillCircle(p, cx, cy, r, Color(0.95f, 0.76f, 0.18f, 1.f));
      fillCircle(p, cx, cy, r * 0.45f, Color(0.75f, 0.55f, 0.08f, 1.f));
      break;
      }
    case MapPins::Type::Teacher: {
      // blue book
      fillBox(p, cx - r - o, cy - r * 0.8f - o, cx + r + o, cy + r * 0.8f + o, dark);
      fillBox(p, cx - r, cy - r * 0.8f, cx + r, cy + r * 0.8f, Color(0.25f, 0.45f, 0.95f, 1.f));
      fillBox(p, cx - o * 0.5f, cy - r * 0.8f, cx + o * 0.5f, cy + r * 0.8f, Color(0.9f, 0.9f, 1.f, 1.f));
      break;
      }
    case MapPins::Type::Loot: {
      // chest: brown box, gold band
      fillBox(p, cx - r - o, cy - r * 0.75f - o, cx + r + o, cy + r * 0.75f + o, dark);
      fillBox(p, cx - r, cy - r * 0.75f, cx + r, cy + r * 0.75f, Color(0.55f, 0.32f, 0.12f, 1.f));
      fillBox(p, cx - r, cy - r * 0.15f, cx + r, cy + r * 0.1f, Color(0.95f, 0.76f, 0.18f, 1.f));
      break;
      }
    case MapPins::Type::Quest: {
      // green diamond with a white mark
      const PointF out[4] = {PointF(cx, cy - r - o * 1.4f), PointF(cx + r + o * 1.4f, cy), PointF(cx, cy + r + o * 1.4f),
                             PointF(cx - r - o * 1.4f, cy)};
      const PointF in[4]  = {PointF(cx, cy - r), PointF(cx + r, cy), PointF(cx, cy + r), PointF(cx - r, cy)};
      fillPolygon(p, out, 4, dark);
      fillPolygon(p, in, 4, Color(0.2f, 0.75f, 0.3f, 1.f));
      fillBox(p, cx - o * 0.5f, cy - r * 0.55f, cx + o * 0.5f, cy + r * 0.15f, Color(1.f, 1.f, 1.f, 1.f));
      fillBox(p, cx - o * 0.5f, cy + r * 0.3f, cx + o * 0.5f, cy + r * 0.5f, Color(1.f, 1.f, 1.f, 1.f));
      break;
      }
    case MapPins::Type::Danger: {
      // red triangle
      const PointF out[3] = {PointF(cx, cy - r - o * 2.f), PointF(cx + r + o * 1.7f, cy + r * 0.8f + o),
                             PointF(cx - r - o * 1.7f, cy + r * 0.8f + o)};
      const PointF in[3]  = {PointF(cx, cy - r), PointF(cx + r, cy + r * 0.8f), PointF(cx - r, cy + r * 0.8f)};
      fillPolygon(p, out, 3, dark);
      fillPolygon(p, in, 3, Color(0.9f, 0.15f, 0.1f, 1.f));
      break;
      }
    case MapPins::Type::Note:
    case MapPins::Type::Count: {
      // parchment sheet with lines
      fillBox(p, cx - r * 0.75f - o, cy - r - o, cx + r * 0.75f + o, cy + r + o, dark);
      fillBox(p, cx - r * 0.75f, cy - r, cx + r * 0.75f, cy + r, Color(0.96f, 0.93f, 0.82f, 1.f));
      for(float ly : {-0.45f, 0.f, 0.45f})
        fillBox(p, cx - r * 0.45f, cy + r * ly - o * 0.3f, cx + r * 0.45f, cy + r * ly + o * 0.3f, dark);
      break;
      }
    }
  }

void DocumentMenu::drawPins(Painter& p, const Rect& page) {
  auto store = pinStore();
  if(!hasPins() || store == nullptr)
    return;
  const float r    = pinRadius();
  auto&       list = store->pins(pinWorld);
  const auto  pr   = projRect(page);
  p.pushState();
  p.setScissor(page);
  for(size_t i = 0; i < list.size(); ++i) {
    PointF c;
    if(!pinPos(page, list[i], c) || !MapProjection::inPage(pr, c.x, c.y))
      continue;
    const bool hl = int(i) == hoverPin || (pickerOpen && int(i) == selectedPin);
    drawPinIcon(p, c.x, c.y, r, list[i].type, hl);
    }
  p.popState();
  }

void DocumentMenu::drawPicker(Painter& p) {
  Rect panel;
  int  cell = 0;
  if(!pickerLayout(panel, cell))
    return;
  auto&       pin   = pinStore()->pins(pinWorld)[size_t(selectedPin)];
  const float scale = Gothic::interfaceScale(this);
  const int   pad   = int(3.f * scale);
  const auto& fnt   = Resources::font(scale);

  fillBox(p, float(panel.x), float(panel.y), float(panel.x + panel.w), float(panel.y + panel.h),
          Color(0.08f, 0.06f, 0.04f, 0.88f));
  for(int i = 0; i < PickerCells; ++i) {
    const float x0 = float(panel.x + pad + i * cell);
    const float y0 = float(panel.y + pad);
    const bool  on = i < int(MapPins::Type::Count) && MapPins::Type(i) == pin.type;
    if(on || i == pickerHover || (i == PickerLabel && editingLabel))
      fillBox(p, x0 + 1.f, y0 + 1.f, x0 + float(cell) - 1.f, y0 + float(cell) - 1.f,
              on ? Color(0.85f, 0.7f, 0.35f, 0.55f) : Color(1.f, 1.f, 1.f, 0.2f));
    const float cx = x0 + float(cell) * 0.5f;
    const float cy = y0 + float(cell) * 0.5f;
    if(i < int(MapPins::Type::Count)) {
      drawPinIcon(p, cx, cy, float(cell) * 0.3f, MapPins::Type(i), false);
      }
    else {
      const char* txt = i == PickerLabel ? "Aa" : "X";
      auto&      f = Resources::font(i == PickerDelete ? Resources::FontType::Red : Resources::FontType::Normal, scale);
      const auto sz = f.textSize(txt);
      f.drawText(p, int(cx) - sz.w / 2, int(cy) + f.pixelSize() / 2, txt);
      }
    }

  // second row: the label being edited, or type and label
  std::string text;
  if(editingLabel)
    text = MapPins::labelToCp1252(editText) + "_";
  else if(pickerHover >= 0 && pickerHover < int(MapPins::Type::Count))
    text = pinTypeName(MapPins::Type(pickerHover));
  else if(pickerHover == PickerLabel)
    text = "Beschriften (Enter)";
  else if(pickerHover == PickerDelete)
    text = "L\xF6schen (Entf)";
  else
    text = pin.label.empty() ? std::string(pinTypeName(pin.type))
                             : std::string(pinTypeName(pin.type)) + ": " + MapPins::labelToCp1252(pin.label);
  fnt.drawText(p, panel.x + pad * 2, panel.y + panel.h - pad, text);
  }

void DocumentMenu::drawTooltip(Painter& p) {
  auto store = pinStore();
  if(!hasPins() || store == nullptr || hoverPin < 0 || size_t(hoverPin) >= store->count(pinWorld))
    return;
  if(pickerOpen && hoverPin == selectedPin)
    return;
  auto&       pin   = store->pins(pinWorld)[size_t(hoverPin)];
  const float scale = Gothic::interfaceScale(this);
  const auto& fnt   = Resources::font(scale);
  std::string text  = pinTypeName(pin.type);
  if(!pin.label.empty())
    text += ": " + MapPins::labelToCp1252(pin.label);
  const int  pad = int(4.f * scale);
  const auto sz  = fnt.textSize(text);
  Rect r(mousePos.x + int(14.f * scale), mousePos.y + int(14.f * scale), sz.w + 2 * pad, fnt.pixelSize() + 2 * pad);
  if(r.x + r.w > w())
    r.x = mousePos.x - r.w - pad;
  if(r.y + r.h > h())
    r.y = mousePos.y - r.h - pad;
  fillBox(p, float(r.x), float(r.y), float(r.x + r.w), float(r.y + r.h), Color(0.08f, 0.06f, 0.04f, 0.88f));
  fnt.drawText(p, r.x + pad, r.y + pad + fnt.pixelSize(), text);
  }
