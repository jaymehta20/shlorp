// The Linux clipboard: the rules are in board.cpp, and how to reach it in x11.cpp and wayland.cpp.
#pragma once
#include "core.h"

using Types = std::vector<Bytes>;  // the names of the forms that a copy can be had in

struct Clipboard {
  virtual ~Clipboard() = default;
  virtual void fetch(const Bytes &type, std::function<void(Bytes)>) = 0;
  virtual void offer(const Types &) = 0;
};

struct Board {
  std::function<void(bool image, Bytes, Bytes name)> copied;  // only a file has a name
  std::function<void(Bytes)> tooBig;                          // its name; nothing: not any more
  void start();
  bool put(const Clip &);
  void read() {}  // what is copied here is fetched at once, so nothing waits for this
  void tidy(const std::vector<Clip> &kept);

  // ---- for the clipboard
  void offered(const Types &);                                      // somebody copied
  Do paste(const Bytes &type, std::function<void(const Bytes &)>);  // somebody pastes: the work

 private:
  std::unique_ptr<Clipboard> clipboard;
  Clip held;
  bool ours = false;
  int turn = 0;
  std::map<Bytes, Bytes> files;  // the pasted ones: a file needs a place and its name
  Bytes place(const Clip &);
  void gotFiles(const Bytes &list);
};
std::unique_ptr<Clipboard> x11(Board &);
std::unique_ptr<Clipboard> wayland(Board &);  // null when this desktop does not let us look
