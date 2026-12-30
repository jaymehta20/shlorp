// What the Windows files share.
#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "core.h"
#include <windows.h>
#include <shtypes.h>
#include <wincodec.h>
#include <wrl/client.h>
template <class T>
using Com = Microsoft::WRL::ComPtr<T>;
using Wide = std::wstring;

Wide wide(const Bytes &);
Bytes narrow(const wchar_t *, int n = -1);
extern HWND window;
void post(Do);                         // runs on the main thread, from any thread
void background(std::function<Do()>);  // elsewhere; what it returns runs on the main thread
Bytes resource(int id);
Wide known(REFKNOWNFOLDERID);  // one of the folders of Windows
Wide folder();                 // where this app keeps its things
bool writeFile(const Wide &path, const Bytes &);
std::optional<Bytes> readFile(const Wide &path, size_t most = maxClip);
void save(const Circle &);  // who this computer is, and its devices: only for this Windows user
Circle load();
void forgetEverything();

// pictures.cpp
struct Pic {
  int w = 0, h = 0;
  std::vector<uint32_t> px;  // premultiplied BGRA
};
Pic decode(const char *data, size_t size, int square = 0);  // square: only the middle, that big
Bytes encodePng(const Bytes &anyImage);                     // empty when Windows cannot read it
Bytes encodePng(const Pic &);
Bytes asDib(const Bytes &image);  // what a paste of CF_DIB wants

// board.cpp
struct Board {
  std::function<void(bool image, Bytes, Bytes name)> copied;  // only a file has a name
  Do tooBig;
  void start();
  void changed();  // WM_CLIPBOARDUPDATE
  bool put(const Clip &);
  void render(UINT format);  // WM_RENDERFORMAT: another app wants it as this
  void renderAll();
  void read(int tries = 5);
  void tidy(const std::vector<Clip> &kept);

 private:
  Clip held;
  int turn = 0;
  int64_t lastAt = 0;
  Bytes lastSum;
  void got(bool image, Bytes, Bytes name = "");
  std::map<Bytes, Wide> files;  // the ones that were pasted: a file needs a place and its name
  Wide place(const Clip &);
};

// net.cpp
void browse(std::function<void(std::map<Bytes, Found>)>);  // again: looks from the beginning
void announce(const Bytes &name, uint16_t port, const Bytes &id);
void goodbye();
std::optional<Bytes> download(const Wide &url, size_t most);  // blocks: only in background()
