// The Windows clipboard. Windows says when something was copied, so nothing here ever polls.
#include "win.h"
#include <shellapi.h>
static UINT png() {
  static UINT f = RegisterClipboardFormatW(L"PNG");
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

void Board::start() {
  AddClipboardFormatListener(window);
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

  if (IsClipboardFormatAvailable(CF_HDROP)) {  // a file: send it if it is a picture
    auto drop = (HDROP)GetClipboardData(CF_HDROP);
    wchar_t path[1024];
    if (!drop || DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0) != 1 ||
        !DragQueryFileW(drop, 0, path, 1024))
      return;
    Wide p = path, ext = p.substr(std::min(p.size(), p.rfind(L'.')));
    for (auto e : {L".png", L".jpg", L".jpeg", L".heic", L".webp"})
      if (!lstrcmpiW(ext.c_str(), e)) {
        WIN32_FILE_ATTRIBUTE_DATA a{};
        if (!GetFileAttributesExW(path, GetFileExInfoStandard, &a)) return;
        if (a.nFileSizeHigh || a.nFileSizeLow > maxClip) return tooBig();
        return background([this, p]() -> Do {
          auto b = readFile(p);
          return [this, b] {
            if (b && !b->empty()) got(true, *b);
          };
        });
      }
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
      tooBig();
    else if (!out.empty())
      got(false, std::move(out));
  } else if (IsClipboardFormatAvailable(png())) {
    Bytes b = data(png());
    if (b.size() > maxClip)
      tooBig();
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
          tooBig();
        else if (!p.empty())
          got(true, p);
      };
    });
  }
}
void Board::got(bool image, Bytes b) {
  Bytes sum = sha256(b);
  int64_t now = steadyMs();
  if (sum == lastSum && now - lastAt < 1000)
    return;  // Excel and others announce one copy several times
  lastSum = sum;
  lastAt = now;
  copied(image, std::move(b));
}
bool Board::put(const Clip &c) {
  if (!openBoard()) return false;
  EmptyClipboard();
  held = c;
  turn++;
  if (c.image)
    for (UINT f : {png(), UINT(CF_DIB)})
      SetClipboardData(f, nullptr);  // made when somebody pastes it
  else
    render(CF_UNICODETEXT);
  CloseClipboard();
  return true;
}
void Board::render(UINT format) {
  if (!held.body) return;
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
    if (GetClipboardOwner() == window && held.image) {
      render(png());
      render(CF_DIB);
    }
    CloseClipboard();
  }
}
