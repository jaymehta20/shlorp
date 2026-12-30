// The two menus: settings, and where to send one copy.
#include "app.h"

static Bytes escape(const Bytes &s) {
  Bytes o;
  for (char c : s) {
    o += c;
    if (c == '&') o += c;
  }
  return o;
}
int App::popUp(HMENU m) {
  POINT p;
  GetCursorPos(&p);
  inMenu = true;
  if (face != Face::list) SetForegroundWindow(window);
  SetTimer(window, 1, 30, nullptr);  // the menu has a loop of its own, and copies keep coming
  int pick = TrackPopupMenuEx(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, window, nullptr);
  KillTimer(window, 1);
  DestroyMenu(m);
  inMenu = false;
  PostMessageW(window, WM_NULL, 0, 0);
  return pick;
}
void App::menu() {
  HMENU m = CreatePopupMenu(), share = CreatePopupMenu(), out = CreatePopupMenu();
  auto all = link.circle.devices;
  AppendMenuW(m, MF_STRING | (opensAtLogin() ? MF_CHECKED : 0u), 1, L"Open at login");
  AppendMenuW(m, MF_STRING, 2, L"Clear history");
  AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(m, MF_STRING, 3, L"Add a device");
  if (!all.empty()) {
    for (size_t i = 0; i < all.size(); i++) {
      Bytes n = escape(all[i].name);
      AppendMenuW(share, MF_STRING | (all[i].muted ? 0u : MF_CHECKED), 100 + i,
                  wide(link.isNear(all[i].id) ? n : n + " (away)").c_str());
      AppendMenuW(out, MF_STRING, 200 + i, wide(n + ", from all my devices").c_str());
    }
    AppendMenuW(m, MF_POPUP, UINT_PTR(share), L"Send my copies to");
    AppendMenuW(m, MF_POPUP, UINT_PTR(out), L"Remove");
  }
  AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(m, MF_STRING | MF_GRAYED, 0, L"Version " SHLORP_VERSION);
  AppendMenuW(m, MF_STRING, 5,
              update ? wide("Restart into " + update->version).c_str() : L"Check for updates");
  AppendMenuW(m, MF_STRING, 4, L"Quit Shlorp");
  int p = popUp(m);
  if (all.empty()) {
    DestroyMenu(share);
    DestroyMenu(out);
  }
  if (p == 1) setOpensAtLogin(!opensAtLogin());
  if (p == 2) clear();
  if (p == 3) addDevice();
  if (p == 4) DestroyWindow(window);
  if (p == 5) update ? install() : checkForUpdate(true);
  if (p >= 200)
    link.forget(all[size_t(p) - 200].id);
  else if (p >= 100)
    link.mute(all[size_t(p) - 100].id, !all[size_t(p) - 100].muted);
}

void App::rowMenu(LPARAM l) {
  int h = hitAt(l);
  if (h < 0 || hits[size_t(h)].row < 0 || link.circle.devices.empty()) return;
  Clip c = rows[size_t(hits[size_t(h)].row)];
  selected = c.id;
  auto all = link.circle.devices;
  HMENU m = CreatePopupMenu();
  for (size_t i = 0; i < all.size(); i++)
    AppendMenuW(m, MF_STRING, i + 1, wide("Send to " + escape(all[i].name)).c_str());
  if (all.size() > 1) {
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, 99, L"Send to all devices");
  }
  int pick = popUp(m);
  if (!pick) return;
  std::vector<Bytes> to;
  for (size_t i = 0; i < all.size(); i++)
    if (pick == 99 || pick == int(i) + 1) to.push_back(all[i].id);
  sendTo(c, to);
}
