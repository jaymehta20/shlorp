// The app itself: one window, what it knows and what it shows. The same on Windows and Linux.
#pragma once
#include "board.h"  // the clipboard: each system has its own
#include "draw.h"
#include "update.h"
#include "number.h"  // the version, made by build.sh from ../VERSION
#include <string_view>

inline constexpr bool isAlpha =
    std::string_view(SHLORP_VERSION).find("alpha") != std::string_view::npos;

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

enum class Press { esc, up, down, pageUp, pageDown, enter, offer, back, backWord, clear, remove };

struct Item {   // in a menu
  Bytes title;  // empty: a line between two groups
  Do act;       // nothing: grey
  std::optional<bool> checked;
  std::vector<Item> inside;
};

void openLink(const Bytes &);  // given by the system: in the browser, or the mail app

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
  void remove(const Bytes &id);     // only from this list
  Bytes offer(const Clip &) const;  // what it is good for besides pasting: a word, or nothing
  void takeOffer(const Clip &);
  std::function<void(const Bytes &)> openLink = ::openLink;  // tests only look
  Bytes tooBig;           // the name of what is on the clipboard and too big to send
  int forgetAfter = 600;  // seconds, for secrets and login codes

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

  // update.cpp
  void checkForUpdate(bool asked = false);

  // shape.cpp: how big it is right now
  Canvas canvas;
  bool under = false;  // under the icon next to the clock, instead of at the top of the screen
  bool dirty = false;  // must be drawn again
  bool moving = false;
  void frame();

  // input.cpp
  std::vector<Hit> hits;
  int pressed = -1, over = -1;
  float scroll = 0;
  bool inMenu = false;
  int hitAt(float x, float y) const;  // in points
  void mouseMoved(float x, float y, bool really);
  void mouseLeft();
  void mouseDown(float x, float y);
  void mouseUp(float x, float y);
  bool key(Press);
  void typed(const Bytes &);

  // menu.cpp
  void menu();
  void rowMenu(float x, float y);

  // install.cpp of each system: puts the update in place, and install() also restarts into it
  void install();
  bool swap();

  float listHeight() const;  // as tall as what is in it, up to seven copies

 private:
  // app.cpp
  std::map<Bytes, Pic> thumbs;
  Bytes justCopied, justSent;
  void tidyUp();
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
  bool builtUnder = false;  // the same, for the shape that is on the screen now
  bool sameFace = false;    // only its height changes: no bounce
  float fromW = 150, fromH = 0, toW = 150, toH = 0;  // on its way from one size to the next
  int64_t began = 0, appeared = 0;
  std::pair<float, float> sizeOf(Face);
  std::pair<float, float> now();
  void show(Face next, bool animated);
  void hide();

  // view.cpp
  Pic dog, dogBlink;
  bool blink = false;
  int blinkTurn = 0;
  Box listBox() const;
  float aboveList() const;
  bool showsTooBig() const { return !tooBig.empty() && (under || query.empty()); }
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
};
extern App *app;

constexpr float rowHeight = 44;

// ---- given by the system
void post(Do);                         // runs on the main thread, from any thread
void background(std::function<Do()>);  // elsewhere; what it returns runs on the main thread
Bytes resource(int id);     // 1 the husky, 2 blinking, 3 for the menu bar, 400 to 600 the font
void save(const Circle &);  // who this computer is, and its devices: only for this user
Circle load();
void browse(std::function<void(std::map<Bytes, Found>)>);  // again: looks from the beginning
void announce(const Bytes &name, uint16_t port, const Bytes &id);
void goodbye();
void speak(const Bytes &);  // for people who listen instead of look
bool wantsNoMotion();       // someone turned animations off
bool opensAtLogin();
void setOpensAtLogin(bool);
void popUp(std::vector<Item>);  // a menu at the mouse
void quit();
std::optional<Bytes> download(const Bytes &url, size_t most);  // blocks: only in background()
extern const char *const platform;     // what the list of updates calls this system
extern const char *const networkHint;  // what to do when nothing is found

// the window: only big enough for the shape and its shadow
void chooseScreen(App &);  // the one you are looking at; sets the scale
struct Spot {
  float shapeTop, shapeWidth, shapeHeight;  // inside the picture; no top: it hangs from the edge
  float slide, opacity;
};
void present(App &, const Spot &);  // puts what was drawn on the screen
void showWindow(bool focus);
void hideWindow();  // and the keyboard goes back to the app you were in

#ifdef DEBUG
void remoteControl();  // test/remote.cpp
#endif
