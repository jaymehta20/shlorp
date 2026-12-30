// The app itself: one window, what it knows and what it shows.
#pragma once
#include "draw.h"
#include "update.h"
#include "version.h"

inline constexpr bool isAlpha =
    std::string_view(SHLORP_VERSION).find("alpha") != std::string_view::npos;

// Messages our window sends to itself, or to the Shlorp that is already running.
constexpr UINT WM_DO = WM_APP + 1;     // something to run on the main thread
constexpr UINT WM_TRAY = WM_APP + 2;   // the icon next to the clock was used
constexpr UINT WM_NET = WM_APP + 3;    // a connection has something to say
constexpr UINT WM_OPEN = WM_APP + 4;   // show the list
constexpr UINT WM_LEAVE = WM_APP + 5;  // quit

enum class Face { idle, news, list, looking, code };

struct News {
  int id = 0;
  Bytes title, detail, clip;
};

/// A place that can be clicked. `row` is its place in the list, for the ones in the list.
struct Hit {
  Box box;
  Do act;
  int row = -1;
};

struct App {
  App(Circle, Bytes name);

  Bytes name;
  Link link;
  Board board;
  History history;
  std::optional<Update> update;  // fetched, checked and ready

  // app.cpp: copies
  std::vector<Clip> rows;
  Bytes query, selected;
  int at() const;  // the selected row, or -1
  void add(const Clip &);
  void clear();
  void setQuery(Bytes);
  void copySelected(bool byKeyboard = false);
  void sendTo(const Clip &, std::vector<Bytes> devices);

  // app.cpp: what is open
  Face face = Face::idle;
  int64_t lostFocus = 0;
  void openUp(bool tray, bool animated = true);
  void close(bool animated = true);
  void toggle();
  void trayClicked();
  void addDevice();
  void refreshFace(bool animated = true);
  void browseAgain();
  void tell(Bytes title, Bytes detail, Bytes clip = "");
  void checkForUpdate(bool asked = false);

  // shape.cpp: how big it is right now, and where
  Canvas canvas;
  HWND before = nullptr;  // the window you were in, which gets the keyboard back
  bool dirty = false;     // must be drawn again
  bool moving = false;
  void frame();

  // input.cpp
  std::vector<Hit> hits;
  int pressed = -1, over = -1;
  float scroll = 0;
  bool inMenu = false;
  int hitAt(LPARAM) const;
  void mouseMoved(LPARAM);
  void mouseUp(LPARAM);
  bool key(WPARAM);
  void typed(wchar_t);

  // menu.cpp
  void menu();
  void rowMenu(LPARAM);

  // install.cpp
  void install();
  bool swap();

  float listHeight() const;  // as tall as what is in it, up to seven copies

 private:
  // app.cpp
  std::map<Bytes, Pic> thumbs;
  Bytes justCopied, justSent;
  std::optional<News> news;
  int newsCount = 0;
  bool open = false;
  Bytes updateFile;
  bool checking = false, askedForUpdate = false;
  int64_t checkedAt = 0;
  void arrived(const Clip &);
  void refresh(bool animated = true);
  void endNews(int id);
  void move(int by);
  void speakRow();

  // shape.cpp
  bool under = false;       // under the icon next to the clock, instead of at the top of the screen
  bool builtUnder = false;  // the same, for the shape that is on the screen now
  bool sameFace = false;    // only its height changes: no bounce
  float fromW = 150, fromH = 0, toW = 150, toH = 0;  // on its way from one size to the next
  int64_t began = 0, appeared = 0;
  HMONITOR monitor = nullptr;
  std::pair<float, float> sizeOf(Face);
  std::pair<float, float> now();
  void show(Face next, bool animated);
  void hide();
  void place();

  // view.cpp
  Pic dog, dogBlink;
  bool blink = false;
  int blinkTurn = 0;
  Box listBox() const;
  Bytes status() const;
  void paint(Box);
  void paintNews(Box);
  void paintList(Box);
  void paintRows(Box all, Box list);
  void paintLooking(Box);
  void paintCode(Box);
  void button(Box, const Bytes &title, bool main, Do act);
  void todo(Box, const Bytes &what, const Bytes &how, Do act);
  void husky(float x, float y, float size);
  void glyph(const Clip &, float x, float y);
  bool isPressed(const Box &) const;
  void startBlinking();

  // input.cpp
  POINT mouse{-1, -1};
  Wide halfLetter;  // the first half of an emoji, until the second one comes
  int popUp(HMENU);
};
extern App *app;

constexpr float rowHeight = 44;
bool wantsNoMotion();  // someone turned animations off in Windows

// shape.cpp
RECT trayPlace();  // where our icon is; empty when Windows hides it
void tray(DWORD what);

// voice.cpp: for people who listen instead of look
void speak(const Bytes &);
LRESULT describeWindow(WPARAM, LPARAM);  // WM_GETOBJECT

// install.cpp: one file that installs itself
bool isInstalled();  // this is the one in its own folder
bool moveIn();       // this one was downloaded and opened: install it, or update what is there
void tidyAfterUpdate();
void quitOther();  // and wait until it is gone
int uninstall();
bool opensAtLogin();
void setOpensAtLogin(bool);

#ifdef DEBUG
void remoteControl();  // test/remote.cpp
#endif
