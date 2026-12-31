// What the files of the Linux app need from each other.
#pragma once
#include "app.h"

// ---- system.cpp
void whenReadable(int file, Do);
void forgetFile(int file);
void loop(int64_t (*draw)());  // until quit(). draw says how long it can wait at most, or -1
Bytes folder();                // only this user can look in it
bool isNew();                  // it never ran before for this user
// in one of the folders of XDG
Bytes placeFor(const char *variable, const char *otherwise, const char *name = "shlorp");
void makeFolders(const Bytes &path);
void each(const Bytes &folder, const std::function<void(const Bytes &name)> &);
void wipe(const Bytes &folder);  // the files in it, and then the folder
bool writeAll(int file, const Bytes &);
std::optional<Bytes> readFile(const Bytes &path, size_t most = maxClip);
Bytes itself();  // the path of this program

// ---- install.cpp
Bytes startedAs();               // the program of the package, which starts the newest one
void startNewest(char **words);  // comes back when this is the newest
bool wantsRestart();             // install() was called
void restart();

// ---- tray.cpp
void showIcon();

// ---- pictures.cpp
Bytes encodePng(const Bytes &anyImage);  // empty when it cannot be read
Bytes encodePng(const Pic &);

// ---- draw.cpp
typedef struct _cairo_surface cairo_surface_t;
cairo_surface_t *drawn(const Canvas &);  // null: nothing

// ---- menu.cpp; every place in the window, in points
typedef struct _cairo cairo_t;
bool menuIsOpen();
void closeMenu();
void menuMoved(float x, float y);
void menuPressed(float x, float y);
void menuReleased(float x, float y);
void menuKey(Press);
Box menuPlace();
void drawMenu(cairo_t *);

// ---- window.cpp
constexpr float windowTall = 640;
Box shapePlace();
std::pair<float, float> mousePlace();
void makeWindow();
int64_t drawIfNeeded();
void openAt(int x, int y);  // like a click on the icon next to the clock, which is there
void takeShortcut();        // only X11 lets an app take one for itself
