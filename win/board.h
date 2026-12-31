// The Windows clipboard.
#pragma once
#include "core.h"
struct Board {
  std::function<void(bool image, Bytes, Bytes name)> copied;  // only a file has a name
  std::function<void(Bytes)> tooBig;                          // its name; nothing: not any more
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
  int64_t lastAt = 0;
  Bytes lastSum;
  void got(bool image, Bytes, Bytes name = "");
  std::map<Bytes, std::wstring> files;  // the pasted ones: a file needs a place and its name
  std::wstring place(const Clip &);
};
