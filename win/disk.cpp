// Files and folders on Windows.
#include "win.h"
#include "../pc/disk.h"

/// With this in front a path can be longer than 260 letters.
static Wide real(const Bytes &path) {
  Wide w = wide(path);
  for (auto &c : w)
    if (c == L'/') c = L'\\';
  return w.starts_with(L"\\\\") ? L"\\\\?\\UNC" + w.substr(1) : L"\\\\?\\" + w;
}
[[noreturn]] static void trouble(const char *what) {
  DWORD e = GetLastError();
  throw NoDisk(what, e == ERROR_DISK_FULL || e == ERROR_HANDLE_DISK_FULL);
}
static constexpr uint64_t epoch = 116'444'736'000'000'000;  // 1970, in the time of Windows
static int64_t since1970(FILETIME t) {
  return (int64_t(uint64_t(t.dwHighDateTime) << 32 | t.dwLowDateTime) - int64_t(epoch)) / 10'000;
}

DiskFile::DiskFile(const Bytes &path, bool writes) : path(path) {
  HANDLE h = CreateFileW(real(path).c_str(), writes ? GENERIC_WRITE : GENERIC_READ,
                         FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                         writes ? OPEN_ALWAYS : OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) trouble("open");
  file = intptr_t(h);
}
DiskFile::~DiskFile() {
  CloseHandle(HANDLE(file));
}
static OVERLAPPED place(uint64_t at) {
  OVERLAPPED o{};
  o.Offset = DWORD(at);
  o.OffsetHigh = DWORD(at >> 32);
  return o;
}
void DiskFile::read(uint64_t at, char *to, size_t n) {
  while (n) {
    auto o = place(at);
    DWORD got = 0;
    if (!ReadFile(HANDLE(file), to, DWORD(n), &got, &o) || !got) throw Bad("changed");
    at += got;
    to += got;
    n -= got;
  }
}
void DiskFile::write(uint64_t at, const char *from, size_t n) {
  while (n) {
    auto o = place(at);
    DWORD put = 0;
    if (!WriteFile(HANDLE(file), from, DWORD(n), &put, &o) || !put) trouble("write");
    at += put;
    from += put;
    n -= put;
  }
}
Info DiskFile::info() const {
  BY_HANDLE_FILE_INFORMATION i;
  if (!GetFileInformationByHandle(HANDLE(file), &i)) trouble("info");
  return {false, uint64_t(i.nFileSizeHigh) << 32 | i.nFileSizeLow, since1970(i.ftLastWriteTime)};
}
void DiskFile::finish(int64_t changed) {
  markAsDownload(real(path));  // first: it also counts as a change
  if (changed <= 0) return;
  uint64_t t = uint64_t(changed) * 10'000 + epoch;
  FILETIME at{DWORD(t), DWORD(t >> 32)};
  SetFileTime(HANDLE(file), nullptr, nullptr, &at);
}

std::optional<Info> infoOf(const Bytes &path) {
  WIN32_FILE_ATTRIBUTE_DATA a;
  if (!GetFileAttributesExW(real(path).c_str(), GetFileExInfoStandard, &a)) return {};
  if (a.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) {  // a file of OneDrive can be one too
    WIN32_FIND_DATAW f;
    HANDLE h = FindFirstFileW(real(path).c_str(), &f);
    if (h == INVALID_HANDLE_VALUE) return {};
    FindClose(h);
    if (IsReparseTagNameSurrogate(f.dwReserved0)) return {};
  }
  if (a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
    return Info{true, 0, since1970(a.ftLastWriteTime)};
  return Info{false, uint64_t(a.nFileSizeHigh) << 32 | a.nFileSizeLow,
              since1970(a.ftLastWriteTime)};
}
std::vector<Bytes> namesIn(const Bytes &folder) {
  std::vector<Bytes> all;
  each(real(folder) + L"\\", [&](auto &f) { all.push_back(narrow(f.cFileName)); });
  return all;
}
void makeFolder(const Bytes &path) {
  for (size_t at = 2; at != Bytes::npos;) {  // after C:
    at = path.find('/', at + 1);
    if (!CreateDirectoryW(real(path.substr(0, at)).c_str(), nullptr) && at == Bytes::npos &&
        GetLastError() != ERROR_ALREADY_EXISTS)
      trouble("folder");
  }
  size_t name = path.rfind('/') + 1;
  if (path[name] == '.') SetFileAttributesW(real(path).c_str(), FILE_ATTRIBUTE_HIDDEN);
}
bool moveTo(const Bytes &from, const Bytes &to) {
  Wide a = real(from);
  SetFileAttributesW(a.c_str(), GetFileAttributesW(a.c_str()) & ~DWORD(FILE_ATTRIBUTE_HIDDEN));
  if (MoveFileExW(a.c_str(), real(to).c_str(), 0)) return true;
  DWORD e = GetLastError();
  if (e == ERROR_ALREADY_EXISTS || e == ERROR_FILE_EXISTS) return false;
  trouble("name");
}
void removeAll(const Bytes &path) {
  auto info = infoOf(path);
  if (!info || !info->isFolder) return void(DeleteFileW(real(path).c_str()));
  for (auto &name : namesIn(path))
    removeAll(path + "/" + name);
  RemoveDirectoryW(real(path).c_str());
}
uint64_t roomIn(const Bytes &folder) {
  ULARGE_INTEGER room;
  return GetDiskFreeSpaceExW(real(folder).c_str(), &room, nullptr, nullptr) ? room.QuadPart
                                                                            : UINT64_MAX;
}
/// Windows means a device by these.
Bytes sameName(Bytes s) {
  Wide w = wide(s);
  CharUpperBuffW(w.data(), DWORD(w.size()));
  return narrow(w.c_str(), int(w.size()));
}
Bytes allowed(const Bytes &name) {
  Wide all = wide(name), stem = all.substr(0, all.find(L'.')), three = stem.substr(0, 3);
  auto is = [&](const Wide &s, const wchar_t *what) { return !lstrcmpiW(s.c_str(), what); };
  bool isDevice =
      is(stem, L"CON") || is(stem, L"PRN") || is(stem, L"AUX") || is(stem, L"NUL") ||
      (stem.size() == 4 && iswdigit(stem[3]) && (is(three, L"COM") || is(three, L"LPT")));
  return (isDevice ? "_" : "") + name;
}
/// The same care as with a download, when somebody opens a program.
void markAsDownload(const Wide &path) {
  HANDLE h = CreateFileW((path + L":Zone.Identifier").c_str(), GENERIC_WRITE, 0, nullptr,
                         CREATE_ALWAYS, 0, nullptr);
  if (h == INVALID_HANDLE_VALUE) return;
  static const char zone[] = "[ZoneTransfer]\r\nZoneId=3\r\n";
  DWORD n;
  WriteFile(h, zone, sizeof zone - 1, &n, nullptr);
  CloseHandle(h);
}
