// The Windows clipboard.
#pragma once
#include "core.h"
struct Board {
  std::function<void(const Clip &)> copied;
  std::function<void(Bytes)> tooBig;  // its name; nothing: not any more
  void start();
  void changed();  // WM_CLIPBOARDUPDATE
  bool put(const Clip &);
  void render(unsigned format);  // WM_RENDERFORMAT: another app wants it as this
  void renderAll();
  void read(int tries = 5);
  void tidy(const std::vector<Clip> &kept);

 private:
  Clip held;
  int turn = 0;
  unsigned long lastRead = 0;  // the number that Windows gave to that copy
  int64_t lastAt = 0;
  Bytes lastSum;
  void got(const Clip &);
  void readFiles();
  void offer(const std::vector<Bytes> &paths);
  using Paths = std::vector<std::wstring>;
  std::map<Bytes, Paths> files;  // the pasted ones: a file needs a place and its name
  Paths place(const Clip &);     // nothing: no room on the disk
};
