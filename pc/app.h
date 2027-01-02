// The app itself: one window, what it knows and what it shows. The same on Windows and Linux.
#pragma once
#include "board.h"  // the clipboard: each system has its own
#include "draw.h"
#include "update.h"
#include "number.h"  // the version, made by build.sh from ../VERSION
#include <string_view>

inline constexpr bool isAlpha =
    std::string_view(SHLORP_VERSION).find("alpha") != std::string_view::npos;

enum class Face { idle, news, list, looking, code, first };

struct News {
  int id = 0;
  Bytes title, detail, clip;
};

/// One copy, big.
struct Peek {
  static constexpr float width = 480;
  Clip clip;
  Bytes words, detail;
  Pic pic;
  float tall = 0, all = 0, scroll = 0;  // of the card, and of what is in it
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
void showFiles(const std::vector<Bytes> &paths);  // and this: in the folder they are in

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
  std::function<void(const std::vector<Bytes> &)> showFiles = ::showFiles;
  std::map<Bytes, Bytes> troubles;  // why something big did not get here
  static bool isFar(const Clip &c) { return c.big && c.big->paths.empty(); }
  Bytes tooBig;           // the name of what is on the clipboard and too big to send
  int forgetAfter = 600;  // seconds, for secrets and login codes
  void copyExample();     // for who cannot think of anything to copy
  void skipLesson();

  // shelf.cpp
  void keepHistory(bool now = false);
  void keepQueue(bool now = false);

  // peek.cpp
  std::optional<Peek> peek;
  bool space();
  void look();
  void stopLooking();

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
  void scrollBy(float);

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
  Bytes asked;  // something big that is coming because somebody pressed Get in this list
  void tidyUp();
  void makeThumbs(std::vector<Clip>);
  bool browsing = false;  // the arrow keys were used last, so Space does not belong to the search
  std::set<Bytes> brief;  // secrets and login codes: they leave by themselves, and are not kept
  bool isRead = false;    // the history from before the restart is back
  void readHistory();
  std::optional<News> news;
  int newsCount = 0;
  bool open = false;
  /// What somebody who just connected their first device still has to see.
  enum class Lesson { none, copy, shortcut } lesson = Lesson::none;
  Bytes updateFile;
  bool checking = false, askedForUpdate = false;
  int64_t checkedAt = 0;
  void arrived(const Clip &);
  void get(const Clip &);
  void ended(const Bytes &id, Ended, std::vector<Bytes> paths);
  void sayOn(const Bytes &id);  // Sent, for a moment
  void closeSoon();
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
  Pic dog, dogBlink, qr;
  bool blink = false, dogShown = false;  // whether the last painting had the dog in it
  int blinkTurn = 0;
  Box listBox() const;
  float aboveList() const;
  bool showsTooBig() const { return !tooBig.empty() && (under || query.empty()); }
  Bytes status() const;
  void paint(Box);
  void paintNews(Box);
  void paintList(Box);
  void paintRows(Box all, Box list);
  void paintPeek(Box);
  float peekHeight() const;
  void paintLooking(Box);
  void paintFirst(Box);
  bool isBrandNew() const { return link.circle.devices.empty() && link.found().empty(); }
  void paintCode(Box);
  void button(Box, const Bytes &title, bool main, Do act);
  void todo(Box, const Bytes &what, const Bytes &how, Do act);
  void husky(float x, float y, float size);
  void glyph(const Clip &, float x, float y);
  bool isPressed(const Box &) const;
  void startBlinking();
};
extern App *app;

inline constexpr const char *example = "Who’s a good dog?";
constexpr float rowHeight = 44;
Bytes age(int64_t date);
Bytes amount(uint64_t bytes);
Bytes words(const Progress &);  // 1.2 of 4.2 GB · 12 s left

// ---- given by the system
void background(std::function<Do()>);  // elsewhere; what it returns runs on the main thread
Bytes resource(int id);     // 1 the husky, 2 blinking, 3 for the menu bar, 4 the code for a phone's
                            // camera, 400 to 600 the font
void save(const Circle &);  // who this computer is, and its devices: only for this user
Circle load();
// the history: a folder with a file for every copy, only for this user
std::vector<Bytes> kept();
std::optional<Bytes> readKept(const Bytes &name);
bool writeKept(const Bytes &name, const Bytes &);
void removeKept(const Bytes &name);
void browse(std::function<void(std::map<Bytes, Found>)>);  // again: looks from the beginning
void announce(const Bytes &name, uint16_t port, const Bytes &id);
void goodbye();
void speak(const Bytes &);  // for people who listen instead of look
bool wantsNoMotion();       // someone turned animations off
Bytes downloads();          // the folder for what comes from elsewhere
bool opensAtLogin();
void setOpensAtLogin(bool);
void popUp(std::vector<Item>);  // a menu at the mouse
void quit();
std::optional<Bytes> download(const Bytes &url, size_t most);  // blocks: only in background()
extern const char *const platform;     // what the list of updates calls this system
extern const char *const networkHint;  // what to do when nothing is found
Bytes howToOpen();                     // in a few words: the shortcut, or where to click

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
