// The Linux clipboard: the rules are in board.cpp, and how to reach it in x11.cpp and wayland.cpp.
#pragma once
#include "core.h"
#include <future>

using Types = std::vector<Bytes>;  // the names of the forms that a copy can be had in

struct Clipboard {
  virtual ~Clipboard() = default;
  virtual void fetch(const Bytes &type, std::function<void(Bytes)>) = 0;
  virtual bool offer(const Types &) = 0;
  virtual void store() {}  // what should still be there when we are gone
};

struct Board {
  std::function<void(const Clip &)> copied;
  std::function<void(Bytes)> tooBig;  // its name; nothing: not any more
  void start();
  /// there: whether it is on the clipboard.
  void put(const Clip &, std::function<void(bool)> there = [](bool) {});
  void read() {}  // what is copied here is fetched at once, so nothing waits for this
  void tidy(const std::vector<Clip> &kept);
  void store() {
    if (clipboard) clipboard->store();
  }

  // ---- for the clipboard
  void offered(const Types &);                                      // somebody copied
  Do paste(const Bytes &type, std::function<void(const Bytes &)>);  // somebody pastes: the work

 private:
  std::unique_ptr<Clipboard> clipboard;
  Clip held;
  bool ours = false;
  int turn = 0;
  std::shared_future<Bytes> png;  // of the held picture, made before anybody asks
  using Paths = std::vector<Bytes>;
  std::map<Bytes, Paths> files;  // the pasted ones: a file needs a place and its name
  Paths place(const Clip &);     // nothing: no room on the disk
  void gotFiles(const Bytes &list);
  Do offer(const Paths &, int64_t date, int mine);  // on a background thread
};
std::unique_ptr<Clipboard> x11(Board &);
std::unique_ptr<Clipboard> wayland(Board &);  // null when this desktop does not let us look
