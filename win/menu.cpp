// Shows a menu the way Windows does.
#include "win.h"

static Bytes escape(const Bytes &s) {
  Bytes o;
  for (char c : s) {
    o += c;
    if (c == '&') o += c;
  }
  return o;
}
static HMENU build(const std::vector<Item> &items, std::vector<Do> &acts) {
  HMENU m = CreatePopupMenu();
  for (auto &i : items) {
    Wide title = wide(escape(i.title));
    if (i.title.empty())
      AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    else if (!i.inside.empty())
      AppendMenuW(m, MF_POPUP, UINT_PTR(build(i.inside, acts)), title.c_str());
    else {
      acts.push_back(i.act);
      UINT look = (i.act ? 0u : MF_GRAYED) | (i.checked.value_or(false) ? MF_CHECKED : 0u);
      AppendMenuW(m, MF_STRING | look, acts.size(), title.c_str());
    }
  }
  return m;
}
void popUp(std::vector<Item> items) {
  std::vector<Do> acts;
  HMENU m = build(items, acts);
  POINT p;
  GetCursorPos(&p);
  app->inMenu = true;
  if (app->face != Face::list) SetForegroundWindow(window);
  SetTimer(window, 1, 30, nullptr);  // the menu has a loop of its own, and copies keep coming
  int pick = TrackPopupMenuEx(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, window, nullptr);
  KillTimer(window, 1);
  DestroyMenu(m);
  app->inMenu = false;
  PostMessageW(window, WM_NULL, 0, 0);
  if (pick) acts[size_t(pick) - 1]();
}
