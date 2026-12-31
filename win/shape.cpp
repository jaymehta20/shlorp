// Our window: where it is. And our icon next to the clock.
#include "win.h"
#include <algorithm>
#include <cmath>
#include <shellapi.h>
#include <shellscalingapi.h>

static HWND before;  // the window you were in, which gets the keyboard back
static HMONITOR monitor;

void chooseScreen(App &a) {
  RECT i = trayPlace();
  POINT p;
  GetCursorPos(&p);
  monitor = a.under && i.right > i.left ? MonitorFromRect(&i, MONITOR_DEFAULTTOPRIMARY)
                                        : MonitorFromPoint(p, MONITOR_DEFAULTTOPRIMARY);
  UINT x = 96, y;
  GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &x, &y);
  a.canvas.scale = float(x) / 96;
}
void showWindow(bool focus) {
  ShowWindow(window, SW_SHOWNOACTIVATE);
  SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
  if (!focus) return;
  before = GetForegroundWindow();
  SetForegroundWindow(window);
  SetFocus(window);
}
void keepFocus() {
  before = nullptr;
}
void hideWindow() {
  bool mine = GetForegroundWindow() == window;
  ShowWindow(window, SW_HIDE);
  if (mine && before && IsWindow(before)) SetForegroundWindow(before);
  before = nullptr;
  after(3000, [] {
    if (app->face == Face::idle)
      SetProcessWorkingSetSize(GetCurrentProcess(), SIZE_T(-1), SIZE_T(-1));
  });
}
void present(App &a, const Spot &spot) {
  MONITORINFO m{};
  m.cbSize = sizeof m;
  GetMonitorInfoW(monitor, &m);
  float s = a.canvas.scale;
  SIZE size = drawn(a.canvas);
  POINT at{(m.rcMonitor.left + m.rcMonitor.right) / 2 - size.cx / 2, m.rcMonitor.top};
  if (spot.shapeTop > 0) {  // under the icon
    RECT i = trayPlace();
    if (i.right <= i.left)
      i = {m.rcWork.right - LONG(180 * s), m.rcWork.bottom, m.rcWork.right - LONG(180 * s),
           m.rcMonitor.bottom};
    bool below = (i.top + i.bottom) / 2 < (m.rcMonitor.top + m.rcMonitor.bottom) / 2;
    float gap = 10 * s, half = spot.shapeWidth * s / 2;
    float x = std::clamp(float(i.left + i.right) / 2, float(m.rcWork.left) + half + gap,
                         float(m.rcWork.right) - half - gap);
    at.x = LONG(x - float(size.cx) / 2);
    at.y = below ? LONG(float(m.rcWork.top) + gap - (spot.shapeTop + spot.slide) * s)
                 : LONG(float(m.rcWork.bottom) - gap -
                        (spot.shapeTop + spot.shapeHeight - spot.slide) * s);
  }
  put(a.canvas, window, at, spot.opacity);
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
