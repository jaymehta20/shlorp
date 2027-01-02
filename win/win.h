// What the Windows files share.
#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "app.h"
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
Wide known(REFKNOWNFOLDERID);  // one of the folders of Windows
Wide folder();                 // where this app keeps its things
bool writeFile(const Wide &path, const Bytes &, bool flush = true);
std::optional<Bytes> readFile(const Wide &path, size_t most = maxClip);
/// Folders end with a backslash here.
void each(const Wide &folder, const std::function<void(const WIN32_FIND_DATAW &)> &);
void wipe(const Wide &folder);  // the files in it, and then the folder
void forgetEverything();
void markAsDownload(const Wide &path);

// pictures.cpp
Bytes encodePng(const Bytes &anyImage);  // empty when Windows cannot read it
Bytes encodePng(const Pic &);
Bytes asDib(const Bytes &image);  // what a paste of CF_DIB wants
bool readable(const char *data, size_t size);

// draw.cpp
SIZE drawn(const Canvas &);  // in pixels
void put(const Canvas &, HWND, POINT at, float opacity);

// shape.cpp
RECT trayPlace();  // where our icon is; empty when Windows hides it
void tray(DWORD what);
void keepFocus();  // when the window hides, the keyboard stays where it is by then

// input.cpp
bool input(UINT message, WPARAM, LPARAM);

// voice.cpp
LRESULT describeWindow(WPARAM, LPARAM);  // WM_GETOBJECT

// install.cpp: one file that installs itself
bool isInstalled();  // this is the one in its own folder
bool moveIn();       // this one was downloaded and opened: install it, or update what is there
void tidyAfterUpdate();
void quitOther();  // and wait until it is gone
int uninstall();

// Messages our window sends to itself, or to the Shlorp that is already running.
constexpr UINT WM_DO = WM_APP + 1;     // something to run on the main thread
constexpr UINT WM_TRAY = WM_APP + 2;   // the icon next to the clock was used
constexpr UINT WM_NET = WM_APP + 3;    // a connection has something to say
constexpr UINT WM_OPEN = WM_APP + 4;   // show the list
constexpr UINT WM_LEAVE = WM_APP + 5;  // quit
