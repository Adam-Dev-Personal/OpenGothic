#include "documentmenu.h"
#include "safearea.h"

#include <Tempest/Brush>
#include <Tempest/Pixmap>

#include "game/gamesession.h"
#include "game/mapfog.h"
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

void DocumentMenu::show(const DocumentMenu::Show &doc) {
  document = doc;
  active   = true;
  fogValid = false;
  update();
  }

void DocumentMenu::close() {
  if(!active)
    return;
  active=false;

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
  if(e.button == Event::ButtonRight)
    close();
  }

void DocumentMenu::paintEvent(PaintEvent &e) {
  if(!active)
    return;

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

  Painter p(e);
  for(auto& i:document.pages) {
    const GthFont* fnt = nullptr;
    if(i.flg&F_Font)
      fnt = &Resources::font(i.font, Resources::FontType::Normal, scale); else
      fnt = &Resources::font(document.font, Resources::FontType::Normal, scale);
    if(fnt==nullptr)
      fnt = &Resources::font(scale);
    auto back = Resources::loadTexture((i.flg&F_Backgr) ? i.img : document.img);
    if(!back)
      continue;

    auto mgr = (i.flg&F_Margin) ? i.margins : document.margins;
    mgr.left   = int(float(mgr.left)  *scale);
    mgr.right  = int(float(mgr.right) *scale);
    mgr.top    = int(float(mgr.top)   *scale);
    mgr.bottom = int(float(mgr.bottom)*scale);

    const int w = int(k*scale*float(back->w()));
    const int h = int(  scale*float(back->h()));

    p.setBrush(*back);
    p.drawRect(x,y,w,h,
               0,0,back->w(),back->h());

    p.setBrush(Color(0.04f,0.04f,0.04f,1));

    fnt->drawText(p,x+mgr.left,
                  y+mgr.top+fnt->pixelSize(),
                  w - mgr.xMargin(),
                  h - mgr.yMargin(),
                  i.text, Tempest::AlignLeft);

    if(document.mapView && document.fog)
      drawFog(p, Rect(x, y, w, h));
    drawPlayer(p, Rect(x, y, w, h));
    x+=w;
    }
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
