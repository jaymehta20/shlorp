// The black shape: how big it is, where it is, and how it gets there. And our icon next to the
// clock.
#include "app.h"
#include <algorithm>
#include <cmath>
#include <shellapi.h>
#include <shellscalingapi.h>

static constexpr float side = 34;  // room for the shadow

std::pair<float, float> App::sizeOf(Face f) {
  float n = float(std::min<size_t>(5, link.found().size()));
  switch (f) {
    case Face::news:
      return {330, 66};
    case Face::list:
      return {400, listHeight()};
    case Face::looking:
      return {340, n ? 158 + 50 * n : 268};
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
    place();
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
  ShowWindow(window, SW_SHOWNOACTIVATE);
  SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
  if (focus) {
    before = GetForegroundWindow();
    SetForegroundWindow(window);
    SetFocus(window);
    speakRow();
  }
}
void App::hide() {
  bool mine = GetForegroundWindow() == window;
  ShowWindow(window, SW_HIDE);
  moving = false;
  toW = 150;
  toH = 0;
  builtUnder = under = false;
  canvas.release();
  if (mine && before && IsWindow(before))
    SetForegroundWindow(before);  // hands the keyboard straight back to the app you were in
  before = nullptr;
  after(3000, [this] {
    if (face == Face::idle) SetProcessWorkingSetSize(GetCurrentProcess(), SIZE_T(-1), SIZE_T(-1));
  });
}
void App::place() {
  RECT i = trayPlace();
  POINT p;
  GetCursorPos(&p);
  monitor = under && i.right > i.left ? MonitorFromRect(&i, MONITOR_DEFAULTTOPRIMARY)
                                      : MonitorFromPoint(p, MONITOR_DEFAULTTOPRIMARY);
  UINT x = 96, y;
  GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &x, &y);
  canvas.scale = float(x) / 96;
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
  MONITORINFO m{};
  m.cbSize = sizeof m;
  GetMonitorInfoW(monitor, &m);
  float s = canvas.scale;
  POINT at{(m.rcMonitor.left + m.rcMonitor.right) / 2 - LONG(cw * s / 2), m.rcMonitor.top};
  if (builtUnder) {
    RECT i = trayPlace();
    if (i.right <= i.left)
      i = {m.rcWork.right - LONG(180 * s), m.rcWork.bottom, m.rcWork.right - LONG(180 * s),
           m.rcMonitor.bottom};
    bool below = (i.top + i.bottom) / 2 < (m.rcMonitor.top + m.rcMonitor.bottom) / 2;
    float gap = 10 * s, half = toW * s / 2;
    float x = std::clamp(float(i.left + i.right) / 2, float(m.rcWork.left) + half + gap,
                         float(m.rcWork.right) - half - gap);
    at.x = LONG(x - float(cw) * s / 2);
    at.y = below ? LONG(float(m.rcWork.top) + gap - top * s - slide * s)
                 : LONG(float(m.rcWork.bottom) - gap - (top + toH) * s + slide * s);
  }
  canvas.end(window, at, alpha);
}

// ---- the icon next to the clock: black or white, whatever the taskbar is
RECT trayPlace() {
  RECT r{};
  NOTIFYICONIDENTIFIER i{};
  i.cbSize = sizeof i;
  i.hWnd = window;
  i.uID = 1;
  if (FAILED(Shell_NotifyIconGetRect(&i, &r))) r = {};
  return r;
}
static HICON trayIcon() {
  DWORD light = 0, n = sizeof light;
  RegGetValueW(HKEY_CURRENT_USER,
               L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
               L"SystemUsesLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &n);
  int s = GetSystemMetricsForDpi(SM_CXSMICON, GetDpiForSystem());
  Bytes b = resource(3);
  Pic p = decode(b.data(), b.size(), s);
  if (!p.w) return LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1));
  for (auto &c : p.px) {
    uint32_t a = c >> 24, v = light ? 0 : a;
    c = a << 24 | v << 16 | v << 8 | v;
  }
  Bytes none(size_t((s + 15) / 16 * 2 * s), 0);
  ICONINFO i{TRUE, 0, 0, CreateBitmap(s, s, 1, 1, none.data()),
             CreateBitmap(s, s, 1, 32, p.px.data())};
  HICON h = CreateIconIndirect(&i);
  DeleteObject(i.hbmMask);
  DeleteObject(i.hbmColor);
  return h;
}
void tray(DWORD what) {
  static HICON h;
  NOTIFYICONDATAW d{};
  d.cbSize = sizeof d;
  d.hWnd = window;
  d.uID = 1;
  d.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
  d.uCallbackMessage = WM_TRAY;
  lstrcpyW(d.szTip, L"Shlorp");
  d.uVersion = NOTIFYICON_VERSION_4;
  HICON old = h;
  if (what != NIM_DELETE) d.hIcon = h = trayIcon();
  Shell_NotifyIconW(what, &d);
  if (what == NIM_ADD) Shell_NotifyIconW(NIM_SETVERSION, &d);
  if (old) DestroyIcon(old);
}
