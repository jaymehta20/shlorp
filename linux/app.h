// What the files of the Linux app need from each other. The rest is in
// ../win/core.h.
#pragma once
#include "../win/core.h"

// ---- system.cpp
void post(Do); // from any thread: do this on the main one
void whenReadable(int file, Do);
void loop(); // until quit()
void quit();
Bytes folder(); // only this user can look in it
Circle load();
void save(const Circle &);

// ---- net.cpp
void browse(std::function<void(std::map<Bytes, Found>)>);
void announce(const Bytes &name, uint16_t port, const Bytes &id);
void goodbye();

#ifdef DEBUG
void remoteControl(Link &, History &); // test/remote.cpp
#endif
