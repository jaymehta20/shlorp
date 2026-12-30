// Mouse and keys.
#include "app.h"
#include <algorithm>
#include <windowsx.h>

int App::hitAt(LPARAM l) const {
  float x = float(GET_X_LPARAM(l)) / canvas.scale, y = float(GET_Y_LPARAM(l)) / canvas.scale;
  for (size_t i = hits.size(); i--;)
    if (hits[i].box.has(x, y)) return int(i);
  return -1;
}
void App::mouseMoved(LPARAM l) {
  POINT p;
  GetCursorPos(&p);
  int h = hitAt(l);
  bool moved = p.x != mouse.x || p.y != mouse.y;
  mouse = p;
  if (moved && h >= 0 && hits[size_t(h)].row >= 0 && size_t(hits[size_t(h)].row) < rows.size()) {
    auto &id = rows[size_t(hits[size_t(h)].row)].id;
    if (id != selected) {
      selected = id;
      dirty = true;
    }
  }  // rows sliding under a still mouse must not steal the selection
  if (h != over) {
    over = h;
    dirty = true;
  }
  TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, window, 0};
  TrackMouseEvent(&t);
}
void App::mouseUp(LPARAM l) {
  int h = hitAt(l), p = pressed;
  pressed = -1;
  dirty = true;
  ReleaseCapture();
  if (h >= 0 && h == p) Do(hits[size_t(h)].act)();
}
bool App::key(WPARAM k) {
  bool ctrl = GetKeyState(VK_CONTROL) < 0;
  if (k == VK_ESCAPE) {
    query.empty() || face != Face::list ? close(false) : setQuery("");
    return true;
  }
  if (face == Face::code || face == Face::looking) return false;
  switch (k) {
    case VK_DOWN:
      move(1);
      return true;
    case VK_UP:
      move(-1);
      return true;
    case VK_NEXT:
      move(6);
      return true;
    case VK_PRIOR:
      move(-6);
      return true;
    case VK_RETURN:
      copySelected(true);
      return true;
    case VK_BACK: {
      if (query.empty()) return true;
      Bytes q = query;
      if (ctrl) {
        while (!q.empty() && q.back() == ' ')
          q.pop_back();
        while (!q.empty() && q.back() != ' ')
          q.pop_back();
      } else {
        while (!q.empty() && (uint8_t(q.back()) & 0xC0) == 0x80)
          q.pop_back();
        if (!q.empty()) q.pop_back();
      }
      setQuery(q);
      return true;
    }  // shortcut: the caret is always at the end; a real text field if anyone misses it
    case 'V':
      if (ctrl) {
        if (OpenClipboard(window)) {
          if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
            Bytes t = narrow((const wchar_t *)GlobalLock(h));
            GlobalUnlock(h);
            CloseClipboard();
            std::erase_if(t, [](char c) { return uint8_t(c) < 32; });
            setQuery(query + t.substr(0, 200));
          } else
            CloseClipboard();
        }
        return true;
      }
      break;
    case 'A':
      if (ctrl) {
        setQuery("");
        return true;
      }
      break;
  }
  return false;
}
void App::typed(wchar_t c) {
  if (face != Face::list || c < 32 || c == 127) return;
  halfLetter += c;
  if (IS_HIGH_SURROGATE(c)) return;
  if (query.size() < 200) setQuery(query + narrow(halfLetter.c_str(), int(halfLetter.size())));
  halfLetter.clear();
}
