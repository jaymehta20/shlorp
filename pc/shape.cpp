// The black shape: how big it is, and how it gets there.
#include "app.h"
#include <algorithm>
#include <cmath>

static constexpr float side = 34;  // room for the shadow

std::pair<float, float> App::sizeOf(Face f) {
  float n = float(std::min<size_t>(5, link.found().size()));
  switch (f) {
    case Face::news:
      return {330, 66};
    case Face::list:
      return peek ? std::pair{Peek::width, peekHeight()} : std::pair{400.f, listHeight()};
    case Face::looking:
      return {340, isBrandNew() ? 350 : n ? 158 + 50 * n : 268};
    case Face::first:
      return {340, 272};
    case Face::code:
      return {340, 194};
    default:
      return {150, 0};
  }
}
static float spring(float t, float seconds, float bounce) {
  float z = 1 - bounce, w = 2 * 3.14159265f / seconds;
  if (z >= 1) return 1 - std::exp(-w * t) * (1 + w * t);
  float d = w * std::sqrt(1 - z * z);
  return 1 - std::exp(-z * w * t) * (std::cos(d * t) + z * w / d * std::sin(d * t));
}
std::pair<float, float> App::now() {
  if (!moving) return {toW, toH};
  float t = float(steadyMs() - began) / 1000;
  bool grows = toH > fromH;
  if (t > (grows ? .6f : .4f)) {
    moving = false;
    return {toW, toH};
  }
  float k = builtUnder ? 1 : spring(t, grows ? .36f : .28f, grows && !sameFace ? .22f : 0);
  return {fromW + (toW - fromW) * k, fromH + (toH - fromH) * k};
}
void App::show(Face next, bool animated) {
  auto [w, h] = now();
  auto [nw, nh] = sizeOf(next);
  sameFace = next == face;
  if (!sameFace) appeared = steadyMs();
  bool appears = face == Face::idle || under != builtUnder,
       focus = next == Face::list && face != Face::list;
  if (next != Face::idle && appears) {
    builtUnder = under;
    chooseScreen(*this);
    w = under ? nw : 150;
    h = under ? nh : 0;
  }
  face = next;
  fromW = w;
  fromH = h;
  toW = nw;
  toH = nh;
  began = steadyMs();
  moving = animated;
  pressed = over = -1;
  hits.clear();
  if (builtUnder && next == Face::idle) {  // fades away, does not shrink
    toW = w;
    toH = h;
  }
  startBlinking();
  if (next == Face::idle && !animated) return hide();
  frame();
  showWindow(focus);
  if (focus) speakRow();
}
void App::hide() {
  hideWindow();
  moving = false;
  toW = 150;
  toH = 0;
  builtUnder = under = false;
  canvas.release();
}
void App::frame() {
  dirty = false;
  auto [w, h] = now();
  float t = float(steadyMs() - began) / 1000;
  if (face == Face::idle && (builtUnder ? t > .1f : !moving)) return hide();
  float alpha = 1, slide = 0;
  if (builtUnder && moving) {
    if (face == Face::idle)
      alpha = 1 - t / .1f;
    else if (fromW == toW && fromH == toH) {
      float k = std::min(1.f, t / .16f);
      alpha = 1 - std::pow(1 - k, 3.f);
      slide = 6 * (1 - alpha);
    }
  }
  float top = builtUnder ? side : 0;
  int cw = int(std::max({fromW, toW}) * 1.08f + 2 * side),
      ch = int(std::max(fromH, toH) * 1.12f + top + side);
  canvas.begin(cw, ch);
  Box b{(float(cw) - w) / 2, top, w, std::max(h, 0.f)};
  hits.clear();
  if (b.h > 1) {
    canvas.body(b, builtUnder, std::min(1.f, b.h / 60));
    float shown = float(steadyMs() - appeared) / 1000;
    float in = face == Face::idle      ? 0
               : moving && !builtUnder ? std::clamp((shown - .06f) / .2f, 0.f, 1.f)
                                       : 1;
    if (in > 0) {
      canvas.clipBody(b, builtUnder, in);
      auto [fw, fh] = sizeOf(face);
      Box c{(float(cw) - fw) / 2, top, fw, fh};
      paint(c);
      canvas.unclip();
    }
  }
  if (canvas.end())
    present(*this, {top, toW, toH, slide, alpha});
  else
    dirty = true;
}
