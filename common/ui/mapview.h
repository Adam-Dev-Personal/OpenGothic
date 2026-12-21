#pragma once

#include <algorithm>
#include <cmath>

// Zoom and pan of a map document (T14, D-019): a view transform between the unzoomed page layout
// ("layout" pixels, as DocumentMenu::pageLayout() returns them) and the screen. The layout rectangle
// of all pages is the view: zoomed in, the pages are scaled up around a centre point and clipped to it.
// No Tempest or game code, so it is unit-tested in tests/debuginterface; later map layers (zones,
// markers) map their layout positions through toScreen() as pins do.
//
// Zoom 1 shows the whole map as before. (cu, cv) is the point of the view, as a fraction from its
// top-left corner (0..1), that is shown in the middle of the view; clamp() keeps it so that the
// zoomed map always fills the view (no empty space past the map edges).
struct MapView {
  struct RectF {
    float x = 0, y = 0, w = 0, h = 0;
    };

  static constexpr float MinZoom = 1.f;
  static constexpr float MaxZoom = 4.f;
  static constexpr float Step    = 1.25f; // per wheel notch (delta 120) and per +/- key
  static constexpr float PinBase = 0.6f;  // pin size at zoom 1, relative to the T2c size
  static constexpr float PinMax  = 1.2f;  // largest pin size, relative to the T2c size

  static constexpr float LabelBase = 0.8f; // map label (zone name) font scale at zoom 1 (T15)
  static constexpr float LabelMax  = 1.2f; // largest label font scale

  float zoom = MinZoom;
  float cu   = 0.5f;
  float cv   = 0.5f;

  void reset() { *this = MapView(); }

  bool isZoomed() const { return zoom > MinZoom * 1.0001f; }

  // Zoom in [MinZoom, MaxZoom], centre so that the map covers the view; non-finite values reset.
  void clamp() {
    if(!std::isfinite(zoom) || !std::isfinite(cu) || !std::isfinite(cv)) {
      reset();
      return;
      }
    zoom          = std::clamp(zoom, MinZoom, MaxZoom);
    const float h = 0.5f / zoom;
    cu            = std::clamp(cu, h, 1.f - h);
    cv            = std::clamp(cv, h, 1.f - h);
    }

  // Layout pixel -> screen pixel.
  void toScreen(const RectF& view, float lx, float ly, float& sx, float& sy) const {
    sx = view.x + view.w * 0.5f + (lx - view.x - cu * view.w) * zoom;
    sy = view.y + view.h * 0.5f + (ly - view.y - cv * view.h) * zoom;
    }

  // Screen pixel -> layout pixel; the inverse of toScreen().
  void toLayout(const RectF& view, float sx, float sy, float& lx, float& ly) const {
    lx = view.x + cu * view.w + (sx - view.x - view.w * 0.5f) / zoom;
    ly = view.y + cv * view.h + (sy - view.y - view.h * 0.5f) / zoom;
    }

  // A layout rectangle (a page) on the screen.
  RectF toScreen(const RectF& view, const RectF& r) const {
    RectF ret;
    toScreen(view, r.x, r.y, ret.x, ret.y);
    ret.w = r.w * zoom;
    ret.h = r.h * zoom;
    return ret;
    }

  // Zooms to `level`, keeping the map point under the screen pixel (sx, sy) where it is.
  void zoomAt(const RectF& view, float sx, float sy, float level) {
    if(view.w <= 0 || view.h <= 0)
      return;
    float lx = 0, ly = 0;
    toLayout(view, sx, sy, lx, ly);
    zoom = std::clamp(std::isfinite(level) ? level : MinZoom, MinZoom, MaxZoom);
    cu   = (lx - view.x - (sx - view.x - view.w * 0.5f) / zoom) / view.w;
    cv   = (ly - view.y - (sy - view.y - view.h * 0.5f) / zoom) / view.h;
    clamp();
    }

  // Zoom level and centre as fractions of the view (debug interface `map_zoom`).
  void setCenter(float level, float u, float v) {
    zoom = level;
    cu   = u;
    cv   = v;
    clamp();
    }

  // Zooms so that the layout rectangle `target` fills the view with a relative margin (0.15 = 15 % room around it)
  // and centres it (L15-T4): zoom = min(view.w / target.w, view.h / target.h) / (1 + margin), clamped to
  // MinZoom..MaxZoom (a target as large as the map shows the whole map, a tiny one stops at MaxZoom); near a map
  // edge clamp() moves the centre so that the map still fills the view. Unchanged, and false, for an empty view,
  // an empty target or a non-finite value.
  bool fitRect(const RectF& view, const RectF& target, float margin = 0.f) {
    if(!(view.w > 0) || !(view.h > 0) || !(target.w > 0) || !(target.h > 0) || !std::isfinite(view.x) ||
       !std::isfinite(view.y) || !std::isfinite(view.w) || !std::isfinite(view.h) || !std::isfinite(target.x) ||
       !std::isfinite(target.y) || !std::isfinite(target.w) || !std::isfinite(target.h) || !std::isfinite(margin))
      return false;
    const float m = std::max(margin, 0.f);
    zoom          = std::min(view.w / target.w, view.h / target.h) / (1.f + m);
    cu            = (target.x + target.w * 0.5f - view.x) / view.w;
    cv            = (target.y + target.h * 0.5f - view.y) / view.h;
    clamp();
    return true;
    }

  // Moves the map with the pointer by (dx, dy) screen pixels.
  void panBy(const RectF& view, float dx, float dy) {
    if(view.w <= 0 || view.h <= 0)
      return;
    cu -= dx / (view.w * zoom);
    cv -= dy / (view.h * zoom);
    clamp();
    }

  // Zoom factor of a wheel event: Step per notch of 120, proportional for smaller (trackpad) deltas.
  static float wheelFactor(int delta) { return std::pow(Step, float(delta) / 120.f); }

  // Pin size relative to the T2c size: grows with the square root of the zoom, up to PinMax.
  static float pinScale(float zoom) { return std::min(PinBase * std::sqrt(std::max(zoom, MinZoom)), PinMax); }

  // Font scale of map labels (zone names, T15): the pin rule (square root of the zoom, capped) with its own
  // base, in steps of 0.1, because every distinct font scale is a separately cached font.
  static float labelScale(float zoom) {
    const float s = std::min(LabelBase * std::sqrt(std::max(zoom, MinZoom)), LabelMax);
    return std::round(s * 10.f) / 10.f;
    }
  };
