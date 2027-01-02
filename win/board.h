// The Windows clipboard.
#pragma once
#include "core.h"
struct Board {
  std::function<void(const Clip &)> copied;
  std::function<void(Bytes)> tooBig;  // its name; nothing: not any more
  void start();
  void changed();  // WM_CLIPBOARDUPDATE
  /// there: whether it is on the clipboard, once that is known. Not at all when a newer one was
  /// copied or put first.
  void put(const Clip &, std::function<void(bool)> there = [](bool) {});
  void render(unsigned format);  // WM_RENDERFORMAT: another app wants it as this
  void renderAll();
  void read(int tries = 5);
  void tidy(const std::vector<Clip> &kept);

 private:
  Clip held;
  int turn = 0, puts = 0;
  int64_t putAt = 0;
  std::shared_ptr<Blob> readyPng, readyDib;  // the picture that is on the clipboard, converted
  unsigned long lastRead = 0;                // the number that Windows gave to that copy
  int64_t lastAt = 0;
  Bytes lastSum;
  void got(const Clip &);
  void readFiles(int64_t date);
  Do offer(const std::vector<Bytes> &paths, int64_t date, int mine);
  bool fill(const Clip &);
  void again(const Clip &, int mine, unsigned long number, int tries,
             std::function<void(bool)> there);
  void convert();
  using Paths = std::vector<std::wstring>;
  std::map<Bytes, Paths> files;  // the pasted ones: a file needs a place and its name
  Paths place(const Clip &);     // nothing: no room on the disk
};
