// One file that installs itself: it copies itself to its own folder and starts from there.
#include "win.h"
#include <shellapi.h>
#include <shlobj.h>

const char *const platform = "windows";
static constexpr const wchar_t *runKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static constexpr const wchar_t *uninstallKey =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Shlorp";

Wide home() {
  return known(FOLDERID_LocalAppData) + L"\\Programs\\Shlorp";
}
Wide installedExe() {
  return home() + L"\\Shlorp.exe";
}
/// The version before this one: a running exe cannot be deleted, only moved aside.
static Wide oldExe() {
  return home() + L"\\Shlorp.old";
}
static Wide shortcut() {
  return known(FOLDERID_Programs) + L"\\Shlorp.lnk";
}
static Wide thisExe() {
  wchar_t p[1024];
  GetModuleFileNameW(nullptr, p, 1024);
  return p;
}
static bool exists(const Wide &path) {
  return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}
bool isInstalled() {
  return !lstrcmpiW(thisExe().c_str(), installedExe().c_str());
}

static bool start(const Wide &exe, Wide line, DWORD flags = 0, const wchar_t *dir = nullptr) {
  STARTUPINFOW s{};
  s.cb = sizeof s;
  PROCESS_INFORMATION p{};
  if (!CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, flags, nullptr, dir, &s,
                      &p))
    return false;
  AllowSetForegroundWindow(p.dwProcessId);
  CloseHandle(p.hThread);
  CloseHandle(p.hProcess);
  return true;
}
static bool startInstalled(const Wide &args = L"") {
  return start(installedExe(), L"\"" + installedExe() + L"\" " + args);
}

static void setText(const wchar_t *key, const wchar_t *name, const Wide &v) {
  RegSetKeyValueW(HKEY_CURRENT_USER, key, name, REG_SZ, v.c_str(), DWORD(v.size() + 1) * 2);
}
bool opensAtLogin() {
  return RegGetValueW(HKEY_CURRENT_USER, runKey, L"Shlorp", RRF_RT_REG_SZ, nullptr, nullptr,
                      nullptr) == 0;
}
void setOpensAtLogin(bool on) {
  if (on)
    setText(runKey, L"Shlorp", L"\"" + installedExe() + L"\" --quiet");
  else
    RegDeleteKeyValueW(HKEY_CURRENT_USER, runKey, L"Shlorp");
}

/// In the Start menu, and in Settings > Apps.
static void registerApp() {
  Wide exe = installedExe();
  setText(uninstallKey, L"DisplayName", L"Shlorp");
  setText(uninstallKey, L"DisplayVersion", L"" SHLORP_VERSION);
  setText(uninstallKey, L"Publisher", L"Shlorp");
  setText(uninstallKey, L"DisplayIcon", exe);
  setText(uninstallKey, L"UninstallString", L"\"" + exe + L"\" --uninstall");
  DWORD one = 1;
  for (auto k : {L"NoModify", L"NoRepair"})
    RegSetKeyValueW(HKEY_CURRENT_USER, uninstallKey, k, REG_DWORD, &one, 4);

  Com<IShellLinkW> l;
  Com<IPersistFile> f;
  if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&l))))
    return;
  l->SetPath(exe.c_str());
  l->SetDescription(L"Copy here, paste there");
  if (SUCCEEDED(l.As(&f))) f->Save(shortcut().c_str(), TRUE);
}

void quitOther() {
  for (int i = 0; i < 60; i++) {
    HWND w = FindWindowW(L"Shlorp", nullptr);
    if (!w) break;
    SendMessageTimeoutW(w, WM_LEAVE, 0, 0, SMTO_ABORTIFHUNG, 1000, nullptr);
    Sleep(50);
  }
}

/// Puts these bytes where the app lives, also while the old one is still running from there.
static bool putInPlace(const Bytes &exe) {
  Wide to = installedExe(), old = oldExe(), next = home() + L"\\Shlorp.next";
  SHCreateDirectoryExW(nullptr, home().c_str(), nullptr);
  if (!writeFile(next, exe)) return false;
  DeleteFileW(old.c_str());
  bool had = MoveFileExW(to.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING);
  if (MoveFileExW(next.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING)) return true;
  if (had) MoveFileExW(old.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING);
  return false;
}

bool moveIn() {
  bool first = !exists(installedExe());
  auto exe = readFile(thisExe());
  quitOther();
  if (exe && putInPlace(*exe)) {
    registerApp();
    if (first) setOpensAtLogin(true);
    if (startInstalled()) return true;
  }
  if (!first) startInstalled(L"--quiet");  // the one that was there goes on
  MessageBoxW(nullptr, L"Shlorp could not be installed. Is the disk full?", L"Shlorp",
              MB_OK | MB_ICONWARNING);
  return false;
}

void tidyAfterUpdate() {
  if (!exists(oldExe())) return;
  registerApp();  // the version number in Settings > Apps
  after(2000, [] { DeleteFileW(oldExe().c_str()); });
}

/// Puts the update in place. It starts the next time the app does.
bool App::swap() {
  bool ok = update && putInPlace(updateFile);
  update.reset();
  return ok;
}
void App::install() {
  if (swap() && startInstalled(L"--updated"))
    DestroyWindow(window);
  else
    tell("The update did not work", "Shlorp tries again later");
}

int uninstall() {
  if (MessageBoxW(nullptr, L"Remove Shlorp from this PC? Your other devices keep their copies.",
                  L"Shlorp", MB_OKCANCEL | MB_ICONQUESTION) != IDOK)
    return 0;
  quitOther();
  setOpensAtLogin(false);
  RegDeleteTreeW(HKEY_CURRENT_USER, uninstallKey);
  DeleteFileW(shortcut().c_str());
  forgetEverything();
  // an exe cannot delete itself: a hidden cmd does, a moment later
  wchar_t sys[MAX_PATH];
  GetSystemDirectoryW(sys, MAX_PATH);
  start(Wide(sys) + L"\\cmd.exe",
        L"cmd.exe /c ping -n 3 127.0.0.1 >nul & del /q \"" + installedExe() + L"\" \"" + oldExe() +
            L"\" & rmdir \"" + home() + L"\"",
        CREATE_NO_WINDOW, sys);
  return 0;
}
