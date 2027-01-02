// Text, files and threads: what the other files need from Windows.
#include "win.h"
#include <shellapi.h>
#include <shlobj.h>
#include <wincrypt.h>
#include <algorithm>

Wide wide(const Bytes &s) {
  int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
  Wide w(size_t(n), 0);
  MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
  return w;
}
Bytes narrow(const wchar_t *w, int len) {
  if (len < 0) len = lstrlenW(w);
  int n = WideCharToMultiByte(CP_UTF8, 0, w, len, nullptr, 0, nullptr, nullptr);
  Bytes s(size_t(n), 0);
  WideCharToMultiByte(CP_UTF8, 0, w, len, s.data(), n, nullptr, nullptr);
  return s;
}
void post(Do act) {
  PostMessageW(window, WM_DO, 0, LPARAM(new Do(std::move(act))));
}
void background(std::function<Do()> work) {
  auto *w = new std::function<Do()>(std::move(work));
  HANDLE h = CreateThread(
      nullptr, 0,
      [](void *p) -> DWORD {
        std::unique_ptr<std::function<Do()>> w((std::function<Do()> *)p);
        post((*w)());
        return 0;
      },
      w, 0, nullptr);
  if (h) CloseHandle(h);
}
Bytes resource(int id) {
  HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(id), RT_RCDATA);
  return Bytes((const char *)LockResource(LoadResource(nullptr, r)), SizeofResource(nullptr, r));
}
Wide known(REFKNOWNFOLDERID id) {
  PWSTR p = nullptr;
  SHGetKnownFolderPath(id, 0, nullptr, &p);
  Wide w = p ? p : L".";
  CoTaskMemFree(p);
  return w;
}
Wide folder() {
#ifdef DEBUG
  wchar_t t[MAX_PATH];
  if (GetEnvironmentVariableW(L"SHLORP_TEST", t, MAX_PATH)) return t;
#endif
  static Wide f = known(FOLDERID_RoamingAppData) + L"\\Shlorp";
  CreateDirectoryW(f.c_str(), nullptr);
  return f;
}
bool writeFile(const Wide &path, const Bytes &b, bool flush) {
  Wide next = path + L".new";
  HANDLE h = CreateFileW(next.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  DWORD n = 0;
  bool ok = WriteFile(h, b.data(), DWORD(b.size()), &n, nullptr) && n == b.size() &&
            (!flush || FlushFileBuffers(h));
  DWORD why = ok ? 0 : GetLastError();
  CloseHandle(h);
  if (ok) {
    if (MoveFileExW(next.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) return true;
    why = GetLastError();
  }
  DeleteFileW(next.c_str());  // no half of it stays
  SetLastError(why);          // for who asks why
  return false;
}
std::optional<Bytes> readFile(const Wide &path, size_t most) {
  HANDLE h = CreateFileW(path.c_str(), GENERIC_READ,
                         FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                         OPEN_EXISTING, 0, nullptr);
  if (h == INVALID_HANDLE_VALUE) return {};
  LARGE_INTEGER s{};
  GetFileSizeEx(h, &s);
  std::optional<Bytes> out;
  if (uint64_t(s.QuadPart) <= most) {
    Bytes b(size_t(s.QuadPart), 0);
    DWORD n = 0;
    if (ReadFile(h, b.data(), DWORD(b.size()), &n, nullptr) && n == b.size()) out = std::move(b);
  }
  CloseHandle(h);
  return out;
}

void each(const Wide &folder, const std::function<void(const WIN32_FIND_DATAW &)> &act) {
  WIN32_FIND_DATAW f;
  HANDLE h = FindFirstFileW((folder + L"*").c_str(), &f);
  if (h == INVALID_HANDLE_VALUE) return;
  do
    if (lstrcmpW(f.cFileName, L".") && lstrcmpW(f.cFileName, L"..")) act(f);
  while (FindNextFileW(h, &f));
  FindClose(h);
}
void wipe(const Wide &folder) {
  each(folder, [&](auto &f) { DeleteFileW((folder + f.cFileName).c_str()); });
  RemoveDirectoryW(folder.c_str());
}

// ---- given to core.h
void watch(Sock s) {
  WSAAsyncSelect(s, window, WM_NET, FD_READ | FD_WRITE | FD_ACCEPT | FD_CONNECT | FD_CLOSE);
}
void unwatch(Sock s) {
  WSAAsyncSelect(s, window, 0, 0);
}
bool containsText(const Bytes &text, const Bytes &words) {
  Wide t = wide(text), w = wide(words);
  return FindNLSStringEx(LOCALE_NAME_USER_DEFAULT, FIND_FROMSTART | LINGUISTIC_IGNORECASE,
                         t.c_str(), int(t.size()), w.c_str(), int(w.size()), nullptr, nullptr,
                         nullptr, 0) >= 0;
}
std::shared_ptr<Blob> keep(Bytes b) {
  auto o = std::make_shared<Blob>();
  o->size = b.size();
  if (b.size() > 256 << 10) {
    // Windows deletes this file by itself when we let go of it, also after a crash
    wchar_t dir[MAX_PATH], file[MAX_PATH];
    GetTempPathW(MAX_PATH, dir);
    GetTempFileNameW(dir, L"shl", 0, file);
    HANDLE h = CreateFileW(file, GENERIC_READ | GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    DWORD n = 0;
    if (h != INVALID_HANDLE_VALUE && WriteFile(h, b.data(), DWORD(b.size()), &n, nullptr) &&
        n == b.size())
      if (HANDLE m = CreateFileMappingW(h, nullptr, PAGE_READONLY, 0, 0, nullptr)) {
        void *v = MapViewOfFile(m, FILE_MAP_READ, 0, 0, 0);
        CloseHandle(m);
        if (v) {
          o->data = (const char *)v;
          o->free = [v, h] {
            UnmapViewOfFile(v);
            CloseHandle(h);
          };
          return o;
        }
      }
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
  }
  auto *own = new Bytes(std::move(b));
  o->data = own->data();
  o->free = [own] { delete own; };
  return o;
}

// ---- who this computer is. The file only opens for this Windows user.
static Wide devicesFile() {
  return folder() + L"\\devices.dat";
}
void save(const Circle &c) {
  Bytes b = c.save();
  DATA_BLOB in{DWORD(b.size()), (BYTE *)b.data()}, out{};
  if (CryptProtectData(&in, L"Shlorp", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN,
                       &out)) {
    writeFile(devicesFile(), Bytes((char *)out.pbData, out.cbData));
    LocalFree(out.pbData);
  }
}

// ---- the history
static Wide historyFolder() {
  return folder() + L"\\history\\";
}
std::vector<Bytes> kept() {
  std::vector<Bytes> all;
  each(historyFolder(), [&](auto &f) { all.push_back(narrow(f.cFileName)); });
  return all;
}
std::optional<Bytes> readKept(const Bytes &name) {
  return readFile(historyFolder() + wide(name), maxClip + 1024);
}
bool writeKept(const Bytes &name, const Bytes &b) {
  CreateDirectoryW(historyFolder().c_str(), nullptr);
  return writeFile(historyFolder() + wide(name), b);
}
void removeKept(const Bytes &name) {
  DeleteFileW((historyFolder() + wide(name)).c_str());
}

void openLink(const Bytes &to) {
  ShellExecuteW(nullptr, L"open", wide(to).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}
void showFiles(const std::vector<Bytes> &paths) {
  auto find = [](Bytes path) {
    Wide w = wide(path);
    for (auto &c : w)
      if (c == L'/') c = L'\\';
    return ILCreateFromPathW(w.c_str());
  };
  std::vector<PIDLIST_ABSOLUTE> all;
  for (auto &path : paths)
    if (auto one = find(path)) all.push_back(one);
  if (auto folder = find(paths[0].substr(0, paths[0].rfind('/')))) {
    SHOpenFolderAndSelectItems(folder, UINT(all.size()), (PCUITEMID_CHILD_ARRAY)all.data(), 0);
    ILFree(folder);
  }
  for (auto one : all)
    ILFree(one);
}
Bytes downloads() {
  Wide w = known(FOLDERID_Downloads);
#ifdef DEBUG
  if (GetEnvironmentVariableW(L"SHLORP_TEST", nullptr, 0)) w = folder() + L"\\Downloads";
#endif
  Bytes path = narrow(w.c_str());
  std::replace(path.begin(), path.end(), '\\', '/');
  return path;
}
Circle load() {
  if (auto b = readFile(devicesFile())) {
    DATA_BLOB in{DWORD(b->size()), (BYTE *)b->data()}, out{};
    if (CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN,
                           &out)) {
      auto c = Circle::load(Bytes((char *)out.pbData, out.cbData));
      LocalFree(out.pbData);
      if (c) return *c;
    }
    MoveFileExW(devicesFile().c_str(), (devicesFile() + L".broken").c_str(),
                MOVEFILE_REPLACE_EXISTING);
  }
  Circle c;
  save(c);
  return c;
}
void forgetEverything() {
  DeleteFileW(devicesFile().c_str());
  wipe(historyFolder());
  RemoveDirectoryW(folder().c_str());
}
