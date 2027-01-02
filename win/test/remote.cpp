// Lets the test script drive the real app through stdin. Not in the released app. The words are the
// ones of mac/Sources/Shlorp/Debug.swift.
#include "../win.h"
#include <algorithm>
#include <cstdio>
#include <shellapi.h>
#include <shlobj.h>
#include <sstream>

static void picture(const Bytes &file) {  // what is really on the screen where our window is
  RECT r;
  GetWindowRect(window, &r);
  int w = r.right - r.left, h = r.bottom - r.top;
  HDC s = GetDC(nullptr), d = CreateCompatibleDC(s);
  BITMAPINFO b{};
  b.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
  void *bits;
  HBITMAP m = CreateDIBSection(d, &b, DIB_RGB_COLORS, &bits, nullptr, 0);
  SelectObject(d, m);
  BitBlt(d, 0, 0, w, h, s, r.left, r.top, SRCCOPY | CAPTUREBLT);
  GdiFlush();
  Pic p;
  p.w = w;
  p.h = h;
  p.px.assign((uint32_t *)bits, (uint32_t *)bits + size_t(w) * size_t(h));
  size_t black = 0;
  for (auto &c : p.px) {
    black += (c & 0xFFFFFF) < 0x101010;
    c |= 0xFF000000;
  }
  writeFile(wide(file), encodePng(p));
  DeleteDC(d);
  DeleteObject(m);
  ReleaseDC(nullptr, s);
  printf("solid %d\n", int(black * 100 / std::max<size_t>(1, p.px.size())));
}
static void click(size_t i) {
  if (i >= app->hits.size()) return;
  Box b = app->hits[i].box;
  LPARAM l = MAKELPARAM(int((b.x + b.w / 2) * app->canvas.scale),
                        int((b.y + b.h / 2) * app->canvas.scale));
  SendMessageW(window, WM_LBUTTONDOWN, 0, l);
  app->frame();
  SendMessageW(window, WM_LBUTTONUP, 0, l);
}
static void obey(const Bytes &line) {
  static std::map<Bytes, Found> nearby;
  Link &link = app->link;
  size_t sp = line.find(' ');
  Bytes word = line.substr(0, sp), rest = sp == Bytes::npos ? "" : line.substr(sp + 1);
  auto named = [&](auto act) {
    for (auto &d : std::vector(link.circle.devices))
      if (d.name == rest) act(d);
  };
  auto copy = [&](UINT f, const Bytes &b, const wchar_t *mark = nullptr) {
    OpenClipboard(nullptr);
    EmptyClipboard();
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, b.size());
    memcpy(GlobalLock(h), b.data(), b.size());
    GlobalUnlock(h);
    SetClipboardData(f, h);
    if (mark)
      SetClipboardData(RegisterClipboardFormatW(mark),
                       GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, 4));
    CloseClipboard();
  };
  auto copyText = [&](const Bytes &t, const wchar_t *mark = nullptr) {
    Wide w = wide(t);
    copy(CF_UNICODETEXT, Bytes((char *)w.c_str(), (w.size() + 1) * 2), mark);
  };
  if (word == "meet") {
    std::istringstream s(rest);
    Bytes id, name, host;
    int port, kind;
    s >> id >> host >> port >> kind;
    std::getline(s >> std::ws, name);
    id = unhex(id);
    std::vector<Bytes> hosts;  // several with commas between
    std::istringstream list(host);
    for (Bytes one; std::getline(list, one, ',');)
      hosts.push_back(one);
    nearby[id] = {id, name, Kind(kind), hosts, uint16_t(port)};
    link.around(nearby);
  }
  if (word == "open") app->openUp(false);
  if (word == "icon") app->openUp(true);
  if (word == "hotkey") app->toggle();
  if (word == "close") app->close();
  if (word == "clear") app->clear();
  if (word == "pair") app->addDevice();
  if (word == "tap")
    for (auto &f : link.found())
      if (f.name == rest) link.pair(f.id);
  if (word == "yes") link.confirm();
  if (word == "click") click(size_t(atoi(rest.c_str())));
  if (word == "find") app->setQuery(rest);
  if (word == "type")
    for (wchar_t c : wide(rest))
      SendMessageW(window, WM_CHAR, c, 0);
  if (word == "key") SendMessageW(window, WM_KEYDOWN, WPARAM(atoi(rest.c_str())), 0);
  if (word == "copy") copyText(rest);
  if (word == "secret") copyText(rest, L"ExcludeClipboardContentFromMonitorProcessing");
  if (word == "local") copyText(rest, L"CanUploadToCloudClipboard");  // zero: it may not
  if (word == "copyimage")
    if (auto b = readFile(wide(rest))) copy(CF_DIB, asDib(*b));
  if (word == "copyfile") {
    Wide path = wide(rest) + Wide(2, L'\0');  // or several: a|b
    std::replace(path.begin(), path.end(), L'|', L'\0');
    DROPFILES head{sizeof(DROPFILES), {}, FALSE, TRUE};
    copy(CF_HDROP, Bytes((char *)&head, sizeof head) + Bytes((char *)path.data(), path.size() * 2));
  }
  if (word == "sendto") named([&](auto &d) { app->sendTo(app->rows[0], {d.id}); });
  if (word == "mute") named([&](auto &d) { link.mute(d.id, !d.muted); });
  if (word == "remove") named([&](auto &d) { link.forget(d.id); });
  if (word == "news") app->tell(rest, "Ready to paste");
  if (word == "update") {
    app->update = Update{2, 1, rest, "", ""};
    app->refreshFace();
  }
  if (word == "forget") app->forgetAfter = atoi(rest.c_str());
  if (word == "control") {  // a key together with Ctrl
    BYTE keys[256]{}, none[256]{};
    keys[VK_CONTROL] = 0x80;
    SetKeyboardState(keys);
    SendMessageW(window, WM_KEYDOWN, WPARAM(atoi(rest.c_str())), 0);
    SetKeyboardState(none);
  }
  if (word == "install") app->install();
  if (word == "updates") app->checkForUpdate(true);
  if (word == "speed") {
    std::vector<int64_t> all;
    LARGE_INTEGER a, b, f;
    QueryPerformanceFrequency(&f);
    for (int i = 0; i < 40; i++) {
      app->close(false);
      QueryPerformanceCounter(&a);
      app->openUp(false, false);
      QueryPerformanceCounter(&b);
      all.push_back((b.QuadPart - a.QuadPart) * 1000000 / f.QuadPart);
    }
    std::sort(all.begin(), all.end());
    printf("speed open: middle %d us, worst %d us\n", int(all[20]), int(all[39]));
  }
  if (word == "shot") {
    app->frame();
    GdiFlush();
    picture(rest);
    if (Pic p = app->canvas.shown(); p.w) {
      for (auto &c : p.px) {
        uint32_t a = 255 - (c >> 24);
        c = 0xFF000000 | ((c & 0xFF0000) + (0x90 * a / 255 << 16)) |
            ((c & 0xFF00) + (0xB8 * a / 255 << 8)) | ((c & 255) + 0xD8 * a / 255);
      }
      writeFile(wide(rest.substr(0, rest.size() - 4) + "-own.png"), encodePng(p));
    }
  }
  static const char *faces[] = {"idle", "news", "list", "looking", "code", "first"};
  RECT r;
  GetWindowRect(window, &r);
  int waiting = 0;
  for (auto &c : app->history.clips)
    waiting += link.isWaiting(c);
  Bytes board = "-";
  if (OpenClipboard(nullptr)) {
    if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
      board = narrow((const wchar_t *)GlobalLock(h));
      GlobalUnlock(h);
    } else if (HANDLE f = GetClipboardData(CF_HDROP)) {
      wchar_t path[MAX_PATH];
      DragQueryFileW((HDROP)f, 0, path, MAX_PATH);
      board = narrow(path) + " " + hex(sha256(readFile(path).value_or(""))).substr(0, 12);
      if (UINT n = DragQueryFileW((HDROP)f, 0xFFFFFFFF, nullptr, 0); n > 1)
        board += " of " + std::to_string(n);
    } else if (HANDLE d = GetClipboardData(CF_DIB))
      board = "image " + std::to_string(GlobalSize(d));
    CloseClipboard();
  }
  Bytes progress = "-";
  for (auto &c : app->rows)
    if (auto p = link.progress(c.id)) progress = words(*p);
  printf("%s | port %d | id %s | %s %s%s | found [", word.c_str(), link.circle.port,
         hex(link.circle.id).c_str(), faces[int(app->face)],
         link.pairing == Link::comparing ? link.code.c_str() : "", link.agreed ? " agreed" : "");
  for (auto &f : link.found())
    printf("\"%s\" ", f.name.c_str());
  printf("] | devices [");
  for (auto &d : link.circle.devices)
    printf("\"%s%s%s\" ", d.name.c_str(), d.muted ? " muted" : "",
           link.isNear(d.id) ? "" : " away");
  printf("] | rows [");
  for (auto &c : app->rows)
    printf("\"%s\" ", c.title.c_str());
  printf(
      "] | at %d | offer %s | big %s | progress %s | peek %s | tall %d | waiting %d | update %s | "
      "board %s | "
      "window "
      "%ldx%ld at %ld,%ld visible "
      "%d key "
      "%d\n",
      app->at(), app->at() < 0 ? "-" : app->offer(app->rows[size_t(app->at())]).c_str(),
      app->tooBig.c_str(), progress.c_str(), app->peek ? app->peek->detail.c_str() : "-",
      int(app->listHeight()), waiting, app->update ? app->update->version.c_str() : "-",
      board.c_str(), r.right - r.left, r.bottom - r.top, r.left, r.top, IsWindowVisible(window),
      GetForegroundWindow() == window);
  fflush(stdout);
}
void remoteControl() {
  writeFile(folder() + L"\\started", SHLORP_VERSION);  // for update.ts
  app->openLink = [](const Bytes &to) { printf("opens %s\n", to.c_str()); };
  app->showFiles = [](auto &paths) { printf("shows %s\n", paths[0].c_str()); };
  HANDLE h = CreateThread(
      nullptr, 0,
      [](void *) -> DWORD {
        Bytes typed;
        char b[4096];
        DWORD n;
        HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
        while (ReadFile(in, b, sizeof b, &n, nullptr) && n) {
          typed.append(b, n);
          for (size_t at; (at = typed.find('\n')) != Bytes::npos;) {
            Bytes l = typed.substr(0, at);
            if (!l.empty() && l.back() == '\r') l.pop_back();
            post([l] { obey(l); });
            typed.erase(0, at + 1);
          }
        }
        PostMessageW(window, WM_LEAVE, 0, 0);
        return 0;
      },
      nullptr, 0, nullptr);
  CloseHandle(h);
}
