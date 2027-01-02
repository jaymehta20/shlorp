// The Windows clipboard. Windows says when something was copied, so nothing here ever polls.
#include "win.h"
#include "../pc/disk.h"
#include <algorithm>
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
static UINT jfif() {
  static UINT f = RegisterClipboardFormatW(L"JFIF");
  return f;
}
static bool isJpeg(const Blob &b) {
  return std::string_view(b.data, b.size).starts_with("\xFF\xD8\xFF");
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
static void give(UINT format, std::string_view b) {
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
static bool isThere(const Wide &path) {
  return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}
Board::Paths Board::place(const Clip &c) {
  if (c.big) {
    Paths all;
    for (auto &path : c.big->paths) {
      all.push_back(wide(path));
      std::replace(all.back().begin(), all.back().end(), L'/', L'\\');
    }
    return all;
  }
  if (auto i = files.find(c.id);
      i != files.end() && std::all_of(i->second.begin(), i->second.end(), isThere))
    return i->second;
  // copied here: the files themselves, as long as they are what was read. Never into `files`: what
  // is there gets wiped
  if (c.from.empty() && c.source) {
    Paths all;
    auto parts = c.files();
    for (size_t n = 0; n < parts.size() && parts.size() == c.source->paths.size(); n++) {
      auto &path = c.source->paths[n];
      auto info = infoOf(path);
      if (!info || info->isFolder || info->size != parts[n].size || info->changed > c.date ||
          path.substr(path.rfind('/') + 1) != parts[n].name)
        break;
      all.push_back(wide(path));
      std::replace(all.back().begin(), all.back().end(), L'/', L'\\');
    }
    if (!all.empty() && all.size() == parts.size()) return all;
  }
  // a short one: a whole path has to fit in 260 letters
  Wide own = filesFolder() + wide(hex(c.id.substr(0, 4))) + L"\\";
  CreateDirectoryW(filesFolder().c_str(), nullptr);
  CreateDirectoryW(own.c_str(), nullptr);
  Paths all;
  for (auto &file : c.files()) {
    Wide path = own + wide(allowed(file.name));
    if (!writeFile(path, c.inside(file), false)) {
      DWORD why = GetLastError();
      wipe(own);
      if (why == ERROR_DISK_FULL || why == ERROR_HANDLE_DISK_FULL)  // later: an app waits for us
        after(0, [title = c.title] { app->tell(title, "Not enough room"); });
      return {};
    }
    all.push_back(path);
    if (!c.from.empty()) markAsDownload(path);
  }
  return files[c.id] = all;
}
/// Only files that can still be pasted keep their place.
void Board::tidy(const std::vector<Clip> &kept) {
  bool ours = GetClipboardOwner() == window;
  std::erase_if(files, [&](auto &f) {
    if (ours && f.first == held.id) return false;
    for (auto &c : kept)
      if (c.id == f.first) return false;
    wipe(f.second[0].substr(0, f.second[0].rfind(L'\\') + 1));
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
  readyPng = readyDib = nullptr;
  int mine = ++turn;
  after(40, [this, mine] {
    if (mine == turn) read();
  });
}
void Board::read(int tries) {
  int mine = ++turn;
  // an old copy that is read again would be newer than the one that arrives right now
  if (GetClipboardOwner() == window || GetClipboardSequenceNumber() == lastRead) return;
  if (!openBoard()) {
    if (tries)
      after(100, [this, mine, tries] {
        if (mine == turn) read(tries - 1);
      });
    return;
  }
  struct Shut {
    unsigned long &lastRead;
    ~Shut() {
      lastRead = GetClipboardSequenceNumber();  // only now: some apps make a copy when it is read
      CloseClipboard();
    }
  } shut{lastRead};
  tooBig("");
  int64_t date = wallMs();  // of this copy, however long the work on it takes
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

  if (IsClipboardFormatAvailable(CF_HDROP)) {
    readFiles(date);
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
      got(Clip(false, clean(out), "", "", date));
  } else if (IsClipboardFormatAvailable(png())) {
    Bytes b = data(png());
    if (b.size() > maxClip)
      tooBig("Photo");
    else if (!b.empty())
      got(Clip(true, std::move(b), "", "", date));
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
    background([this, bmp = Bytes((char *)&f, sizeof f) + b, date, mine = turn]() -> Do {
      Bytes p = encodePng(bmp);
      return [this, p, date, mine] {
        if (p.size() <= maxClip) {
          if (!p.empty()) got(Clip(true, p, "", "", date));
        } else if (mine == turn)
          tooBig("Photo");
      };
    });
  }
}
/// Up to 64 MB is kept in the history. What is bigger, and a folder, only as long as it is there.
void Board::readFiles(int64_t date) {
  Bytes how = data(effect());
  if (how.size() >= 4 && *(const DWORD *)how.data() == DROPEFFECT_MOVE) return;  // it was cut
  auto drop = (HDROP)GetClipboardData(CF_HDROP);
  UINT count = drop ? DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0) : 0;
  if (!count) return;
  std::vector<Wide> all;
  for (UINT i = 0; i < count; i++) {
    wchar_t path[1024];
    if (!DragQueryFileW(drop, i, path, 1024)) return;
    all.push_back(path);
  }
  // a slow network share must not hold up the app
  background([this, all, date, mine = turn]() -> Do {
    bool isBig = all.size() > maxFiles;
    std::vector<Bytes> names, paths;
    uint64_t size = 0;
    for (auto &p : all) {
      WIN32_FILE_ATTRIBUTE_DATA a{};
      if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &a)) return {};
      isBig |= (a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
      names.push_back(narrow(p.substr(p.find_last_of(L"\\/") + 1).c_str()));
      size += uint64_t(a.nFileSizeHigh) << 32 | a.nFileSizeLow;
      if (all.size() > 1) size += names.back().size() + 5;
      paths.push_back(narrow(p.c_str()));
      std::replace(paths.back().begin(), paths.back().end(), '\\', '/');
    }
    std::vector<File> files;
    size_t bytes = 0;
    for (size_t i = 0; !isBig && size <= maxClip && i < all.size(); i++) {
      auto b = readFile(all[i]);
      if (!b) break;
      bytes += b->size();
      files.push_back({names[i], std::move(*b)});
    }
    // too big, or held by another app: only offered
    if (files.size() < all.size()) return offer(paths, date, mine);
    if (!bytes) return {};
    Big source{fileName(files[0].name), bytes, uint16_t(files.size()), false, paths};
    if (files.size() > 1) {
      Clip c = Clip::several(Clip::pack(files), "", "", date);
      c.source = source;
      return [this, c] { got(c); };
    }
    Wide ext = all[0].substr(std::min(all[0].size(), all[0].rfind(L'.')));
    bool picture = false;
    for (auto e : {L".png", L".jpg", L".jpeg", L".heic", L".webp"})
      picture |= !lstrcmpiW(ext.c_str(), e);
    Clip c(picture, std::move(files[0].data), "", "", date, picture ? "" : files[0].name);
    c.source = source;
    return [this, c] { got(c); };
  });
}
/// Looks through the folders, so not on the main thread.
Do Board::offer(const std::vector<Bytes> &paths, int64_t date, int mine) {
  Bytes home = narrow(known(FOLDERID_Profile).c_str()) + "/";
  std::replace(home.begin(), home.end(), '\\', '/');
  for (auto &path : paths)  // nobody means everything there is
    if (home.starts_with(path + "/")) return {};
  return [this, paths, date, mine, big = Big::of(paths)] {
    if (big) return got(Clip::offer(*big, "", "", date));
    if (mine != turn) return;
    tooBig(paths.size() > 1 ? std::to_string(paths.size()) + " files"
                            : paths[0].substr(paths[0].rfind('/') + 1));
  };
}
void Board::got(const Clip &c) {
  // Remote Desktop and the like hand back what we have just put there
  if (!held.from.empty() && steadyMs() - putAt < 5000 && c.same(held)) return;
  Bytes sum = sha256({c.body->data, c.body->size}) + c.name + c.title;
  int64_t now = steadyMs();
  if (sum == lastSum && now - lastAt < 1000)
    return;  // Excel and others announce one copy several times
  lastSum = sum;
  lastAt = now;
  copied(c);
}
void Board::put(const Clip &c, std::function<void(bool)> there) {
  int mine = ++puts;
  if (c.image && !readable(c.body->data, c.body->size)) {
    there(false);
    after(0, [] { app->tell("Photo", "Windows cannot show this picture"); });  // after the caller
    return;
  }
  if (fill(c)) return there(true);
  if (c.from.empty()) return there(false);
  again(c, mine, GetClipboardSequenceNumber(), 15, std::move(there));
}
/// What came from another device gets there a little later, unless something newer did.
void Board::again(const Clip &c, int mine, unsigned long number, int tries,
                  std::function<void(bool)> there) {
  after(100, [this, c, mine, number, tries, there] {
    if (mine != puts || GetClipboardSequenceNumber() != number) return;
    // what we have not read yet was copied just now
    if (GetClipboardOwner() != window && number != lastRead) return;
    if (fill(c)) return there(true);
    if (tries > 1) return again(c, mine, number, tries - 1, there);
    there(false);
  });
}
bool Board::fill(const Clip &c) {
  if (!openBoard()) return false;
  EmptyClipboard();
  held = c;
  putAt = steadyMs();
  readyPng = readyDib = nullptr;
  turn++;
  tooBig("");
  if (c.image) {
    for (UINT f : {png(), UINT(CF_DIB)})
      SetClipboardData(f, nullptr);  // made when somebody pastes it
    if (isJpeg(*c.body)) SetClipboardData(jfif(), nullptr);
  } else if (c.look == Look::file) {
    SetClipboardData(CF_HDROP, nullptr);
    DWORD copy = DROPEFFECT_COPY | DROPEFFECT_LINK;
    give(effect(), Bytes((const char *)&copy, sizeof copy));
  } else {
    render(CF_UNICODETEXT);
    if (c.look == Look::secret)  // the history of Windows leaves it alone
      give(RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing"), Bytes(4, 0));
  }
  if (!c.from.empty())  // the cloud would bring it back as a new copy
    give(RegisterClipboardFormatW(L"CanUploadToCloudClipboard"), Bytes(4, 0));
  CloseClipboard();
  if (c.image) convert();
  return true;
}
/// A big photo takes a second: done before somebody pastes, and kept in files, not in memory.
void Board::convert() {
  background([this, id = held.id, body = held.body]() -> Do {
    Bytes b(body->data, body->size);
    auto made = [](Bytes b) { return b.empty() ? nullptr : keep(std::move(b)); };
    auto p = b.starts_with("\x89PNG") ? nullptr : made(encodePng(b));
    auto d = made(asDib(b));
    return [this, id, p, d] {
      if (id == held.id && GetClipboardOwner() == window) readyPng = p, readyDib = d;
    };
  });
}
void Board::render(UINT format) {
  if (!held.body) return;
  if (format == CF_HDROP) {
    Wide list;
    for (auto &path : place(held))
      list += path + L'\0';
    if (list.empty()) return;
    list += L'\0';
    DROPFILES head{sizeof(DROPFILES), {}, FALSE, TRUE};
    return give(format, Bytes((const char *)&head, sizeof head) +
                            Bytes((const char *)list.data(), list.size() * 2));
  }
  if (auto &made = format == png() ? readyPng : readyDib;
      made && (format == png() || format == CF_DIB))
    return give(format, {made->data, made->size});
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
  else if (format == jfif())
    give(format, b);
}
void Board::renderAll() {
  if (openBoard()) {
    if (GetClipboardOwner() == window) {
      if (held.image) {
        render(png());
        render(CF_DIB);
        if (isJpeg(*held.body)) render(jfif());
      } else if (held.look == Look::file)
        render(CF_HDROP);
    }
    CloseClipboard();
  }
}
