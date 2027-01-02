// Where it starts, and what Windows tells us.
#include "win.h"
#include <dwmapi.h>
#include <ws2ipdef.h>
#include <iphlpapi.h>
#include <shellapi.h>

HWND window;
/// Its libraries only come from Windows itself. The first time it runs from Downloads, where a
/// website can put a file next to it.
extern "C" const IMAGE_LOAD_CONFIG_DIRECTORY64 _load_config_used [[gnu::used]] = {
    .Size = sizeof _load_config_used, .DependentLoadFlags = LOAD_LIBRARY_SEARCH_SYSTEM32};
const char *const networkHint =
    "Stay on the same Wi-Fi. If Windows asks about the network, choose Allow.";

static bool withWindowsKey = true;  // the shortcut
Bytes howToOpen() {
  return Bytes(withWindowsKey ? "Win" : "Ctrl") + " Alt V shows everything you copied";
}

static HANDLE networkNews;

static void stopEverything() {
  if (networkNews) CancelMibChangeNotify2(networkNews);
  networkNews = nullptr;
  app->keepHistory(true);
  app->swap();  // who never clicks Restart gets the update the next time
  app->link.stop();
  goodbye();
  app->board.tidy({});
}

static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
  static UINT taskbar = RegisterWindowMessageW(L"TaskbarCreated");
  if (!app) return DefWindowProcW(w, m, wp, lp);
  if (m == taskbar) {
    tray(NIM_ADD);
    return 0;
  }
  if (input(m, wp, lp)) return 0;
  switch (m) {
    case WM_DO: {
      std::unique_ptr<Do> d((Do *)lp);
      if (*d) (*d)();
      return 0;
    }
    case WM_NET:
      ready(Sock(wp));
      // with many calls at once the next one sometimes went unsaid, and then all after it
      if (WSAGETSELECTEVENT(lp) == FD_ACCEPT) watch(Sock(wp));
      return 0;
    case WM_TIMER:
      runTimers();
      if (app->dirty && app->face != Face::idle) app->frame();
      return 0;
    case WM_TRAY:
      if (LOWORD(lp) == NIN_SELECT || LOWORD(lp) == NIN_KEYSELECT) app->trayClicked();
      if (LOWORD(lp) == WM_CONTEXTMENU) app->menu();
      return 0;
    case WM_OPEN:
      app->openUp(true);
      return 0;
    case WM_LEAVE:
      DestroyWindow(w);
      return 0;
    case WM_HOTKEY:
      app->toggle();
      return 0;
    case WM_CLIPBOARDUPDATE:
      app->link.keepAwake(500);  // the phone wakes up while we wait for all of the copy
      app->board.changed();
      return 0;
    case WM_RENDERFORMAT:
      app->board.render(UINT(wp));
      return 0;
    case WM_RENDERALLFORMATS:
      app->board.renderAll();
      return 0;
    case WM_ACTIVATE:
      if (LOWORD(wp) == WA_INACTIVE && app->face == Face::list && !app->inMenu) {
        app->lostFocus = steadyMs();
        keepFocus();
        app->close();
      }
      return 0;
    case WM_MOUSEACTIVATE:
      return app->face == Face::list ? MA_ACTIVATE : MA_NOACTIVATE;
    case WM_SETTINGCHANGE:
      if (lp && !lstrcmpW((const wchar_t *)lp, L"ImmersiveColorSet")) tray(NIM_MODIFY);
      return 0;
    case WM_DPICHANGED:
      // also comes when our own window opens on a screen with another scale
      if (LOWORD(wp) == UINT(app->canvas.scale * 96 + 0.5f)) return 0;
      [[fallthrough]];
    case WM_DISPLAYCHANGE:
      if (app->face == Face::news || app->face == Face::list) app->close(false);
      return 0;
    case WM_POWERBROADCAST:
      if (wp == PBT_APMRESUMEAUTOMATIC) {
        app->browseAgain();
        app->link.check();
      }
      return TRUE;
    case WM_GETOBJECT:
      return describeWindow(wp, lp);
    case WM_QUERYENDSESSION:
      return TRUE;
    case WM_ENDSESSION:
      if (wp) stopEverything();
      return 0;
    case WM_CLOSE:
      return 0;
    case WM_DESTROY:
      tray(NIM_DELETE);
      stopEverything();
      Sleep(100);  // the goodbye has to leave first
      PostQuitMessage(0);
      return 0;
  }
  return DefWindowProcW(w, m, wp, lp);
}

/// Another Shlorp is already running: ask that one to show itself.
static bool handOver(bool quiet) {
  CreateMutexW(nullptr, FALSE, L"Local\\Shlorp");
  if (GetLastError() != ERROR_ALREADY_EXISTS) return false;
  HWND other = nullptr;
  for (int i = 0; i < 40 && !(other = FindWindowW(L"Shlorp", nullptr)); i++)
    Sleep(50);
  if (!other) return false;
  if (!quiet) {
    DWORD p;
    GetWindowThreadProcessId(other, &p);
    AllowSetForegroundWindow(p);
    PostMessageW(other, WM_OPEN, 0, 0);
  }
  return true;
}

static void makeWindow(HINSTANCE me) {
  WNDCLASSW c{};
  c.lpfnWndProc = proc;
  c.hInstance = me;
  c.lpszClassName = L"Shlorp";
  c.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  c.hIcon = LoadIconW(me, MAKEINTRESOURCEW(1));
  RegisterClassW(&c);
  window = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST, L"Shlorp", L"Shlorp",
                           WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, me, nullptr);
}

void quit() {
  DestroyWindow(window);
}
bool wantsNoMotion() {
  BOOL on = TRUE;
  SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &on, 0);
  return !on;
}

static Bytes computerName() {
  wchar_t name[256] = L"PC";
  DWORD n = 256;
#ifdef DEBUG
  if (GetEnvironmentVariableW(L"SHLORP_NAME", name, n)) return narrow(name);
#endif
  GetComputerNameExW(ComputerNamePhysicalDnsHostname, name, &n);
  return narrow(name);
}

static void everyTenMinutes() {  // rarely: every ping wakes the phone
  after(600'000, [] {
    app->link.check();
    app->checkForUpdate();
    everyTenMinutes();
  });
}

static void everyMinute(int64_t woke) {  // a phone listens for five minutes at a time
  after(60'000, [woke] {
    LASTINPUTINFO last{sizeof last, 0};
    GetLastInputInfo(&last);
    int64_t now = steadyMs();
    bool due = GetTickCount() - last.dwTime < 60'000 && now - woke >= 239'000;
    if (due) app->link.wakePhones();
    everyMinute(due ? now : woke);
  });
}

/// Draws while something moves, and sleeps until there is something to do.
static int loop() {
  while (true) {
    MSG m;
    while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
      if (m.message == WM_QUIT) return 0;
      TranslateMessage(&m);
      DispatchMessageW(&m);
    }
    int64_t next = runTimers();
    if (app->face != Face::idle || app->moving) {
      if (app->dirty || app->moving) app->frame();
      if (app->moving) {
        if (FAILED(DwmFlush())) Sleep(8);
        continue;
      }
    }
    MsgWaitForMultipleObjectsEx(0, nullptr, next < 0 ? INFINITE : DWORD(next), QS_ALLINPUT,
                                MWMO_INPUTAVAILABLE);
  }
}

int WINAPI wWinMain(HINSTANCE me, HINSTANCE, PWSTR line, int) {
  Wide args = line;
  auto has = [&](const wchar_t *word) { return args.find(word) != Wide::npos; };
  bool quiet = has(L"--quiet"), updated = has(L"--updated"), testing = false;
#ifdef DEBUG
  testing = GetEnvironmentVariableW(L"SHLORP_TEST", nullptr, 0) > 0;
#endif
  if (CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED) < 0) return 1;
  if (has(L"--uninstall")) return uninstall();
  if (!testing && !isInstalled()) return moveIn() ? 0 : 1;
  if (updated) quitOther();
  if (!testing) {
    if (handOver(quiet)) return 0;
    tidyAfterUpdate();
  }

  WSADATA ws;
  WSAStartup(0x202, &ws);
  makeWindow(me);
  static App it(load(), computerName());
  app = &it;
  tray(NIM_ADD);
  bool keys = !testing || GetEnvironmentVariableW(L"SHLORP_KEYS", nullptr, 0);
  if (keys && !RegisterHotKey(window, 1, MOD_WIN | MOD_ALT | MOD_NOREPEAT, 'V')) {
    withWindowsKey = false;
    RegisterHotKey(window, 1, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'V');
  }
  app->board.start();
  app->browseAgain();
  app->link.start();
  // called on a thread of Windows, and not for how things are now
  NotifyIpInterfaceChange(
      AF_UNSPEC,
      [](PVOID, PMIB_IPINTERFACE_ROW, MIB_NOTIFICATION_TYPE) {
        post([] { app->link.networkChanged(); });
      },
      nullptr, FALSE, &networkNews);
  everyTenMinutes();
  everyMinute(0);
  if (!testing || GetEnvironmentVariableW(L"SHLORP_UPDATES", nullptr, 0))
    after(testing ? 0 : 15'000, [] { app->checkForUpdate(); });

  if (app->link.circle.devices.empty())
    app->link.startPairing();
  else if (updated)
    app->tell("Shlorp " SHLORP_VERSION, "Up to date");
  else if (!testing && !quiet)
    app->openUp(true);
#ifdef DEBUG
  if (testing) remoteControl();
#endif
  return loop();
}
