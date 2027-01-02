// What the mouse and the keys of Windows mean to the app.
#include "win.h"
#include <windowsx.h>

static std::pair<float, float> at(LPARAM l) {
  float s = app->canvas.scale;
  return {float(GET_X_LPARAM(l)) / s, float(GET_Y_LPARAM(l)) / s};
}
static void mouseMoved(LPARAM l) {
  static POINT last{-1, -1};
  POINT p;
  GetCursorPos(&p);
  bool really = p.x != last.x || p.y != last.y;
  last = p;
  auto [x, y] = at(l);
  app->mouseMoved(x, y, really);
  TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, window, 0};
  TrackMouseEvent(&t);
}
static float toGo;  // of a notch of the wheel
static void glide() {
  float step = std::abs(toGo) < 2 ? toGo : toGo * .35f;
  toGo -= step;
  app->scrollBy(step);
  if (toGo) after(15, glide);
}
static void wheel(int turned) {
  float points = -float(turned) / WHEEL_DELTA * 88;
  // a touchpad sends many small ones, which are smooth as they are
  if (std::abs(turned) < WHEEL_DELTA || wantsNoMotion()) return app->scrollBy(points);
  bool still = !toGo;
  toGo += points;
  if (still) glide();
}
static void paste() {
  if (!OpenClipboard(window)) return;
  Bytes t;
  if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
    if (auto *w = (const wchar_t *)GlobalLock(h)) {
      t = narrow(w);
      GlobalUnlock(h);
    }
  }
  CloseClipboard();
  app->typed(t);
}
static bool key(WPARAM k) {
  bool ctrl = GetKeyState(VK_CONTROL) < 0;
  switch (k) {
    case VK_ESCAPE:
      return app->key(Press::esc);
    case VK_DOWN:
      return app->key(Press::down);
    case VK_UP:
      return app->key(Press::up);
    case VK_NEXT:
      return app->key(Press::pageDown);
    case VK_PRIOR:
      return app->key(Press::pageUp);
    case VK_RETURN:
      return app->key(ctrl ? Press::offer : Press::enter);
    case VK_DELETE:
      return app->key(Press::remove);
    case VK_BACK:
      return app->key(ctrl ? Press::backWord : Press::back);
    case 'A':
      return ctrl && app->key(Press::clear);
    case 'V':
      if (ctrl) paste();
      return ctrl;
  }
  return false;
}
static void typed(wchar_t c) {
  static Wide letter;  // the first half of an emoji, until the second one comes
  letter += c;
  if (IS_HIGH_SURROGATE(c)) return;
  app->typed(narrow(letter.c_str(), int(letter.size())));
  letter.clear();
}

/// True when the message was one of these.
bool input(UINT m, WPARAM wp, LPARAM lp) {
  auto [x, y] = at(lp);
  switch (m) {
    case WM_MOUSEMOVE:
      mouseMoved(lp);
      return true;
    case WM_MOUSELEAVE:
      app->mouseLeft();
      return true;
    case WM_LBUTTONDOWN:
      app->mouseDown(x, y);
      SetCapture(window);
      return true;
    case WM_LBUTTONUP:
      ReleaseCapture();
      app->mouseUp(x, y);
      return true;
    case WM_RBUTTONUP:
      app->rowMenu(x, y);
      return true;
    case WM_MOUSEWHEEL:
      wheel(GET_WHEEL_DELTA_WPARAM(wp));
      return true;
    case WM_KEYDOWN:
      return key(wp);
    case WM_CHAR:
      if (wp == ' ' && app->peek && lp & 1 << 30) return true;  // Space is still down
      if (GetKeyState(VK_CONTROL) >= 0 || GetKeyState(VK_MENU) < 0) typed(wchar_t(wp));
      return true;
  }
  return false;
}
