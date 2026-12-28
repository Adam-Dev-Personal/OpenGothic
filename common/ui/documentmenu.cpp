#include "documentmenu.h"
#include "safearea.h"

#include <Tempest/Application>
#include <Tempest/Brush>
#include <Tempest/Pixmap>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include <zenkit/Texture.hh>
#include <zenkit/Vfs.hh>

#include "game/gamesession.h"
#include "game/mapfog.h"
#include "game/mapitemrects.h"
#include "ui/mapprojection.h"
#include "world/objects/interactive.h"
#include "world/objects/npc.h"
#include "world/world.h"
#include "utils/fileext.h"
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

static MapView::RectF rectF(const Rect& r) {
  return MapView::RectF{float(r.x), float(r.y), float(r.w), float(r.h)};
  }

static bool inRectF(const MapView::RectF& r, float x, float y) {
  return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h;
  }

void DocumentMenu::show(const DocumentMenu::Show &doc) {
  document = doc;
  active   = true;
  fogValid = false;
  // zoom and pan are not saved: every document opens showing the whole map
  view.reset();
  clearSelection();
  parent.reset();
  subMap.clear();
  leftDown  = false;
  dragging  = false;
  lastClick = LastClick();
  // pins belong to the world of the hero when the document opened
  pinWorld.clear();
  auto world = Gothic::inst().world();
  if(document.showPlayer && world != nullptr && MapProjection::isMapBounds(projRect(document.wbounds)))
    pinWorld = MapPins::key(world->name());
  resetPinUi();
  hoverZone      = -1;
  hoverPlaceZone = -1;
  hoverPlace     = -1;
  chestValid     = false; // the chests may have changed since the map was last open
  hoverNpc.clear();
  hintView.reset();
  for(auto& s : listState) {
    s.scroll = 0;
    s.wheel  = 0;
    }
  listHover = MapListPanel::Hit();
  focusPendingHint();
  update();
  }

void DocumentMenu::close() {
  if(!active)
    return;
  active=false;
  leftDown = false;
  dragging = false;
  clearSelection();
  parent.reset();
  subMap.clear();
  resetPinUi();
  hoverZone      = -1;
  hoverPlaceZone = -1;
  hoverPlace     = -1;
  hoverNpc.clear();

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
  // Esc closes the topmost popup first (confirmation, menu, picker), then the map (D111 #8)
  if(e.key == Event::K_ESCAPE && (confirmOpen || menuOpen || pickerOpen)) {
    if(confirmOpen)
      confirmOpen = false;
    else if(menuOpen)
      menuOpen = false;
    else
      resetPinUi();
    update();
    return;
    }
  if(confirmOpen) {
    // the dialog is modal: only Esc (above) and the map keys below get through
    const auto a = keycodec.tr(e);
    if(a != KeyCodec::Inventory && a != KeyCodec::Map) {
      e.accept();
      return;
      }
    }
  if(hasPins() && (e.key == Event::K_Delete || e.key == Event::K_Back)) {
    const int pin = selectedPin >= 0 ? selectedPin : hoverPin;
    if(pin >= 0) {
      requestRemovePin(pin);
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
  // zoom (T14): Home shows the whole map again, +/- zoom around the middle of the map
  if(isMap()) {
    const auto     viewR  = viewRect(pageLayout());
    const Point    centre = Point(int(viewR.x + viewR.w * 0.5f), int(viewR.y + viewR.h * 0.5f));
    const char32_t ch     = char32_t(e.code);
    if(e.key == Event::K_Home) {
      resetView();
      return;
      }
    // Esc steps back before it closes: sub-map -> world map, zoom or selection -> whole map (L15-T4). The focus of a
    // pending hint is no step of the player's: Esc closes then, so the dialog goes on (L15-H3)
    if(e.key == Event::K_ESCAPE && !isHintView() && backStep())
      return;
    if(ch == U'+' || ch == U'=') {
      zoomBy(MapView::Step, centre);
      return;
      }
    if(ch == U'-') {
      zoomBy(1.f / MapView::Step, centre);
      return;
      }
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
  if(popupPress(e.pos(), e.button))
    return;
  if(e.button == Event::ButtonLeft && isMap()) {
    // on maps the left button acts on release, so dragging can pan the map instead (T14)
    leftDown = true;
    dragging = false;
    pressPos = e.pos();
    dragPos  = e.pos();
    return;
    }
  if(e.button == Event::ButtonRight) {
    close(); // other documents (letters): right click closes; maps never do (popupPress)
    return;
    }
  pinPress(e.pos(), e.button);
  }

void DocumentMenu::mouseUpEvent(MouseEvent& e) {
  if(!active || e.button != Event::ButtonLeft || !leftDown)
    return;
  const bool wasDrag = dragging;
  leftDown           = false;
  dragging           = false;
  if(!wasDrag && !listAt(e.pos()).onPanel())
    leftClick(e.pos());
  update();
  }

void DocumentMenu::mouseDragEvent(MouseEvent& e) {
  if(!active || !leftDown) {
    e.ignore();
    return;
    }
  const Point d = e.pos() - pressPos;
  if(!dragging && d.x * d.x + d.y * d.y > DragThreshold * DragThreshold && pickerCellAt(pressPos) < 0) {
    // past the threshold the press is a pan, not a click; pins under the pointer are not hovered meanwhile
    dragging       = true;
    menuOpen       = false;
    hoverPin       = -1;
    pickerHover    = -1;
    hoverZone      = -1;
    hoverPlaceZone = -1;
    hoverPlace     = -1;
    hoverNpc.clear();
    }
  if(!dragging) {
    e.ignore(); // below the threshold: hover as usual (mouseMoveEvent)
    return;
    }
  view.panBy(viewRect(pageLayout()), float(e.x - dragPos.x), float(e.y - dragPos.y));
  dragPos  = e.pos();
  mousePos = e.pos();
  update();
  }

void DocumentMenu::mouseMoveEvent(MouseEvent& e) {
  if(!active) {
    e.ignore();
    return;
    }
  pinHover(e.pos());
  }

void DocumentMenu::mouseWheelEvent(MouseEvent& e) {
  if(!active || !isMap()) {
    e.ignore();
    return;
    }
  mousePos = e.pos();
  if(const auto hit = listAt(e.pos()); hit.onPanel()) {
    ListGeometry g;
    listLayout(g);
    MapListPanel::scroll(g.space, g.count, listState, hit.section, e.delta);
    pinHover(e.pos());
    return;
    }
  zoomBy(MapView::wheelFactor(e.delta), e.pos());
  }

bool DocumentMenu::isMap() const {
  return active && (document.mapView || MapProjection::isMapBounds(projRect(document.wbounds)));
  }

auto DocumentMenu::viewRect(const std::vector<PageRect>& pgs) -> MapView::RectF {
  if(pgs.empty())
    return MapView::RectF();
  int x0 = pgs[0].rect.x, y0 = pgs[0].rect.y, x1 = x0 + pgs[0].rect.w, y1 = y0 + pgs[0].rect.h;
  for(auto& pg : pgs) {
    x0 = std::min(x0, pg.rect.x);
    y0 = std::min(y0, pg.rect.y);
    x1 = std::max(x1, pg.rect.x + pg.rect.w);
    y1 = std::max(y1, pg.rect.y + pg.rect.h);
    }
  return MapView::RectF{float(x0), float(y0), float(x1 - x0), float(y1 - y0)};
  }

void DocumentMenu::zoomBy(float factor, const Point& at) {
  menuOpen = false;
  view.zoomAt(viewRect(pageLayout()), float(at.x), float(at.y), view.zoom * factor);
  pinHover(mousePos);
  update();
  }

bool DocumentMenu::setMapZoom(float level, float u, float v) {
  if(!isMap())
    return false;
  menuOpen = false;
  view.setCenter(level, u, v);
  pinHover(mousePos);
  update();
  return true;
  }

void DocumentMenu::leftClick(const Point& pos) {
  syncPins();
  const uint64_t now   = Application::tickCount();
  const Point    d     = pos - lastClick.pos;
  const int      slack = 2 * DragThreshold;
  if(lastClick.empty && now - lastClick.time <= DoubleClickMs && d.x * d.x + d.y * d.y <= slack * slack) {
    // double click on empty parchment: show the whole map again
    resetView();
    lastClick = LastClick();
    pinHover(pos);
    return;
    }

  LastClick click;
  click.time  = now;
  click.pos   = pos;
  const bool onMap =
      inRectF(viewRect(pageLayout()), float(pos.x), float(pos.y)) && pickerCellAt(pos) < 0 && pinAt(pos) < 0;
  // only a click outside every discovered zone counts for the double click reset: a click on a zone zooms to it
  click.empty        = onMap && zoneAt(pos) < 0;
  const bool wasOpen = pickerOpen;
  const bool handled = pinPress(pos, Event::ButtonLeft);
  if(onMap && !handled && !wasOpen)
    leftClickMap(pos);
  lastClick = click;
  }

void DocumentMenu::leftClickMap(const Point& pos) {
  // L15-T4 (D-028): zoom to the discovered zone under the pointer and highlight it; nothing on parchment outside
  // every zone. The zone's own map item (city map), when the hero opened it, is shown instead of the world map.
  const int zi = zoneAt(pos);
  if(zi < 0)
    return;
  const auto& zone = MapZones::all()[size_t(zi)];
  if(zi == selectedZone && view.isZoomed())
    return; // the selected area is already shown
  showSubMap(zone);
  focusOn(FocusTarget::ofZone(zone.id), true);
  }

// The zone's own map item when the hero used it once: swaps the document, keeps the world map as parent.
bool DocumentMenu::showSubMap(const MapZones::Zone& zone) {
  auto game  = Gothic::inst().gameSession();
  auto world = Gothic::inst().world();
  auto pl    = Gothic::inst().player();
  auto item  = MapItemRects::forZone(zone);
  if(game == nullptr || world == nullptr || pl == nullptr || item == nullptr || !isMap() || pinWorld.empty() ||
     !game->mapOpenedItems().contains(MapOpenedItems::upper(item->item)))
    return false;
  const auto& wb = document.wbounds;
  if(wb.x == item->left && wb.y == item->top && wb.w == item->right - item->left && wb.h == item->bottom - item->top)
    return false; // this document is the sub-map already
  Show doc;
  if(!world->script().captureMapItem(*pl, item->item, doc) || !MapProjection::isMapBounds(projRect(doc.wbounds)) ||
     doc.pages.empty())
    return false;
  if(doc.wbounds.x != item->left || doc.wbounds.y != item->top || doc.wbounds.w != item->right - item->left ||
     doc.wbounds.h != item->bottom - item->top)
    return false; // the script's bounds differ from the table: plain zoom is safer than a wrong zone fit

  ParentMap pm;
  pm.doc          = document;
  pm.view         = view;
  pm.selection    = selection;
  pm.selectedZone = selectedZone;
  parent          = std::move(pm);
  subMap          = MapOpenedItems::upper(item->item);

  // as show(), but the world, the pins and the hero stay
  document = doc;
  fogValid = false;
  view.reset();
  clearSelection();
  closePopups();
  hoverZone      = -1;
  hoverPlaceZone = -1;
  hoverPlace     = -1;
  hoverNpc.clear();
  update();
  return true;
  }

void DocumentMenu::popSubMap() {
  if(!parent)
    return;
  document     = std::move(parent->doc);
  view         = parent->view;
  selection    = std::move(parent->selection);
  selectedZone = parent->selectedZone;
  parent.reset();
  subMap.clear();
  fogValid = false;
  closePopups();
  pinHover(mousePos);
  update();
  }

void DocumentMenu::clearSelection() {
  selection.clear();
  selectedZone = -1;
  }

bool DocumentMenu::backStep() {
  if(!isMap() || (!parent && !hasSelection() && !view.isZoomed()))
    return false;
  if(parent) {
    popSubMap();
    return true;
    }
  clearSelection();
  view.reset();
  pinHover(mousePos);
  update();
  return true;
  }

void DocumentMenu::resetView() {
  if(!isMap())
    return;
  popSubMap();
  clearSelection();
  view.reset();
  pinHover(mousePos);
  update();
  }

std::string_view DocumentMenu::selectedZoneId() const {
  auto all = MapZones::all();
  return selectedZone >= 0 && size_t(selectedZone) < all.size() ? all[size_t(selectedZone)].id : std::string_view();
  }

auto DocumentMenu::highlightPoly() const -> std::span<const MapZones::Point> {
  if(!selection.empty())
    return selection;
  if(auto zone = hoveredZone())
    return zone->outline;
  return {};
  }

int DocumentMenu::highlightIndex() const {
  return !selection.empty() ? selectedZone : hoverZone;
  }

bool DocumentMenu::focusOn(const FocusTarget& target, bool highlight) {
  auto pgs = pageLayout();
  if(!isMap() || pgs.empty())
    return false;
  std::vector<MapZones::Point> poly;
  int                          zoneIdx = -1;
  if(!target.zone.empty()) {
    auto all = MapZones::all();
    for(size_t i = 0; i < all.size(); ++i)
      if(all[i].world == pinWorld && all[i].id == target.zone) {
        poly.assign(all[i].outline.begin(), all[i].outline.end());
        zoneIdx = int(i);
        }
    }
  else if(std::isfinite(target.x) && std::isfinite(target.z) && std::isfinite(target.w) && std::isfinite(target.h) &&
          target.w != 0 && target.h != 0) {
    const float x0 = std::min(target.x, target.x + target.w), x1 = std::max(target.x, target.x + target.w);
    const float z0 = std::min(target.z, target.z + target.h), z1 = std::max(target.z, target.z + target.h);
    poly           = {{x0, z0}, {x1, z0}, {x1, z1}, {x0, z1}};
    }
  if(poly.size() < 3)
    return false;

  // bounding box on the first page, clipped to it
  const auto page = projRect(pgs[0].rect);
  float      bx0 = 0, by0 = 0, bx1 = 0, by1 = 0;
  bool       first = true;
  for(auto& pt : poly) {
    float lx = 0, ly = 0;
    if(!MapProjection::worldToPage(page, projRect(document.wbounds), pt.x, pt.z, lx, ly))
      return false;
    bx0   = first ? lx : std::min(bx0, lx);
    bx1   = first ? lx : std::max(bx1, lx);
    by0   = first ? ly : std::min(by0, ly);
    by1   = first ? ly : std::max(by1, ly);
    first = false;
    }
  bx0 = std::max(bx0, float(page.x));
  by0 = std::max(by0, float(page.y));
  bx1 = std::min(bx1, float(page.x + page.w));
  by1 = std::min(by1, float(page.y + page.h));
  if(!(bx1 > bx0) || !(by1 > by0))
    return false; // outside the page

  closePopups();
  if(!view.fitRect(viewRect(pgs), MapView::RectF{bx0, by0, bx1 - bx0, by1 - by0}, 0.2f))
    return false;
  if(highlight) {
    selection    = std::move(poly);
    selectedZone = zoneIdx;
    }
  else
    clearSelection();
  pinHover(mousePos);
  update();
  return true;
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

  Painter    p(e);
  const auto pgs   = pageLayout();
  const auto viewR = viewRect(pgs);
  // zoomed in, the pages are larger than the view: clip them to it (T14)
  const bool clip = view.isZoomed();
  if(clip) {
    p.pushState();
    p.setScissor(int(viewR.x), int(viewR.y), int(viewR.w), int(viewR.h));
    }
  for(auto& pg:pgs) {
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

    const auto sr = view.toScreen(viewR, rectF(pg.rect));
    const int  x  = int(sr.x);
    const int  y  = int(sr.y);
    const int  w  = int(sr.w);
    const int  h  = int(sr.h);

    p.setBrush(*back);
    p.drawRect(sr.x, sr.y, sr.w, sr.h, 0.f, 0.f, float(back->w()), float(back->h()));

    p.setBrush(Color(0.04f,0.04f,0.04f,1));

    fnt->drawText(p,x+mgr.left,
                  y+mgr.top+fnt->pixelSize(),
                  w - mgr.xMargin(),
                  h - mgr.yMargin(),
                  i.text, Tempest::AlignLeft);

    // overlays per page: zone shading, fog, zones, chests, NPC tags, own pins, hero arrow
    drawZoneShade(p, viewR, pg.rect, *back);
    if(document.mapView && document.fog)
      drawFog(p, sr);
    drawHintAreas(p, viewR, pg.rect);
    drawZones(p, viewR, pg.rect);
    drawChests(p, viewR, pg.rect);
    drawNpcs(p, viewR, pg.rect);
    drawHintMarkers(p, viewR, pg.rect);
    drawPins(p, viewR, pg.rect);
    drawWaypoint(p, viewR, pg.rect);
    drawPlayer(p, viewR, pg.rect);
    }
  if(clip)
    p.popState();
  drawLists(p);
  drawPicker(p);
  drawTooltip(p);
  drawPopups(p);
  }

static void drawHeroArrow(Painter& p, float cx, float cy, float dx, float dy, float size);

void DocumentMenu::drawPlayer(Painter& p, const MapView::RectF& viewR, const Rect& page) {
  auto pl = Gothic::inst().player();
  if(!document.showPlayer || pl == nullptr || document.wbounds.w == 0 || document.wbounds.h == 0)
    return;

  auto  pos = pl->position();
  float wx  = (pos.x - float(document.wbounds.x)) / float(document.wbounds.w);
  float wy  = (pos.z - float(document.wbounds.y)) / float(document.wbounds.h);

  float sx = 0, sy = 0;
  view.toScreen(viewR, float(page.x) + wx * float(page.w), float(page.y) + wy * float(page.h), sx, sy);

  // facing as a step on the page: the same world to page mapping as the position, so the arrow follows the
  // map's orientation (G2 maps have a negative wbounds.h). Zoom scales both axes alike.
  const float rot = pl->rotationRad();
  const float dx  = std::cos(rot) * float(page.w) / float(document.wbounds.w);
  const float dy  = std::sin(rot) * float(page.h) / float(document.wbounds.h);

  // constant on screen at zoom 1, grows mildly (fourth root of the zoom, x1.4 at the largest zoom)
  const float size = 12.f * Gothic::interfaceScale(this) * std::pow(std::max(view.zoom, MapView::MinZoom), 0.25f);
  drawHeroArrow(p, sx, sy, dx, dy, size);
  }

void DocumentMenu::loadFogMask() {
  // alpha of the page texture: the fog covers only the parchment, not its transparent torn border (D-019)
  std::string name;
  if(!document.pages.empty())
    name = (document.pages[0].flg & F_Backgr) ? document.pages[0].img : document.img;
  if(name == maskName)
    return;
  maskName = name;
  maskAlpha.clear();
  maskW = 0;
  maskH = 0;
  // compiled textures only (as Resources loads them: NAME.TGA -> NAME-C.TEX); otherwise no mask
  if(!FileExt::hasExt(name, "TGA"))
    return;
  std::string tex = name;
  tex.resize(tex.size() + 2);
  std::memcpy(&tex[0] + tex.size() - 6, "-C.TEX", 6);
  const auto* entry = Resources::vdfsIndex().find(tex);
  if(entry == nullptr)
    return;
  try {
    constexpr uint32_t MaxSize = 1024;
    zenkit::Texture    zt;
    auto               rd = entry->open_read();
    zt.load(rd.get());
    uint32_t level = 0;
    while(level + 1 < zt.mipmaps() && std::max(zt.mipmap_width(level), zt.mipmap_height(level)) > MaxSize)
      ++level;
    const auto     rgba = zt.as_rgba8(level);
    const uint32_t w    = zt.mipmap_width(level);
    const uint32_t h    = zt.mipmap_height(level);
    if(w == 0 || h == 0 || rgba.size() < size_t(w) * size_t(h) * 4)
      return;
    const uint32_t step = std::max({1u, (w + MaxSize - 1) / MaxSize, (h + MaxSize - 1) / MaxSize});
    maskW = w / step;
    maskH = h / step;
    maskAlpha.resize(size_t(maskW) * size_t(maskH));
    for(uint32_t j = 0; j < maskH; ++j)
      for(uint32_t i = 0; i < maskW; ++i)
        maskAlpha[size_t(j) * maskW + i] = rgba[(size_t(j * step) * w + size_t(i * step)) * 4 + 3];
    }
  catch(...) {
    maskAlpha.clear();
    maskW = 0;
    maskH = 0;
    }
  }

void DocumentMenu::updateFog() {
  auto game  = Gothic::inst().gameSession();
  auto world = Gothic::inst().world();
  if(game == nullptr || world == nullptr)
    return;
  auto& fog = game->mapFog();
  if(fogValid && fogRevision == fog.revision())
    return;
  loadFogMask();

  // the fog cells that intersect the world bounds, in world order
  const auto&   wb = document.wbounds;
  const int32_t x0 = MapFog::cellOf(float(std::min(wb.x, wb.x + wb.w)));
  const int32_t x1 = MapFog::cellOf(float(std::max(wb.x, wb.x + wb.w)));
  const int32_t z0 = MapFog::cellOf(float(std::min(wb.y, wb.y + wb.h)));
  const int32_t z1 = MapFog::cellOf(float(std::max(wb.y, wb.y + wb.h)));
  const int32_t nx = x1 - x0 + 1;
  const int32_t nz = z1 - z0 + 1;
  if(!MapProjection::isMapBounds(projRect(wb)) || nx <= 0 || nz <= 0 || nx > 4096 || nz > 4096)
    return;

  const auto name = world->name();

  std::vector<uint8_t> open(size_t(nx * nz));
  for(int32_t j = 0; j < nz; ++j)
    for(int32_t i = 0; i < nx; ++i) {
      const int32_t cx = x0 + i, cz = z0 + j;
      bool          o  = fog.isRevealed(name, cx, cz);
      const float   wx = (float(cx) + 0.5f) * float(MapFog::CellSize);
      const float   wz = (float(cz) + 0.5f) * float(MapFog::CellSize);
      for(auto& r : document.fogRegions)
        o |= wx >= float(std::min(r.x, r.x + r.w)) && wx <= float(std::max(r.x, r.x + r.w)) &&
             wz >= float(std::min(r.y, r.y + r.h)) && wz <= float(std::max(r.y, r.y + r.h));
      open[size_t(j * nx + i)] = o ? 1 : 0;
      }

  // fog per cell: dark parchment; fog next to explored cells is lighter, so the border fades over about two cells
  std::vector<float> cell(size_t(nx * nz));
  for(int32_t j = 0; j < nz; ++j)
    for(int32_t i = 0; i < nx; ++i) {
      int closed = 0;
      for(int32_t dj = -1; dj <= 1; ++dj)
        for(int32_t di = -1; di <= 1; ++di) {
          const int32_t ii = i + di, jj = j + dj;
          if(ii < 0 || jj < 0 || ii >= nx || jj >= nz || open[size_t(jj * nx + ii)] == 0)
            ++closed;
          }
      cell[size_t(j * nx + i)] = open[size_t(j * nx + i)] ? 0.f : 0.88f * (0.35f + 0.65f * float(closed - 1) / 8.f);
      }

  // texture over the page (rows follow wbounds.h, negative in G2): one texel per mask texel, fog interpolated
  // between cell centres, times the alpha of the page texture; without a mask four texels per cell
  const bool     hasMask = !maskAlpha.empty();
  const uint32_t tw      = hasMask ? maskW : uint32_t(std::min(nx * 4, 1024));
  const uint32_t th      = hasMask ? maskH : uint32_t(std::min(nz * 4, 1024));
  struct Sample {
    int32_t i0 = 0, i1 = 0;
    float   t = 0;
    };
  auto sample = [](float wc, int32_t c0, int32_t n) {
    // world coordinate -> the two neighbouring cell centres and the weight of the second
    const float f  = wc / float(MapFog::CellSize) - 0.5f - float(c0);
    const float fl = std::floor(f);
    Sample      s;
    s.t  = f - fl;
    s.i0 = std::clamp(int32_t(fl), 0, n - 1);
    s.i1 = std::clamp(int32_t(fl) + 1, 0, n - 1);
    return s;
  };
  std::vector<Sample> colX(tw);
  for(uint32_t i = 0; i < tw; ++i)
    colX[i] = sample(float(wb.x) + (float(i) + 0.5f) / float(tw) * float(wb.w), x0, nx);

  Pixmap pm(tw, th, TextureFormat::RGBA8);
  auto   px = reinterpret_cast<uint8_t*>(pm.data());
  for(uint32_t j = 0; j < th; ++j) {
    const Sample sz = sample(float(wb.y) + (float(j) + 0.5f) / float(th) * float(wb.h), z0, nz);
    const float* r0 = &cell[size_t(sz.i0 * nx)];
    const float* r1 = &cell[size_t(sz.i1 * nx)];
    for(uint32_t i = 0; i < tw; ++i) {
      const Sample& sx = colX[i];
      const float   a0 = r0[sx.i0] + (r0[sx.i1] - r0[sx.i0]) * sx.t;
      const float   a1 = r1[sx.i0] + (r1[sx.i1] - r1[sx.i0]) * sx.t;
      float         a  = a0 + (a1 - a0) * sz.t;
      if(hasMask)
        a *= float(maskAlpha[size_t(j) * tw + i]) / 255.f;
      auto p = px + 4 * (size_t(j) * tw + i);
      p[0]   = 41;
      p[1]   = 31;
      p[2]   = 20;
      p[3]   = uint8_t(std::clamp(a, 0.f, 1.f) * 255.f + 0.5f);
      }
    }
  fogTex      = Resources::loadTexturePm(pm);
  fogRevision = fog.revision();
  fogValid    = true;
  }

void DocumentMenu::drawFog(Painter& p, const MapView::RectF& page) {
  updateFog();
  if(!fogValid)
    return;
  // the texture covers exactly the page, which is the world rectangle of Doc_SetLevelCoords
  p.setBrush(Brush(fogTex, PaintDevice::Alpha, ClampMode::ClampToEdge));
  p.drawRect(page.x, page.y, page.w, page.h, 0.f, 0.f, float(fogTex.w()), float(fogTex.h()));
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
  // T14: 60 % of the T2c size at zoom 1, growing with the square root of the zoom (D-019)
  return 7.f * Gothic::interfaceScale(this) * MapView::pinScale(view.zoom);
  }

bool DocumentMenu::pinPos(const Rect& page, const MapPins::Pin& pin, PointF& out) const {
  return MapProjection::worldToPage(projRect(page), projRect(document.wbounds), pin.x, pin.z, out.x, out.y);
  }

bool DocumentMenu::pinScreenPos(const MapView::RectF& viewR, const Rect& page, const MapPins::Pin& pin,
                                PointF& out) const {
  // layout position on the page, then through the zoom; only pins on the page and in the view are shown
  PointF l;
  if(!pinPos(page, pin, l) || !MapProjection::inPage(projRect(page), l.x, l.y))
    return false;
  view.toScreen(viewR, l.x, l.y, out.x, out.y);
  return inRectF(viewR, out.x, out.y);
  }

int DocumentMenu::pinAt(const Point& pos, int* page) const {
  auto store = pinStore();
  if(!hasPins() || store == nullptr)
    return -1;
  // the nearest pin within the hit radius; pins drawn later (higher index) win ties
  const float hit  = pinRadius() + 4.f * Gothic::interfaceScale(this);
  float       best = hit * hit;
  int         ret  = -1;
  auto&       list  = store->pins(pinWorld);
  auto        pgs   = pageLayout();
  const auto  viewR = viewRect(pgs);
  for(size_t pg = 0; pg < pgs.size(); ++pg)
    for(size_t i = 0; i < list.size(); ++i) {
      PointF c;
      if(!pinScreenPos(viewR, pgs[pg].rect, list[i], c))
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
  view.toScreen(viewRect(pgs), c.x, c.y, c.x, c.y);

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
  closePopups();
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
    requestRemovePin(selectedPin);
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
    // an empty spot: nothing (leftClickMap); pins are placed from the context menu
    return false;
    }

  return false;
  }

void DocumentMenu::pinHover(const Point& pos) {
  syncPins();
  mousePos          = pos;
  const auto list   = popupOpen() ? MapListPanel::Hit() : listAt(pos);
  const bool leaves = !list.onPanel() && listHover.onPanel();
  listHover         = list;
  if(leaves)
    update();
  if(popupOpen() || listHover.onPanel()) {
    // a popup or the quest list is on top: only its own entries are hovered
    menuHover      = menuOpen ? menuItemAt(pos) : -1;
    confirmHover   = confirmOpen ? confirmCellAt(pos) : -1;
    pickerHover    = -1;
    hoverPin       = -1;
    hoverWaypoint  = false;
    hoverZone      = -1;
    hoverPlaceZone = -1;
    hoverPlace     = -1;
    hoverNpc.clear();
    update();
    return;
    }
  const int cell = pickerCellAt(pos);
  const int pin  = cell >= 0 ? -1 : pinAt(pos);
  const bool wp   = cell < 0 && pin < 0 && waypointAt(pos);
  if(cell != pickerHover || pin != hoverPin || wp != hoverWaypoint)
    update();
  pickerHover   = cell;
  hoverPin      = pin;
  hoverWaypoint = wp;
  if(hoverPin >= 0)
    update();
  // NPC tags where no pin is (T16); zones under the pointer (not over the picker); places only where no pin or NPC is
  npcHover(pos, cell < 0 && pin < 0 && !wp);
  zoneHover(pos, cell < 0, cell < 0 && pin < 0 && !wp && hoverNpc.empty());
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
  if(popupPress(pos, button))
    return true;
  if(button == Event::ButtonLeft) {
    syncPins();
    const bool wasOpen = pickerOpen;
    if(!pinPress(pos, button) && !wasOpen)
      leftClickMap(pos);
    }
  // right: popupPress always handles it on maps; pointerAt only runs on map documents with pins
  return true;
  }

auto DocumentMenu::pinUiState() const -> PinUiState {
  PinUiState st;
  st.hover    = hoverPin;
  st.selected = pickerOpen ? selectedPin : -1;
  st.picker   = pickerOpen;
  st.editing  = editingLabel;
  {
    auto pgs0 = pageLayout();
    auto        frac = [&](float cx, float cy) {
      const auto& page = pgs0[0].rect;
      return PointF((cx - float(page.x)) / float(std::max(page.w, 1)),
                    (cy - float(page.y)) / float(std::max(page.h, 1)));
    };
    Rect mp;
    int  row = 0;
    if(!pgs0.empty() && menuLayout(mp, row)) {
      st.menu     = true;
      st.menuKind = menuKind == MenuKind::Pin ? "pin" : menuKind == MenuKind::Waypoint ? "waypoint" : "empty";
      int i       = 0;
      for(auto& it : menuItems()) {
        st.menuCells.emplace_back(it.id, frac(float(mp.x + mp.w / 2), float(mp.y + i * row + row / 2)));
        ++i;
        }
      }
    Rect cp, cd, cc;
    if(!pgs0.empty() && confirmLayout(cp, cd, cc)) {
      st.confirm = true;
      st.confirmCells.emplace_back("delete", frac(float(cd.x + cd.w / 2), float(cd.y + cd.h / 2)));
      st.confirmCells.emplace_back("cancel", frac(float(cc.x + cc.w / 2), float(cc.y + cc.h / 2)));
      }
    }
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

void DocumentMenu::drawPins(Painter& p, const MapView::RectF& viewR, const Rect& page) {
  auto store = pinStore();
  if(!hasPins() || store == nullptr)
    return;
  const float r    = pinRadius();
  auto&       list = store->pins(pinWorld);
  // clipped to the page on the screen, inside the view
  const auto  sp = view.toScreen(viewR, rectF(page));
  const float x0 = std::max(sp.x, viewR.x), y0 = std::max(sp.y, viewR.y);
  const float x1 = std::min(sp.x + sp.w, viewR.x + viewR.w), y1 = std::min(sp.y + sp.h, viewR.y + viewR.h);
  p.pushState();
  p.setScissor(int(x0), int(y0), int(x1 - x0), int(y1 - y0));
  for(size_t i = 0; i < list.size(); ++i) {
    PointF c;
    if(!pinScreenPos(viewR, page, list[i], c))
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
  auto        store = pinStore();
  std::string text;
  if(popupOpen())
    return;
  if(listHover.row >= 0) {
    // the list cuts long names
    if(!hasQuestList())
      return;
    auto&        game = *Gothic::inst().gameSession();
    const size_t row  = size_t(listHover.row);
    if(listHover.section == MapListPanel::Notes) {
      if(row >= game.mapNotes().size())
        return;
      text = game.mapNotes()[row].name;
      }
    else {
      if(row >= game.mapQuests().size())
        return;
      text = game.mapQuests()[row].name;
      }
    }
  else if(hoverWaypoint) {
    text = "Waypoint";
    if(auto game = Gothic::inst().gameSession())
      if(auto& wp = game->mapWaypoint().get(); wp && !wp->label.empty())
        text += ": " + MapPins::labelToCp1252(wp->label);
    }
  else if(hasPins() && store != nullptr && hoverPin >= 0 && size_t(hoverPin) < store->count(pinWorld)) {
    if(pickerOpen && hoverPin == selectedPin)
      return;
    auto& pin = store->pins(pinWorld)[size_t(hoverPin)];
    text      = pinTypeName(pin.type);
    if(!pin.label.empty())
      text += ": " + MapPins::labelToCp1252(pin.label);
    }
  else if(auto hint = hoveredHint(); !hint.empty()) {
    text = std::move(hint);
    }
  else if(!hoverNpc.empty()) {
    // a tagged NPC (T16): its name, and what it offers
    static const char* const suffix[] = {" (Feind)", "", " (H\xE4ndler)", " (Lehrer)", " (H\xE4ndler, Lehrer)"};
    static_assert(sizeof(suffix) / sizeof(suffix[0]) == size_t(MapNpcs::Kind::Count));
    for(auto& m : npcMarkers())
      if(m.instance == hoverNpc) {
        text = std::string(m.name) + suffix[size_t(m.kind)];
        // quest NPCs (T17): the quest that names them
        if(m.quest)
          text += " - " + m.questTopic;
        }
    if(text.empty())
      return;
    }
  else {
    // a notable place of a discovered zone (T15)
    auto all = MapZones::all();
    if(!hasZones() || hoverPlaceZone < 0 || size_t(hoverPlaceZone) >= all.size() || hoverPlace < 0)
      return;
    auto& zone = all[size_t(hoverPlaceZone)];
    if(size_t(hoverPlace) >= zone.places.size() || !isZoneShown(zone))
      return;
    text = MapPins::labelToCp1252(zone.places[size_t(hoverPlace)].nameDe);
    }
  const float scale = Gothic::interfaceScale(this);
  const auto& fnt   = Resources::font(scale);
  const int   pad   = int(4.f * scale);
  const auto  sz    = fnt.textSize(text);
  Rect r(mousePos.x + int(14.f * scale), mousePos.y + int(14.f * scale), sz.w + 2 * pad, fnt.pixelSize() + 2 * pad);
  if(r.x + r.w > w())
    r.x = mousePos.x - r.w - pad;
  if(r.y + r.h > h())
    r.y = mousePos.y - r.h - pad;
  fillBox(p, float(r.x), float(r.y), float(r.x + r.w), float(r.y + r.h), Color(0.08f, 0.06f, 0.04f, 0.88f));
  fnt.drawText(p, r.x + pad, r.y + pad + fnt.pixelSize(), text);
  }

// --- context menu, waypoint, delete confirmation (L15-T3, D111 #1 #7 #8; D113: English texts) ---

void DocumentMenu::closePopups() {
  menuOpen     = false;
  menuHover    = -1;
  menuPin      = -1;
  confirmOpen  = false;
  confirmPin   = -1;
  confirmHover = -1;
  }

auto DocumentMenu::menuItems() const -> std::vector<MenuItem> {
  switch(menuKind) {
    case MenuKind::Pin:      return {{"remove", "Remove pin"}};
    case MenuKind::Waypoint: return {{"remove", "Remove waypoint"}};
  case MenuKind::Empty:
    break;
    }
  return {{"pin", "Pin"}, {"waypoint", "Waypoint"}};
  }

bool DocumentMenu::popupPress(const Point& pos, Event::MouseButton button) {
  if(!active || !isMap() || (button != Event::ButtonLeft && button != Event::ButtonRight))
    return false;
  syncPins(); // a changed pin store closes the popups, their pin indices would be stale
  mousePos = pos;
  if(confirmOpen) {
    // modal: a click on Delete deletes; Cancel, any other click or the right button cancels
    const int pin = confirmPin;
    const int c   = confirmCellAt(pos);
    confirmOpen   = false;
    confirmPin    = -1;
    confirmHover  = -1;
    if(button == Event::ButtonLeft && c == 0)
      removePin(pin);
    update();
    return true;
    }
  if(menuOpen) {
    const int i = button == Event::ButtonLeft ? menuItemAt(pos) : -1;
    if(i >= 0)
      chooseMenuItem(i);
    else
      menuOpen = false;
    menuHover = -1;
    pinHover(pos);
    update();
    return true;
    }
  if(const auto hit = listAt(pos); hit.onPanel()) {
    listPress(hit, button);
    return true;
    }
  if(button == Event::ButtonRight) {
    // never closes the map (D111 #8): closes the picker, else opens the context menu
    if(pickerOpen) {
      if(editingLabel)
        commitLabelEdit();
      resetPinUi();
      update();
      return true;
      }
    openContextMenu(pos);
    update();
    return true;
    }
  return false;
  }

void DocumentMenu::openContextMenu(const Point& pos) {
  menuOpen = false;
  if(!hasPins())
    return;
  const int pin = pinAt(pos, &menuPage);
  if(pin >= 0) {
    menuKind = MenuKind::Pin;
    menuPin  = pin;
    }
  else if(waypointAt(pos)) {
    menuKind = MenuKind::Waypoint;
    }
  else {
    // an empty spot of a page inside the world bounds and the view
    auto       pgs   = pageLayout();
    const auto viewR = viewRect(pgs);
    if(!inRectF(viewR, float(pos.x), float(pos.y)))
      return;
    float lx = 0, ly = 0;
    view.toLayout(viewR, float(pos.x), float(pos.y), lx, ly);
    bool found = false;
    for(size_t pg = 0; pg < pgs.size() && !found; ++pg) {
      const auto pr = projRect(pgs[pg].rect);
      if(!MapProjection::inPage(pr, lx, ly) ||
         !MapProjection::pageToWorld(pr, projRect(document.wbounds), lx, ly, menuWx, menuWz) ||
         !MapProjection::inWorld(projRect(document.wbounds), menuWx, menuWz))
        continue;
      menuPage = int(pg);
      found    = true;
      }
    if(!found)
      return;
    menuKind = MenuKind::Empty;
    }
  menuOpen  = true;
  menuAt    = pos;
  menuHover = -1;
  }

void DocumentMenu::placePin(float wx, float wz, int page) {
  auto store = pinStore();
  if(!hasPins() || store == nullptr)
    return;
  MapPins::Pin p;
  p.x           = wx;
  p.z           = wz;
  p.type        = lastType;
  const int idx = store->add(pinWorld, p); // refused at the 200 pin cap
  if(idx < 0)
    return;
  markPinsChanged();
  selectedPin = idx;
  pickerPage  = page;
  pickerOpen  = true;
  hoverPin    = idx;
  }

void DocumentMenu::chooseMenuItem(int item) {
  auto items = menuItems();
  if(item < 0 || size_t(item) >= items.size())
    return;
  const std::string id   = items[size_t(item)].id;
  const MenuKind    kind = menuKind;
  const int         pin  = menuPin;
  menuOpen               = false;
  menuPin                = -1;
  if(id == "pin") {
    placePin(menuWx, menuWz, menuPage);
    }
  else if(id == "waypoint") {
    // one waypoint: a new one replaces the old one. GameSession::flushMapShared() writes it (revision based)
    if(auto game = Gothic::inst().gameSession())
      game->mapWaypoint().set(pinWorld, menuWx, menuWz);
    }
  else if(id == "remove") {
    if(kind == MenuKind::Pin)
      requestRemovePin(pin);
    else if(auto game = Gothic::inst().gameSession())
      game->mapWaypoint().clear();
    }
  }

void DocumentMenu::requestRemovePin(int index) {
  auto store = pinStore();
  if(store == nullptr || index < 0 || size_t(index) >= store->count(pinWorld))
    return;
  menuOpen     = false;
  confirmOpen  = true;
  confirmPin   = index;
  confirmHover = -1;
  }

bool DocumentMenu::menuLayout(Rect& panel, int& row) const {
  if(!menuOpen)
    return false;
  const float scale = Gothic::interfaceScale(this);
  const auto& fnt   = Resources::font(scale);
  const int   pad   = int(4.f * scale);
  row               = fnt.pixelSize() + 2 * pad;
  int tw            = 0;
  for(auto& it : menuItems())
    tw = std::max(tw, fnt.textSize(it.text).w);
  panel.w = tw + 4 * pad;
  panel.h = row * int(menuItems().size());
  panel.x = std::clamp(menuAt.x, 0, std::max(0, w() - panel.w));
  panel.y = std::clamp(menuAt.y, 0, std::max(0, h() - panel.h));
  return true;
  }

int DocumentMenu::menuItemAt(const Point& pos) const {
  Rect panel;
  int  row = 0;
  if(!menuLayout(panel, row) || pos.x < panel.x || pos.x >= panel.x + panel.w || pos.y < panel.y ||
     pos.y >= panel.y + panel.h)
    return -1;
  return (pos.y - panel.y) / std::max(row, 1);
  }

bool DocumentMenu::confirmLayout(Rect& panel, Rect& del, Rect& cancel) const {
  if(!confirmOpen)
    return false;
  const float scale = Gothic::interfaceScale(this);
  const auto& fnt   = Resources::font(scale);
  const int   pad   = int(4.f * scale);
  const int   bw    = std::max(fnt.textSize("Delete").w, fnt.textSize("Cancel").w) + 4 * pad;
  const int   bh    = fnt.pixelSize() + 2 * pad;
  panel.w           = std::max(fnt.textSize("Delete pin?").w + 6 * pad, 2 * bw + 3 * pad);
  panel.h           = bh + 2 * pad + bh + 2 * pad; // title row, button row
  panel.x           = (w() - panel.w) / 2;
  panel.y           = (h() - panel.h) / 2;
  const int by      = panel.y + panel.h - bh - pad;
  del               = Rect(panel.x + (panel.w - 2 * bw - pad) / 2, by, bw, bh);
  cancel            = Rect(del.x + bw + pad, by, bw, bh);
  return true;
  }

int DocumentMenu::confirmCellAt(const Point& pos) const {
  Rect panel, del, cancel;
  if(!confirmLayout(panel, del, cancel))
    return -1;
  auto in = [&](const Rect& r) { return pos.x >= r.x && pos.x < r.x + r.w && pos.y >= r.y && pos.y < r.y + r.h; };
  return in(del) ? 0 : in(cancel) ? 1 : -1;
  }

bool DocumentMenu::waypointScreenPos(const MapView::RectF& viewR, const Rect& page, PointF& out) const {
  auto game = Gothic::inst().gameSession();
  if(!hasPins() || game == nullptr)
    return false;
  auto& wp = game->mapWaypoint().get();
  if(!wp || wp->world != pinWorld)
    return false;
  PointF l;
  if(!MapProjection::worldToPage(projRect(page), projRect(document.wbounds), wp->x, wp->z, l.x, l.y) ||
     !MapProjection::inPage(projRect(page), l.x, l.y))
    return false;
  view.toScreen(viewR, l.x, l.y, out.x, out.y);
  return inRectF(viewR, out.x, out.y);
  }

// the flag is drawn larger than a pin so a single marker stands out on the whole map
static constexpr float WaypointScale = 1.6f;

bool DocumentMenu::waypointAt(const Point& pos) const {
  auto        pgs   = pageLayout();
  const auto  viewR = viewRect(pgs);
  const float r     = pinRadius() * WaypointScale;
  const float hit   = r * 2.2f + 4.f * Gothic::interfaceScale(this);
  for(auto& pg : pgs) {
    PointF c;
    if(!waypointScreenPos(viewR, pg.rect, c))
      continue;
    // the flag stands above its point: hit the middle of pole and flag
    const float dx = c.x - float(pos.x), dy = c.y - r * 1.4f - float(pos.y);
    if(dx * dx + dy * dy <= hit * hit)
      return true;
    }
  return false;
  }

void DocumentMenu::drawWaypoint(Painter& p, const MapView::RectF& viewR, const Rect& page) {
  PointF c;
  if(!waypointScreenPos(viewR, page, c))
    return;
  const float r = pinRadius() * WaypointScale;
  const float o = std::max(1.5f, r * 0.22f);
  const Color dark(0.04f, 0.1f, 0.12f, 1.f);
  const Color teal(0.1f, 0.85f, 0.85f, 1.f);
  const auto  sp = view.toScreen(viewR, rectF(page));
  const float x0 = std::max(sp.x, viewR.x), y0 = std::max(sp.y, viewR.y);
  const float x1 = std::min(sp.x + sp.w, viewR.x + viewR.w), y1 = std::min(sp.y + sp.h, viewR.y + viewR.h);
  p.pushState();
  p.setScissor(int(x0), int(y0), int(x1 - x0), int(y1 - y0));
  if(hoverWaypoint)
    fillCircle(p, c.x, c.y - r * 1.4f, r * 2.2f + o * 2.f, Color(1.f, 1.f, 0.85f, 0.45f));
  // a flag on a pole standing on a small diamond, a teal that no pin type uses
  const float top = c.y - r * 3.f;
  const PointF baseOut[4] = {PointF(c.x, c.y - r * 0.6f - o), PointF(c.x + r * 0.8f + o, c.y), PointF(c.x, c.y + r * 0.6f + o),
                         PointF(c.x - r * 0.8f - o, c.y)};
  const PointF base[4]    = {PointF(c.x, c.y - r * 0.6f), PointF(c.x + r * 0.8f, c.y), PointF(c.x, c.y + r * 0.6f),
                      PointF(c.x - r * 0.8f, c.y)};
  fillPolygon(p, baseOut, 4, dark);
  fillPolygon(p, base, 4, teal);
  fillBox(p, c.x - o * 0.5f - o * 0.6f, top - o * 0.6f, c.x + o * 0.5f + o * 0.6f, c.y, dark);
  const PointF flagOut[3] = {PointF(c.x - o * 0.5f, top - o * 1.4f), PointF(c.x + r * 2.1f + o * 1.6f, top + r * 0.8f),
                         PointF(c.x - o * 0.5f, top + r * 1.6f + o * 1.4f)};
  const PointF flag[3]    = {PointF(c.x, top), PointF(c.x + r * 2.1f, top + r * 0.8f), PointF(c.x, top + r * 1.6f)};
  fillPolygon(p, flagOut, 3, dark);
  fillPolygon(p, flag, 3, teal);
  fillBox(p, c.x - o * 0.5f, top, c.x + o * 0.5f, c.y, teal);
  p.popState();
  }

void DocumentMenu::drawPopups(Painter& p) {
  const float scale = Gothic::interfaceScale(this);
  const auto& fnt   = Resources::font(scale);
  const int   pad   = int(4.f * scale);
  const Color back(0.08f, 0.06f, 0.04f, 0.92f);
  Rect        panel;
  int         row = 0;
  if(menuLayout(panel, row)) {
    fillBox(p, float(panel.x - 1), float(panel.y - 1), float(panel.x + panel.w + 1), float(panel.y + panel.h + 1),
                    Color(0.85f, 0.7f, 0.35f, 0.9f));
    fillBox(p, float(panel.x), float(panel.y), float(panel.x + panel.w), float(panel.y + panel.h), back);
    int i = 0;
    for(auto& it : menuItems()) {
      const int y = panel.y + i * row;
      if(i == menuHover)
        fillBox(p, float(panel.x + 1), float(y + 1), float(panel.x + panel.w - 1), float(y + row - 1),
                        Color(1.f, 1.f, 1.f, 0.22f));
      fnt.drawText(p, panel.x + 2 * pad, y + pad + fnt.pixelSize(), it.text);
      ++i;
      }
    }
  Rect cp, cd, cc;
  if(confirmLayout(cp, cd, cc)) {
    fillBox(p, 0.f, 0.f, float(w()), float(h()), Color(0.f, 0.f, 0.f, 0.35f));
    fillBox(p, float(cp.x - 1), float(cp.y - 1), float(cp.x + cp.w + 1), float(cp.y + cp.h + 1),
            Color(0.85f, 0.7f, 0.35f, 0.9f));
    fillBox(p, float(cp.x), float(cp.y), float(cp.x + cp.w), float(cp.y + cp.h), back);
    const char* title = "Delete pin?";
    fnt.drawText(p, cp.x + (cp.w - fnt.textSize(title).w) / 2, cp.y + 2 * pad + fnt.pixelSize(), title);
    for(int i = 0; i < 2; ++i) {
      const Rect& b = i == 0 ? cd : cc;
      fillBox(p, float(b.x), float(b.y), float(b.x + b.w), float(b.y + b.h),
              i == confirmHover ? Color(1.f, 1.f, 1.f, 0.28f) : Color(1.f, 1.f, 1.f, 0.1f));
      const char* txt = i == 0 ? "Delete" : "Cancel";
      auto&       f   = Resources::font(i == 0 ? Resources::FontType::Red : Resources::FontType::Normal, scale);
      f.drawText(p, b.x + (b.w - f.textSize(txt).w) / 2, b.y + pad + f.pixelSize(), txt);
      }
    }
  }

// --- quest list and note topics (L25-T1, L32-T1, docs/tech/map.md "Quest list") ---

static std::string cutText(const GthFont& fnt, std::string_view text, int w) {
  if(fnt.textSize(text).w <= w)
    return std::string(text);
  std::string ret;
  do {
    text.remove_suffix(1);
    ret = std::string(text) + "...";
    } while(!text.empty() && fnt.textSize(ret).w > w);
  return ret;
  }

bool DocumentMenu::hasQuestList() const {
  return isMap() && !pinWorld.empty() && Gothic::inst().gameSession() != nullptr;
  }

bool DocumentMenu::listLayout(ListGeometry& g) const {
  const auto pgs = pageLayout();
  if(!hasQuestList() || pgs.empty())
    return false;
  auto&       game  = *Gothic::inst().gameSession();
  const auto  viewR = viewRect(pgs);
  const float scale = Gothic::interfaceScale(this);
  const int   pad   = int(4.f * scale);
  g.row             = std::max(1, Resources::font(scale).pixelSize() + 2 * pad);

  // beside the map if there is room, else over its left edge
  const int left  = margins().left + pad;
  const int width = std::clamp(int(viewR.x) - pad - left, int(170.f * scale), int(260.f * scale));
  g.panel.x       = std::max(left, int(viewR.x) - pad - width);
  g.panel.y       = std::max(margins().top, int(viewR.y)) + pad;
  g.panel.w       = std::max(1, std::min(width, w() - margins().right - g.panel.x));
  g.space         = (std::min(h() - margins().bottom, int(viewR.y + viewR.h)) - pad - g.panel.y) / g.row;
  g.count         = {int(game.mapQuests().size()), int(game.mapNotes().size())};
  g.lines         = MapListPanel::layout(g.space, g.count, listState);
  g.panel.h       = g.row * g.lines.lines;
  return true;
  }

MapListPanel::Hit DocumentMenu::listAt(const Point& pos) const {
  auto inside = [&pos](const Rect& r) { return pos.x >= r.x && pos.x < r.x + r.w && pos.y >= r.y && pos.y < r.y + r.h; };
  Rect         picker;
  int          cell = 0;
  ListGeometry g;
  // the picker is drawn on top, also its label row
  if((pickerLayout(picker, cell) && inside(picker)) || !listLayout(g) || !inside(g.panel))
    return MapListPanel::Hit();
  return MapListPanel::hit(g.lines, g.count, (pos.y - g.panel.y) / g.row);
  }

void DocumentMenu::listPress(const MapListPanel::Hit& hit, Event::MouseButton button) {
  if(pickerOpen) {
    // as any click outside the picker
    if(editingLabel)
      commitLabelEdit();
    resetPinUi();
    }
  if(button == Event::ButtonLeft && hit.row == MapListPanel::Hit::Header) {
    auto& s = listState[size_t(hit.section)];
    s.open  = !s.open;
    }
  else if(button == Event::ButtonLeft && hit.row >= 0) {
    auto& game = *Gothic::inst().gameSession();
    if(hit.section == MapListPanel::Notes) {
      const std::string name = game.mapNotes()[size_t(hit.row)].name;
      game.trackNote(name == game.trackedNote() ? std::string_view() : std::string_view(name));
      }
    else {
      const std::string name = game.mapQuests()[size_t(hit.row)].name;
      game.trackQuest(name == game.trackedQuest() ? std::string_view() : std::string_view(name));
      }
    }
  pinHover(mousePos);
  update();
  }

void DocumentMenu::drawLists(Painter& p) {
  ListGeometry g;
  if(!listLayout(g))
    return;
  const float x0 = float(g.panel.x), x1 = float(g.panel.x + g.panel.w);
  const float y0 = float(g.panel.y), y1 = float(g.panel.y + g.panel.h);
  const Color gold(0.85f, 0.7f, 0.35f, 0.9f);

  fillBox(p, x0 - 1.f, y0 - 1.f, x1 + 1.f, y1 + 1.f, gold);
  fillBox(p, x0, y0, x1, y1, Color(0.08f, 0.06f, 0.04f, 0.92f));
  const float split = y0 + float(g.lines.head[MapListPanel::Notes] * g.row);
  fillBox(p, x0, split, x1, split + 1.f, gold);
  drawList(p, g, MapListPanel::Quests);
  drawList(p, g, MapListPanel::Notes);
  }

void DocumentMenu::drawList(Painter& p, const ListGeometry& g, MapListPanel::Section section) {
  auto&        game    = *Gothic::inst().gameSession();
  const bool   isNote  = section == MapListPanel::Notes;
  const size_t id      = size_t(section);
  const bool   open    = listState[id].open;
  const auto&  tracked = isNote ? game.trackedNote() : game.trackedQuest();
  const float  scale   = Gothic::interfaceScale(this);
  const auto&  fnt     = Resources::font(scale);
  const auto&  dim     = Resources::font(Resources::FontType::Disabled, scale);
  const auto&  panel   = g.panel;
  const int    pad     = int(4.f * scale);
  const float  x0 = float(panel.x), x1 = float(panel.x + panel.w);
  const Color  gold(0.85f, 0.7f, 0.35f, 0.9f), hover(1.f, 1.f, 1.f, 0.22f);
  auto isHover = [this, section](int row) { return listHover.section == section && listHover.row == row; };

  // header; folded it names the tracked entry
  int y = panel.y + g.lines.head[id] * g.row;
  if(isHover(MapListPanel::Hit::Header))
    fillBox(p, x0 + 1.f, float(y + 1), x1 - 1.f, float(y + g.row - 1), hover);
  std::string title = open ? "- " : "+ ";
  title += isNote ? "General information" : "Quests";
  if(!open && !tracked.empty())
    title += ": " + tracked;
  fnt.drawText(p, panel.x + 2 * pad, y + pad + fnt.pixelSize(), cutText(fnt, title, panel.w - 4 * pad));
  if(!open)
    return;
  const int count = g.count[id], first = g.lines.first[id], rows = g.lines.rows[id];
  if(count == 0) {
    dim.drawText(p, panel.x + 2 * pad, y + g.row + pad + dim.pixelSize(),
                 cutText(dim, isNote ? "No people or places yet" : "No running quests", panel.w - 4 * pad));
    return;
    }

  const float top = float(y + g.row);
  for(int i = first; i < first + rows && i < count; ++i) {
    // right: how many of its hints or entries this world shows
    std::string name;
    size_t      all = 0, here = 0;
    if(isNote) {
      auto& n = game.mapNotes()[size_t(i)];
      name    = n.name;
      all     = n.entries;
      here    = n.entriesHere;
      }
    else {
      auto& q = game.mapQuests()[size_t(i)];
      name    = q.name;
      all     = q.hints;
      here    = q.hintsHere;
      }
    y += g.row;
    if(name == tracked)
      fillBox(p, x0 + 1.f, float(y + 1), x1 - 1.f, float(y + g.row - 1), Color(0.85f, 0.7f, 0.35f, 0.55f));
    if(isHover(i))
      fillBox(p, x0 + 1.f, float(y + 1), x1 - 1.f, float(y + g.row - 1), hover);
    const auto&       f     = all > 0 ? fnt : dim;
    const std::string badge = here > 0 ? std::to_string(here) : all > 0 ? "elsewhere" : "no hints";
    const int         bw    = f.textSize(badge).w;
    f.drawText(p, panel.x + panel.w - 2 * pad - bw, y + pad + f.pixelSize(), badge);
    f.drawText(p, panel.x + 2 * pad, y + pad + f.pixelSize(), cutText(f, name, panel.w - 6 * pad - bw));
    }
  if(rows < count) {
    // scroll bar
    const float h = float(rows * g.row), n = float(count);
    const float bar = top + h * float(first) / n;
    fillBox(p, x1 - float(pad) * 0.75f, bar, x1 - 1.f, bar + h * float(rows) / n, gold);
    }
  }

// --- map zones (T15) ---

static constexpr float SelectedShade = 0.38f; // as ZoneShade, for the area selected by a click (L15-T4)
static constexpr float ZoneShade = 0.12f; // everything but the hovered zone gets this much darker (D-020)

static void drawSegment(Painter& p, const PointF& a, const PointF& b, float width, const Color& cl) {
  const float dx = b.x - a.x, dy = b.y - a.y;
  const float len = std::sqrt(dx * dx + dy * dy);
  if(len <= 0.f)
    return;
  const PointF n(-dy / len * width * 0.5f, dx / len * width * 0.5f);
  // same winding as fillCircle(): the painter drops triangles of the other winding
  const PointF q[4] = {a - n, b - n, b + n, a + n};
  fillPolygon(p, q, 4, cl);
  }

// the hero: a gold arrowhead (tip, two wings, notch) with a dark outline on a pale halo, so it reads on light
// parchment and on dark fog. (dx, dy) is the facing on the screen; size is the half-width of the wings.
static void drawHeroArrow(Painter& p, float cx, float cy, float dx, float dy, float size) {
  const float len = std::sqrt(dx * dx + dy * dy);
  if(len <= 0.f)
    return;
  const float  fx = dx / len, fy = dy / len; // forward
  const float  rx = -fy, ry = fx;            // right-hand side of forward

  auto at = [&](float f, float r) { return PointF(cx + fx * f * size + rx * r * size, cy + fy * f * size + ry * r * size); };
  const PointF tip   = at(1.9f, 0.f);
  const PointF left  = at(-1.2f, -1.f);
  const PointF notch = at(-0.5f, 0.f);
  const PointF right = at(-1.2f, 1.f);
  const PointF outline[4] = {tip, right, notch, left};

  // soft halo
  fillCircle(p, cx, cy, size * 2.3f, Color(1.f, 1.f, 0.9f, 0.35f));
  fillCircle(p, cx, cy, size * 1.7f, Color(1.f, 1.f, 0.9f, 0.35f));

  // outline: edges as segments with round joints, then the fill on top
  const Color dark(0.08f, 0.04f, 0.02f, 1.f);
  const float ow = std::max(2.5f, size * 0.28f);
  for(size_t i = 0; i < 4; ++i) {
    drawSegment(p, outline[i], outline[(i + 1) % 4], ow, dark);
    fillCircle(p, outline[i].x, outline[i].y, ow * 0.5f, dark);
    }
  // two triangles (tip, right, notch) and (tip, notch, left); both clockwise on the screen like fillCircle()
  const Color fill(1.f, 0.85f, 0.15f, 1.f);
  fillPolygon(p, outline, 3, fill);
  const PointF other[3] = {tip, notch, left};
  fillPolygon(p, other, 3, fill);
  }

// a capsule around a text rectangle, grown by pad; one convex polygon, so overlapping parts are not drawn twice
static void drawHalo(Painter& p, const Rect& rect, float pad, const Color& cl) {
  const float r  = float(rect.h) * 0.5f + pad;
  const float cy = float(rect.y) + float(rect.h) * 0.5f;
  const float x0 = float(rect.x) + float(rect.h) * 0.5f, x1 = float(rect.x + rect.w) - float(rect.h) * 0.5f;
  PointF      pt[18];
  // same winding as fillCircle(): right half from the top down, then the left half from the bottom up
  for(size_t i = 0; i < 9; ++i) {
    const float a = -1.5707963f + float(i) * 3.1415927f / 8.f;
    pt[i]         = PointF(std::max(x0, x1) + r * std::cos(a), cy + r * std::sin(a));
    pt[i + 9]     = PointF(std::min(x0, x1) - r * std::cos(a), cy - r * std::sin(a));
    }
  fillPolygon(p, pt, 18, cl);
  }

// the page on the screen, clipped to the view (pins and zones draw inside it)
static Rect pageClip(const MapView& view, const MapView::RectF& viewR, const Rect& page) {
  const auto  sp = view.toScreen(viewR, rectF(page));
  const float x0 = std::max(sp.x, viewR.x), y0 = std::max(sp.y, viewR.y);
  const float x1 = std::min(sp.x + sp.w, viewR.x + viewR.w), y1 = std::min(sp.y + sp.h, viewR.y + viewR.h);
  return Rect(int(x0), int(y0), std::max(0, int(x1 - x0)), std::max(0, int(y1 - y0)));
  }

MapZones* DocumentMenu::zoneStore() const {
  auto game = Gothic::inst().gameSession();
  return game != nullptr ? &game->mapZones() : nullptr;
  }

bool DocumentMenu::hasZones() const {
  return active && !pinWorld.empty() && zoneStore() != nullptr;
  }

bool DocumentMenu::isZoneShown(const MapZones::Zone& zone) const {
  auto store = zoneStore();
  return store != nullptr && zone.world == pinWorld && store->isDiscovered(pinWorld, zone.id);
  }

const MapZones::Zone* DocumentMenu::hoveredZone() const {
  auto all = MapZones::all();
  if(!hasZones() || hoverZone < 0 || size_t(hoverZone) >= all.size() || !isZoneShown(all[size_t(hoverZone)]))
    return nullptr;
  return &all[size_t(hoverZone)];
  }

std::string_view DocumentMenu::hoveredZoneId() const {
  auto zone = hoveredZone();
  return zone != nullptr ? zone->id : std::string_view();
  }

bool DocumentMenu::pointToWorld(const Point& pos, float& wx, float& wz) const {
  auto       pgs   = pageLayout();
  const auto viewR = viewRect(pgs);
  if(!inRectF(viewR, float(pos.x), float(pos.y)))
    return false;
  float lx = 0, ly = 0;
  view.toLayout(viewR, float(pos.x), float(pos.y), lx, ly);
  for(auto& pg : pgs) {
    const auto pr = projRect(pg.rect);
    if(MapProjection::inPage(pr, lx, ly) && MapProjection::pageToWorld(pr, projRect(document.wbounds), lx, ly, wx, wz))
      return true;
    }
  return false;
  }

int DocumentMenu::zoneAt(const Point& pos) const {
  float wx = 0, wz = 0;
  if(!hasZones() || !pointToWorld(pos, wx, wz))
    return -1;
  // the smallest discovered zone under the pointer, so a zone inside another one can be pointed at
  auto  all  = MapZones::all();
  int   ret  = -1;
  float best = 0;
  for(size_t i = 0; i < all.size(); ++i) {
    if(!isZoneShown(all[i]) || !MapZones::contains(all[i].outline, wx, wz))
      continue;
    const float a = MapZones::area(all[i].outline);
    if(ret < 0 || a < best) {
      ret  = int(i);
      best = a;
      }
    }
  return ret;
  }

bool DocumentMenu::zoneScreenPos(const MapView::RectF& viewR, const Rect& page, const MapZones::Point& pt,
                                 PointF& out) const {
  // as pinScreenPos(): on the page and in the view
  PointF l;
  if(!MapProjection::worldToPage(projRect(page), projRect(document.wbounds), pt.x, pt.z, l.x, l.y) ||
     !MapProjection::inPage(projRect(page), l.x, l.y))
    return false;
  view.toScreen(viewR, l.x, l.y, out.x, out.y);
  return inRectF(viewR, out.x, out.y);
  }

float DocumentMenu::placeRadius() const {
  return pinRadius() * 0.5f;
  }

bool DocumentMenu::placeAt(const Point& pos, int& zone, int& place) const {
  zone  = -1;
  place = -1;
  if(!hasZones())
    return false;
  const float hit   = placeRadius() + 4.f * Gothic::interfaceScale(this);
  float       best  = hit * hit;
  auto        all   = MapZones::all();
  auto        pgs   = pageLayout();
  const auto  viewR = viewRect(pgs);
  for(auto& pg : pgs)
    for(size_t i = 0; i < all.size(); ++i) {
      if(all[i].places.empty() || !isZoneShown(all[i]))
        continue;
      for(size_t k = 0; k < all[i].places.size(); ++k) {
        PointF c;
        if(!zoneScreenPos(viewR, pg.rect, all[i].places[k].pos, c))
          continue;
        const float dx = c.x - float(pos.x), dy = c.y - float(pos.y);
        if(dx * dx + dy * dy <= best) {
          best  = dx * dx + dy * dy;
          zone  = int(i);
          place = int(k);
          }
        }
      }
  return zone >= 0;
  }

void DocumentMenu::zoneHover(const Point& pos, bool zones, bool places) {
  int zone = -1, placeZone = -1, place = -1;
  if(zones && !dragging)
    zone = zoneAt(pos);
  if(places && !dragging)
    placeAt(pos, placeZone, place);
  if(zone != hoverZone || placeZone != hoverPlaceZone || place != hoverPlace)
    update();
  hoverZone      = zone;
  hoverPlaceZone = placeZone;
  hoverPlace     = place;
  }

void DocumentMenu::drawZoneShade(Painter& p, const MapView::RectF& viewR, const Rect& page, const Texture2d& back) {
  // with a zone under the pointer, the rest of the page gets slightly darker: shade the whole page, then draw
  // the hovered zone's part of the page texture again over it. Before the fog, so the fog stays as it is.
  const auto outline = highlightPoly();
  if(outline.empty())
    return;
  const auto clipR = pageClip(view, viewR, page);
  const auto sp    = view.toScreen(viewR, rectF(page));
  p.pushState();
  p.setScissor(clipR);
  // a selected area (click to zoom) darkens its surroundings more than a hovered one
  fillBox(p, sp.x, sp.y, sp.x + sp.w, sp.y + sp.h, Color(0.f, 0.f, 0.f, selection.empty() ? ZoneShade : SelectedShade));

  const auto tris = MapZones::triangulate(outline);
  float      sx[3] = {}, sy[3] = {}, tu[3] = {}, tv[3] = {};
  p.setBrush(back);
  for(size_t t = 0; t + 2 < tris.size(); t += 3) {
    for(size_t k = 0; k < 3; ++k) {
      const auto& v  = outline[tris[t + k]];
      float       lx = 0, ly = 0;
      MapProjection::worldToPage(projRect(page), projRect(document.wbounds), v.x, v.z, lx, ly);
      view.toScreen(viewR, lx, ly, sx[k], sy[k]);
      // texel coordinates, as the page background is drawn with the whole texture over the page
      tu[k] = (lx - float(page.x)) / float(std::max(page.w, 1)) * float(back.w());
      tv[k] = (ly - float(page.y)) / float(std::max(page.h, 1)) * float(back.h());
      }
    // world z points up on the page, so the outline's winding is flipped on the screen; the painter drops
    // triangles of the other winding than fillCircle()
    if((sx[1] - sx[0]) * (sy[2] - sy[0]) - (sy[1] - sy[0]) * (sx[2] - sx[0]) < 0) {
      std::swap(sx[1], sx[2]);
      std::swap(sy[1], sy[2]);
      std::swap(tu[1], tu[2]);
      std::swap(tv[1], tv[2]);
      }
    p.drawTriangle(sx[0], sy[0], tu[0], tv[0], sx[1], sy[1], tu[1], tv[1], sx[2], sy[2], tu[2], tv[2]);
    }
  p.popState();
  }

bool DocumentMenu::hasChests() const {
  return active && !pinWorld.empty() && Gothic::inst().gameSession() != nullptr && Gothic::inst().world() != nullptr;
  }

void DocumentMenu::syncChests() {
  // The containers are only searched when the map opens or the store changes, never per frame.
  const auto rev = Gothic::inst().gameSession()->mapChests().revision();
  if(chestValid && rev == chestRevision)
    return;
  chestValid    = true;
  chestRevision = rev;
  chestCache.clear();
  for(auto& c : Interactive::mapChests(*Gothic::inst().world()))
    if(c.live && MapChests::isVisible(c.locked, c.items))
      chestCache.push_back(ChestMark{c.x, c.z});
  }

void DocumentMenu::drawChests(Painter& p, const MapView::RectF& viewR, const Rect& page) {
  if(!hasChests())
    return;
  syncChests();
  if(chestCache.empty())
    return;
  // a small chest: light outline, brown body, darker lid with a line below it and a gold lock
  const float r = pinRadius() * 0.85f;
  const float o = std::max(1.f, r * 0.2f);
  p.pushState();
  p.setScissor(pageClip(view, viewR, page));
  for(auto& c : chestCache) {
    PointF s;
    if(!zoneScreenPos(viewR, page, MapZones::Point{c.x, c.z}, s))
      continue;
    const float hw = r, hh = r * 0.7f;
    fillBox(p, s.x - hw - o, s.y - hh - o, s.x + hw + o, s.y + hh + o, Color(0.96f, 0.92f, 0.8f, 1.f));
    fillBox(p, s.x - hw, s.y - hh, s.x + hw, s.y + hh, Color(0.45f, 0.27f, 0.1f, 1.f));
    fillBox(p, s.x - hw, s.y - hh, s.x + hw, s.y - hh * 0.2f, Color(0.33f, 0.19f, 0.06f, 1.f));
    fillBox(p, s.x - hw, s.y - hh * 0.2f, s.x + hw, s.y - hh * 0.2f + std::max(1.f, r * 0.12f),
            Color(0.15f, 0.08f, 0.02f, 1.f));
    fillBox(p, s.x - r * 0.18f, s.y - hh * 0.35f, s.x + r * 0.18f, s.y + hh * 0.25f, Color(0.95f, 0.76f, 0.18f, 1.f));
    }
  p.popState();
  }

void DocumentMenu::drawZones(Painter& p, const MapView::RectF& viewR, const Rect& page) {
  if(!hasZones())
    return;
  const float scale = Gothic::interfaceScale(this);
  auto        all   = MapZones::all();
  p.pushState();
  p.setScissor(pageClip(view, viewR, page));

  // the hovered zone's boundary: a light line of about 2 px
  if(const auto outline = highlightPoly(); !outline.empty()) {
    const bool          sel   = !selection.empty();
    const float         width = 2.f * scale;
    const Color         light(1.f, 0.96f, 0.82f, 1.f);
    const Color         dark(0.12f, 0.07f, 0.03f, 0.95f);
    std::vector<PointF> pt(outline.size());
    for(size_t i = 0; i < pt.size(); ++i) {
      const auto& v  = outline[i];
      float       lx = 0, ly = 0;
      MapProjection::worldToPage(projRect(page), projRect(document.wbounds), v.x, v.z, lx, ly);
      view.toScreen(viewR, lx, ly, pt[i].x, pt[i].y);
      }
    if(sel) {
      // dark outline under a bright inner edge: readable on light and dark parchment alike
      for(size_t i = 0; i < pt.size(); ++i) {
        drawSegment(p, pt[i], pt[(i + 1) % pt.size()], width * 2.5f, dark);
        fillCircle(p, pt[i].x, pt[i].y, width * 1.25f, dark);
        }
      }
    for(size_t i = 0; i < pt.size(); ++i) {
      drawSegment(p, pt[i], pt[(i + 1) % pt.size()], width, light);
      fillCircle(p, pt[i].x, pt[i].y, width * 0.5f, light);
      }
    }

  // notable places of discovered zones: small dots, the name shows in the tooltip
  const float r = placeRadius();
  for(size_t i = 0; i < all.size(); ++i) {
    if(all[i].places.empty() || !isZoneShown(all[i]))
      continue;
    for(size_t k = 0; k < all[i].places.size(); ++k) {
      PointF c;
      if(!zoneScreenPos(viewR, page, all[i].places[k].pos, c))
        continue;
      const bool hl = int(i) == hoverPlaceZone && int(k) == hoverPlace;
      fillCircle(p, c.x, c.y, r + std::max(1.f, r * 0.35f) * (hl ? 2.f : 1.f), Color(0.96f, 0.92f, 0.8f, 1.f));
      fillCircle(p, c.x, c.y, r, Color(0.55f, 0.12f, 0.06f, 1.f));
      }
    }

  // names: the hovered zone first, then larger zones first; a name that would overlap one already drawn is left
  // out, zoom in to see it
  std::vector<std::pair<float, size_t>> order; // (-area, zone), the hovered zone with the lowest key
  for(size_t i = 0; i < all.size(); ++i)
    if(isZoneShown(all[i]))
      order.emplace_back(int(i) == highlightIndex() ? -INFINITY : -MapZones::area(all[i].outline), i);
  std::sort(order.begin(), order.end());
  const auto& fnt =
      Resources::font("font_10_book.tga", Resources::FontType::Normal, scale * MapView::labelScale(view.zoom));
  const int                                 gap  = int(2.f * scale);
  const float                               halo = 2.f * scale * MapView::labelScale(view.zoom);
  std::vector<Rect>                         used;
  std::vector<std::pair<Rect, std::string>> names;
  for(auto& [key, i] : order) {
    PointF c;
    if(!zoneScreenPos(viewR, page, all[i].label, c))
      continue;
    const std::string text = MapPins::labelToCp1252(all[i].nameDe);
    const auto        sz   = fnt.textSize(text);
    const Rect        rect(int(c.x) - sz.w / 2, int(c.y) - fnt.pixelSize() / 2, sz.w, fnt.pixelSize());
    bool              free = true;
    for(auto& u : used)
      if(rect.x < u.x + u.w + gap && u.x < rect.x + rect.w + gap && rect.y < u.y + u.h + gap &&
         u.y < rect.y + rect.h + gap)
        free = false;
    if(!free)
      continue;
    used.push_back(rect);
    names.emplace_back(rect, text);
    }
  // a light halo under the dark book font, so names stay readable on fog and dark parts of the map: the font's
  // glyphs are dark, so a tinted copy cannot be light; a soft light capsule behind each name is used instead
  for(auto& [rect, text] : names) {
    drawHalo(p, rect, halo * 1.8f, Color(1.f, 0.97f, 0.88f, 0.25f));
    drawHalo(p, rect, halo, Color(1.f, 0.97f, 0.88f, 0.45f));
    }
  for(auto& [rect, text] : names)
    fnt.drawText(p, rect.x, rect.y + fnt.pixelSize(), text);
  p.popState();
  }

// --- map NPC tags (T16, D-021) ---

bool DocumentMenu::hasNpcs() const {
  auto world = Gothic::inst().world();
  return active && !pinWorld.empty() && Gothic::inst().gameSession() != nullptr && world != nullptr &&
         MapNpcs::key(world->name()) == pinWorld;
  }

auto DocumentMenu::npcMarkers() const -> std::vector<NpcMarker> {
  std::vector<NpcMarker> ret;
  if(!hasNpcs())
    return ret;
  // only NPCs that are alive and in the current world; the tags of the others stay in the store
  auto  game   = Gothic::inst().gameSession();
  auto  tagged = game->mapNpcMarkers();
  for(auto& m : tagged) {
    if(!m.shown)
      continue;
    const auto pos = m.npc->position();
    ret.push_back(NpcMarker{m.tag->instance, m.npc->displayName(), m.tag->kind, pos.x, pos.z, m.quest, m.questTopic,
                            false});
    }
  // NPCs of the opened map items' areas (L15-T5, D-029): friendly markers, also if the hero never met them
  for(auto& m : game->mapUnveiledNpcs(tagged)) {
    const auto pos = m.npc->position();
    char       key[32];
    std::snprintf(key, sizeof(key), "@%llx", static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(m.npc)));
    ret.push_back(NpcMarker{key, m.npc->displayName(), MapNpcs::Kind::Friendly, pos.x, pos.z, m.quest,
                            std::move(m.questTopic), true});
    }
  // enemies first, traders and trainers last, quest NPCs (T17) after all others, so the more useful markers are on top
  auto order = [](const NpcMarker& a, const NpcMarker& b) { return a.quest != b.quest ? b.quest : a.kind < b.kind; };
  std::stable_sort(ret.begin(), ret.end(), order);
  return ret;
  }

float DocumentMenu::npcRadius() const {
  // a little smaller than pins, scaled with the zoom the same way
  return 6.f * Gothic::interfaceScale(this) * MapView::pinScale(view.zoom);
  }

bool DocumentMenu::npcScreenPos(const MapView::RectF& viewR, const Rect& page, const NpcMarker& m, PointF& out) const {
  // as pinScreenPos(): on the page and in the view
  PointF l;
  if(!MapProjection::worldToPage(projRect(page), projRect(document.wbounds), m.x, m.z, l.x, l.y) ||
     !MapProjection::inPage(projRect(page), l.x, l.y))
    return false;
  view.toScreen(viewR, l.x, l.y, out.x, out.y);
  return inRectF(viewR, out.x, out.y);
  }

int DocumentMenu::npcAt(const Point& pos, const std::vector<NpcMarker>& list) const {
  // the nearest marker within the hit radius; markers drawn later win ties
  const float hit   = npcRadius() + 4.f * Gothic::interfaceScale(this);
  float       best  = hit * hit;
  int         ret   = -1;
  auto        pgs   = pageLayout();
  const auto  viewR = viewRect(pgs);
  for(auto& pg : pgs)
    for(size_t i = 0; i < list.size(); ++i) {
      PointF c;
      if(!npcScreenPos(viewR, pg.rect, list[i], c))
        continue;
      const float dx = c.x - float(pos.x), dy = c.y - float(pos.y);
      if(dx * dx + dy * dy <= best) {
        best = dx * dx + dy * dy;
        ret  = int(i);
        }
      }
  return ret;
  }

void DocumentMenu::npcHover(const Point& pos, bool enabled) {
  std::string hover;
  if(enabled && !dragging && hasNpcs()) {
    const auto list = npcMarkers();
    const int  i    = npcAt(pos, list);
    if(i >= 0)
      hover = list[size_t(i)].instance;
    }
  if(hover != hoverNpc)
    update();
  hoverNpc = std::move(hover);
  }

// a ring between radius r - width and r; quads with the winding of fillCircle(): the painter drops the other one
static void strokeCircle(Painter& p, float cx, float cy, float r, float width, const Color& cl) {
  const float in = std::max(0.f, r - width);
  auto        at = [cx, cy](float rad, float a) { return PointF(cx + rad * std::cos(a), cy + rad * std::sin(a)); };
  for(size_t i = 0; i < 24; ++i) {
    const float a0 = float(i) * 6.2831853f / 24.f, a1 = float(i + 1) * 6.2831853f / 24.f;
    const PointF q[4] = {at(r, a0), at(r, a1), at(in, a1), at(in, a0)};
    fillPolygon(p, q, 4, cl);
    }
  }

// quest NPCs (T17, D-023): a soft gold glow with a thin gold ring behind the icon, unlike the pale hover ring
static void drawQuestGlow(Painter& p, float cx, float cy, float r) {
  const float o = std::max(1.f, r * 0.22f); // the outline width of drawNpcIcon()
  fillCircle(p, cx, cy, r + o * 3.5f, Color(1.f, 0.78f, 0.15f, 0.55f));
  strokeCircle(p, cx, cy, r + o * 2.2f, o, Color(1.f, 0.78f, 0.15f, 1.f));
  }

void DocumentMenu::drawNpcIcon(Painter& p, float cx, float cy, float r, MapNpcs::Kind kind, bool highlight) const {
  const Color dark(0.08f, 0.06f, 0.04f, 1.f);
  const Color green(0.25f, 0.68f, 0.3f, 1.f);
  const float o = std::max(1.f, r * 0.22f); // outline width
  if(highlight)
    fillCircle(p, cx, cy, r + o * 2.5f, Color(1.f, 1.f, 0.85f, 0.85f));

  if(kind == MapNpcs::Kind::Enemy) {
    // red diamond
    const float e = r * 0.8f;
    const PointF out[4] = {PointF(cx, cy - e - o * 1.4f), PointF(cx + e + o * 1.4f, cy), PointF(cx, cy + e + o * 1.4f),
                       PointF(cx - e - o * 1.4f, cy)};
    const PointF in[4]  = {PointF(cx, cy - e), PointF(cx + e, cy), PointF(cx, cy + e), PointF(cx - e, cy)};
    fillPolygon(p, out, 4, dark);
    fillPolygon(p, in, 4, Color(0.88f, 0.16f, 0.1f, 1.f));
    return;
    }
  if(kind == MapNpcs::Kind::Friendly) {
    // small green dot
    fillCircle(p, cx, cy, r * 0.6f + o, dark);
    fillCircle(p, cx, cy, r * 0.6f, green);
    return;
    }
  // traders and trainers: a green disc with a gold coin, a blue book, or both side by side
  fillCircle(p, cx, cy, r + o, dark);
  fillCircle(p, cx, cy, r, green);
  const bool  both = kind == MapNpcs::Kind::TraderTrainer;
  const float s    = both ? r * 0.42f : r * 0.62f;
  if(MapNpcs::isTrader(kind)) {
    const float x = both ? cx - r * 0.4f : cx;
    fillCircle(p, x, cy, s + o * 0.6f, dark);
    fillCircle(p, x, cy, s, Color(0.95f, 0.76f, 0.18f, 1.f));
    }
  if(MapNpcs::isTrainer(kind)) {
    const float x = both ? cx + r * 0.4f : cx;
    fillBox(p, x - s - o * 0.6f, cy - s * 0.8f - o * 0.6f, x + s + o * 0.6f, cy + s * 0.8f + o * 0.6f, dark);
    fillBox(p, x - s, cy - s * 0.8f, x + s, cy + s * 0.8f, Color(0.25f, 0.45f, 0.95f, 1.f));
    fillBox(p, x - o * 0.3f, cy - s * 0.8f, x + o * 0.3f, cy + s * 0.8f, Color(0.9f, 0.9f, 1.f, 1.f));
    }
  }

void DocumentMenu::drawNpcs(Painter& p, const MapView::RectF& viewR, const Rect& page) {
  const auto list = npcMarkers();
  if(list.empty())
    return;
  const float r = npcRadius();
  p.pushState();
  p.setScissor(pageClip(view, viewR, page));
  for(auto& m : list) {
    PointF c;
    if(!npcScreenPos(viewR, page, m, c))
      continue;
    if(m.quest)
      drawQuestGlow(p, c.x, c.y, r);
    drawNpcIcon(p, c.x, c.y, r, m.kind, m.instance == hoverNpc);
    }
  p.popState();
  }

// --- hint markers (L15-H3) ---

// a zone marker sits this many marker radii above the zone's label point, so it does not cover the name
static constexpr float ZoneMarkerLift = 2.4f;

bool DocumentMenu::isHintView() const {
  return hintView && !parent && view.zoom == hintView->zoom && view.cu == hintView->cu && view.cv == hintView->cv;
  }

void DocumentMenu::focusPendingHint() {
  auto game = Gothic::inst().gameSession();
  if(!isMap() || pinWorld.empty() || game == nullptr)
    return;
  const auto* pending = game->hintRuntime().pending();
  if(pending == nullptr || !pending->mapOpened)
    return;

  const auto& list = game->mapHintMarkers();
  auto        outline = [this](std::string_view id) {
    const auto* zone = MapZones::find(pinWorld, id);
    return zone != nullptr ? zone->outline : std::span<const MapZones::Point>();
    };
  auto bounds = MapHintMarkers::focusBounds(list, outline);
  if(bounds.empty)
    return; // nothing to show: the whole map, as without markers

  // zone targets are shown as areas (drawHintAreas); only a hint without them marks its place's zone as selected
  const MapZones::Zone* zone    = nullptr;
  size_t                targets = 0;
  bool                  areas   = false;
  for(auto& m : list) {
    if(!m.pending || !m.resolved)
      continue;
    ++targets;
    areas = areas || m.kind == MapHintMarkers::Kind::Zone;
    if(auto z = m.zone.empty() ? nullptr : MapZones::find(pinWorld, m.zone))
      zone = z;
    }
  if(targets == 1 && zone != nullptr) {
    if(!focusOn(FocusTarget::ofZone(zone->id), !areas))
      return;
    }
  else {
    static constexpr float MinFocus = 8000.f; // world units around a single point
    bounds.pad(MinFocus);
    if(!focusOn(FocusTarget::ofRect(bounds.x0, bounds.z0, bounds.x1 - bounds.x0, bounds.z1 - bounds.z0), false))
      return;
    if(zone != nullptr && !areas) {
      selection.assign(zone->outline.begin(), zone->outline.end());
      selectedZone = int(zone - MapZones::all().data());
      }
    }
  hintView = view;
  }

float DocumentMenu::hintRadius() const {
  return pinRadius() * 1.2f;
  }

int DocumentMenu::hintAt(const Point& pos) const {
  auto game = Gothic::inst().gameSession();
  if(!isMap() || pinWorld.empty() || game == nullptr)
    return -1;
  const float hit   = hintRadius() + 4.f * Gothic::interfaceScale(this);
  float       best  = hit * hit;
  int         ret   = -1;
  auto&       list  = game->mapHintMarkers();
  auto        pgs   = pageLayout();
  const auto  viewR = viewRect(pgs);
  for(auto& pg : pgs)
    for(size_t i = 0; i < list.size(); ++i) {
      PointF c;
      if(!list[i].resolved || !zoneScreenPos(viewR, pg.rect, MapZones::Point{list[i].x, list[i].z}, c))
        continue;
      if(list[i].kind == MapHintMarkers::Kind::Zone)
        c.y -= hintRadius() * ZoneMarkerLift;
      const float dx = c.x - float(pos.x), dy = c.y - float(pos.y);
      if(dx * dx + dy * dy <= best) {
        best = dx * dx + dy * dy;
        ret  = int(i);
        }
      }
  return ret;
  }

int DocumentMenu::hoveredHintMarker() const {
  // pins, the waypoint, the picker, popups and the quest list come first: a hint marker never takes their pointer
  if(popupOpen() || listHover.onPanel() || dragging || hoverPin >= 0 || hoverWaypoint ||
     pickerCellAt(mousePos) >= 0)
    return -1;
  return hintAt(mousePos);
  }

std::string DocumentMenu::hoveredHint() const {
  const int i = hoveredHintMarker();
  if(i < 0)
    return {};
  const auto& m = Gothic::inst().gameSession()->mapHintMarkers()[size_t(i)];
  return m.name.empty() ? std::string("Hint") : "Hint: " + m.name;
  }

void DocumentMenu::drawHintAreas(Painter& p, const MapView::RectF& viewR, const Rect& page) {
  auto game = Gothic::inst().gameSession();
  if(!isMap() || pinWorld.empty() || game == nullptr)
    return;
  const auto& areas = game->mapHintAreas();
  if(areas.empty())
    return;
  const int   hover  = hoveredHintMarker();
  const auto& marks  = game->mapHintMarkers();
  const auto* marker = hover >= 0 && size_t(hover) < marks.size() ? &marks[size_t(hover)] : nullptr;
  const float width  = 2.f * Gothic::interfaceScale(this);

  p.pushState();
  p.setScissor(pageClip(view, viewR, page));
  std::vector<PointF> pt;
  for(auto& a : areas) {
    // stored hints are faint; the pending one and the one under the pointer stand out
    bool strong = a.area.pending;
    if(marker != nullptr)
      strong = strong || std::find(a.area.hints.begin(), a.area.hints.end(), marker->id) != a.area.hints.end() ||
               (marker->kind == MapHintMarkers::Kind::Zone && marker->zone == a.area.zone);
    pt.resize(a.outline.size());
    bool ok = true;
    for(size_t i = 0; i < pt.size(); ++i) {
      float lx = 0, ly = 0;
      ok = MapProjection::worldToPage(projRect(page), projRect(document.wbounds), a.outline[i].x, a.outline[i].z, lx,
                                      ly) &&
           ok;
      view.toScreen(viewR, lx, ly, pt[i].x, pt[i].y);
      }
    if(!ok)
      continue;
    const Color fill(0.86f, 0.12f, 0.62f, strong ? 0.26f : 0.10f);
    for(size_t t = 0; t + 2 < a.triangles.size(); t += 3) {
      PointF tri[3] = {pt[a.triangles[t]], pt[a.triangles[t + 1]], pt[a.triangles[t + 2]]};
      // the painter drops triangles of the other winding than fillCircle(), see drawZoneShade()
      if((tri[1].x - tri[0].x) * (tri[2].y - tri[0].y) - (tri[1].y - tri[0].y) * (tri[2].x - tri[0].x) < 0)
        std::swap(tri[1], tri[2]);
      fillPolygon(p, tri, 3, fill);
      }
    const Color line(0.86f, 0.12f, 0.62f, strong ? 0.95f : 0.45f);
    for(size_t i = 0; i < pt.size(); ++i)
      drawSegment(p, pt[i], pt[(i + 1) % pt.size()], strong ? width * 1.3f : width * 0.8f, line);
    }
  p.popState();
  }

void DocumentMenu::drawHintMarkers(Painter& p, const MapView::RectF& viewR, const Rect& page) {
  auto game = Gothic::inst().gameSession();
  if(!isMap() || pinWorld.empty() || game == nullptr)
    return;
  auto& list = game->mapHintMarkers();
  if(list.empty())
    return;
  const auto* pending = game->hintRuntime().pending();
  const bool  live    = pending != nullptr && pending->mapOpened;

  const float  r = hintRadius();
  const float  o = std::max(1.5f, r * 0.22f);
  const Color  magenta(0.86f, 0.12f, 0.62f, 1.f); // no other marker uses it
  const Color  dark(0.08f, 0.06f, 0.04f, 1.f);
  const double phase = double(Application::tickCount() % 1200) / 1200.0;
  p.pushState();
  p.setScissor(pageClip(view, viewR, page));
  for(auto& m : list) {
    PointF c;
    if(!m.resolved || !zoneScreenPos(viewR, page, MapZones::Point{m.x, m.z}, c))
      continue;
    if(m.kind == MapHintMarkers::Kind::Zone)
      c.y -= r * ZoneMarkerLift;
    // a thin ring marks a hint; the pending one pulses
    if(live && m.pending) {
      const float grow = float(phase);
      strokeCircle(p, c.x, c.y, r * (1.8f + 1.6f * grow), o * 1.4f, Color(0.86f, 0.12f, 0.62f, 1.f - grow));
      update();
      }
    fillCircle(p, c.x, c.y, r * 1.55f + o, Color(1.f, 0.97f, 0.9f, 0.7f));
    strokeCircle(p, c.x, c.y, r * 1.55f + o, o, magenta);

    switch(m.kind) {
      case MapHintMarkers::Kind::Npc:
        drawNpcIcon(p, c.x, c.y, r, MapNpcs::Kind::Friendly, false);
        break;
      case MapHintMarkers::Kind::Monster:
        drawNpcIcon(p, c.x, c.y, r, MapNpcs::Kind::Enemy, false);
        break;
      case MapHintMarkers::Kind::Item:
        drawPinIcon(p, c.x, c.y, r * 0.85f, MapPins::Type::Loot, false);
        break;
      case MapHintMarkers::Kind::Zone:
      case MapHintMarkers::Kind::Place:
      case MapHintMarkers::Kind::Waypoint:
        // a small pin head on the spot
        fillCircle(p, c.x, c.y, r * 0.65f + o, dark);
        fillCircle(p, c.x, c.y, r * 0.65f, magenta);
        fillCircle(p, c.x, c.y, r * 0.22f, Color(1.f, 1.f, 1.f, 1.f));
        break;
      }
    }
  p.popState();
  }
