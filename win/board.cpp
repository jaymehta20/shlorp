// The Windows clipboard. Windows says when something was copied, so nothing here ever polls.
#include "win.h"
#include <shellapi.h>
#include <shlobj.h>
static UINT png() {
  static UINT f = RegisterClipboardFormatW(L"PNG");
  return f;
}
static UINT effect() {
  static UINT f = RegisterClipboardFormatW(CFSTR_PREFERREDDROPEFFECT);
  return f;
}
static Bytes data(UINT format) {
  HANDLE h = GetClipboardData(format);
  if (!h) return "";
  auto *p = (const char *)GlobalLock(h);
  Bytes b;
  if (p) {
    b.assign(p, GlobalSize(h));
    GlobalUnlock(h);
  }
  return b;
}
static void give(UINT format, const Bytes &b) {
  HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, b.size());
  if (!h) return;
  memcpy(GlobalLock(h), b.data(), b.size());
  GlobalUnlock(h);
  if (!SetClipboardData(format, h)) GlobalFree(h);
}
static bool openBoard() {
  for (int i = 0; i < 10; i++) {
    if (OpenClipboard(window)) return true;
    Sleep(5);
  }
  return false;
}  // another app may be busy with it

// ---- a file can only be pasted from a place, under its own name
static Wide filesFolder() {
  wchar_t dir[MAX_PATH];
  GetTempPathW(MAX_PATH, dir);
  return Wide(dir) + L"Shlorp\\";
}
static void each(const Wide &folder, const std::function<void(const WIN32_FIND_DATAW &)> &act) {
  WIN32_FIND_DATAW f;
  HANDLE h = FindFirstFileW((folder + L"*").c_str(), &f);
  if (h == INVALID_HANDLE_VALUE) return;
  do
    if (lstrcmpW(f.cFileName, L".") && lstrcmpW(f.cFileName, L"..")) act(f);
  while (FindNextFileW(h, &f));
  FindClose(h);
}
static void wipe(const Wide &own) {
  each(own, [&](auto &f) { DeleteFileW((own + f.cFileName).c_str()); });
  RemoveDirectoryW(own.c_str());
}
Wide Board::place(const Clip &c) {
  if (auto i = files.find(c.id);
      i != files.end() && GetFileAttributesW(i->second.c_str()) != INVALID_FILE_ATTRIBUTES)
    return i->second;
  // a short one: a whole path has to fit in 260 letters
  Wide own = filesFolder() + wide(hex(c.id.substr(0, 4))) + L"\\", name = wide(c.name);
  CreateDirectoryW(filesFolder().c_str(), nullptr);
  CreateDirectoryW(own.c_str(), nullptr);
  Wide stem = name.substr(0, name.find(L'.')), three = stem.substr(0, 3);
  auto is = [&](const Wide &s, const wchar_t *what) { return !lstrcmpiW(s.c_str(), what); };
  if (is(stem, L"CON") || is(stem, L"PRN") || is(stem, L"AUX") || is(stem, L"NUL") ||
      (stem.size() == 4 && iswdigit(stem[3]) && (is(three, L"COM") || is(three, L"LPT"))))
    name = L"_" + name;  // Windows means a device by these
  Wide path = own + name;
  if (!writeFile(path, c.text())) return L"";
  if (!c.from.empty()) {  // the same care as with a download, when somebody opens a program
    HANDLE h = CreateFileW((path + L":Zone.Identifier").c_str(), GENERIC_WRITE, 0, nullptr,
                           CREATE_ALWAYS, 0, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
      static const char zone[] = "[ZoneTransfer]\r\nZoneId=3\r\n";
      DWORD n;
      WriteFile(h, zone, sizeof zone - 1, &n, nullptr);
      CloseHandle(h);
    }
  }
  return files[c.id] = path;
}
/// Only files that can still be pasted keep their place.
void Board::tidy(const std::vector<Clip> &kept) {
  bool ours = GetClipboardOwner() == window;
  std::erase_if(files, [&](auto &f) {
    if (ours && f.first == held.id) return false;
    for (auto &c : kept)
      if (c.id == f.first) return false;
    wipe(f.second.substr(0, f.second.rfind(L'\\') + 1));
    return true;
  });
}

void Board::start() {
  AddClipboardFormatListener(window);
  // what the last run left behind could still be pasted for a day
  FILETIME now;
  GetSystemTimeAsFileTime(&now);
  auto days = [](FILETIME t) {
    return (uint64_t(t.dwHighDateTime) << 32 | t.dwLowDateTime) / 864'000'000'000;
  };
  each(filesFolder(), [&](auto &f) {
    if (days(f.ftCreationTime) + 1 < days(now)) wipe(filesFolder() + f.cFileName + L"\\");
  });
}
/// Apps write their formats one by one and tell us each time: wait until it is quiet.
void Board::changed() {
  if (GetClipboardOwner() == window) return;
  int mine = ++turn;
  after(40, [this, mine] {
    if (mine == turn) read();
  });
}
void Board::read(int tries) {
  int mine = ++turn;
  if (GetClipboardOwner() == window) return;
  if (!openBoard()) {
    if (tries)
      after(100, [this, mine, tries] {
        if (mine == turn) read(tries - 1);
      });
    return;
  }
  struct Shut {
    ~Shut() { CloseClipboard(); }
  } shut;
  tooBig("");
  // password managers mark what nobody else should keep
  static const UINT secret[] = {RegisterClipboardFormatW(
                                    L"ExcludeClipboardContentFromMonitorProcessing"),
                                RegisterClipboardFormatW(L"Clipboard Viewer Ignore")},
                    allowed[] = {RegisterClipboardFormatW(L"CanIncludeInClipboardHistory"),
                                 RegisterClipboardFormatW(L"CanUploadToCloudClipboard")};
  for (UINT f : secret)
    if (IsClipboardFormatAvailable(f)) return;
  for (UINT f : allowed) {
    Bytes b = data(f);
    if (b.size() >= 4 && !*(const DWORD *)b.data()) return;
  }

  if (IsClipboardFormatAvailable(CF_HDROP)) {  // one file: folders and several at once stay here
    Bytes how = data(effect());
    if (how.size() >= 4 && *(const DWORD *)how.data() == DROPEFFECT_MOVE) return;  // it was cut
    auto drop = (HDROP)GetClipboardData(CF_HDROP);
    wchar_t path[1024];
    if (!drop || DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0) != 1 ||
        !DragQueryFileW(drop, 0, path, 1024))
      return;
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if (!GetFileAttributesExW(path, GetFileExInfoStandard, &a)) return;
    if (a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) return;
    Wide p = path, ext = p.substr(std::min(p.size(), p.rfind(L'.')));
    Bytes title = narrow(p.substr(p.find_last_of(L"\\/") + 1).c_str());
    if (a.nFileSizeHigh || a.nFileSizeLow > maxClip) return tooBig(title);
    bool picture = false;
    for (auto e : {L".png", L".jpg", L".jpeg", L".heic", L".webp"})
      picture |= !lstrcmpiW(ext.c_str(), e);
    background([this, p, picture, title]() -> Do {
      auto b = readFile(p);
      Bytes name = picture ? "" : title;
      return [this, b, picture, name] {
        if (b && !b->empty()) got(picture, *b, name);
      };
    });
  } else if (IsClipboardFormatAvailable(CF_UNICODETEXT)) {
    Bytes b = data(CF_UNICODETEXT);
    auto *w = (const wchar_t *)b.data();
    size_t n = 0, most = b.size() / 2;
    while (n < most && w[n])
      n++;
    Bytes text = narrow(w, int(n)), out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size(); i++)
      if (text[i] != '\r' || i + 1 == text.size() || text[i + 1] != '\n')
        out += text[i];  // everyone else ends lines with one character
    if (out.size() > maxClip)
      tooBig("Text");
    else if (!out.empty())
      got(false, std::move(out));
  } else if (IsClipboardFormatAvailable(png())) {
    Bytes b = data(png());
    if (b.size() > maxClip)
      tooBig("Photo");
    else if (!b.empty())
      got(true, std::move(b));
  } else if (IsClipboardFormatAvailable(CF_DIB)) {
    Bytes b = data(CF_DIB);
    if (b.size() < sizeof(BITMAPINFOHEADER)) return;
    auto *h = (const BITMAPINFOHEADER *)b.data();
    BITMAPFILEHEADER f{};
    f.bfType = 0x4D42;
    f.bfSize = DWORD(sizeof f + b.size());
    f.bfOffBits = DWORD(sizeof f + h->biSize +
                        (h->biSize == 40 && h->biCompression == BI_BITFIELDS ? 12 : 0) +
                        (h->biClrUsed         ? h->biClrUsed
                         : h->biBitCount <= 8 ? 1u << h->biBitCount
                                              : 0) *
                            4);
    background([this, bmp = Bytes((char *)&f, sizeof f) + b]() -> Do {
      Bytes p = encodePng(bmp);
      return [this, p] {
        if (p.size() > maxClip)
          tooBig("Photo");
        else if (!p.empty())
          got(true, p);
      };
    });
  }
}
void Board::got(bool image, Bytes b, Bytes name) {
  Bytes sum = sha256(b + name);
  int64_t now = steadyMs();
  if (sum == lastSum && now - lastAt < 1000)
    return;  // Excel and others announce one copy several times
  lastSum = sum;
  lastAt = now;
  copied(image, std::move(b), std::move(name));
}
bool Board::put(const Clip &c) {
  if (!openBoard()) return false;
  EmptyClipboard();
  held = c;
  turn++;
  tooBig("");
  if (c.image)
    for (UINT f : {png(), UINT(CF_DIB)})
      SetClipboardData(f, nullptr);  // made when somebody pastes it
  else if (!c.name.empty()) {
    SetClipboardData(CF_HDROP, nullptr);
    DWORD copy = DROPEFFECT_COPY | DROPEFFECT_LINK;
    give(effect(), Bytes((const char *)&copy, sizeof copy));
  } else {
    render(CF_UNICODETEXT);
    if (c.look == Look::secret)  // the history of Windows leaves it alone
      give(RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing"), Bytes(4, 0));
  }
  CloseClipboard();
  return true;
}
void Board::render(UINT format) {
  if (!held.body) return;
  if (format == CF_HDROP) {
    Wide path = place(held);
    if (path.empty()) return;
    DROPFILES head{sizeof(DROPFILES), {}, FALSE, TRUE};
    path += Wide(2, L'\0');  // the end of the name, and of the list
    return give(format, Bytes((const char *)&head, sizeof head) +
                            Bytes((const char *)path.data(), path.size() * 2));
  }
  Bytes b = held.text();
  if (format == CF_UNICODETEXT) {
    Bytes o;
    o.reserve(b.size() + 16);
    for (size_t i = 0; i < b.size(); i++) {
      if (b[i] == '\n' && (!i || b[i - 1] != '\r')) o += '\r';
      o += b[i];
    }
    Wide w = wide(o);
    give(format, Bytes((const char *)w.c_str(), (w.size() + 1) * 2));
  } else if (format == png())
    give(format, b.starts_with("\x89PNG") ? b : encodePng(b));
  else if (format == CF_DIB)
    give(format, asDib(b));
}
void Board::renderAll() {
  if (openBoard()) {
    if (GetClipboardOwner() == window) {
      if (held.image) {
        render(png());
        render(CF_DIB);
      } else if (!held.name.empty())
        render(CF_HDROP);
    }
    CloseClipboard();
  }
}
