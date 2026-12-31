// Drawing, the same on every computer: win/draw.cpp uses Direct2D and linux/draw.cpp Cairo.
#pragma once
#include "core.h"
struct Pic {
  int w = 0, h = 0;
  std::vector<uint32_t> px;  // premultiplied BGRA
  int fullW = 0, fullH = 0;  // the picture it was made from
};
/// square: only the middle, that big. mostW and mostH: all of it, no bigger than that.
Pic decode(const char *data, size_t size, int square = 0, int mostW = 0, int mostH = 0);

enum class Icon { text, link, code, file, search, gear, check, clock, laptop, phone, lock, enter };
struct Box {
  float x, y, w, h;
  float right() const { return x + w; }
  float bottom() const { return y + h; }
  bool has(float px, float py) const { return px >= x && py >= y && px < x + w && py < y + h; }
};
struct Color {
  float r, g, b, a = 1;
  static Color rgb(uint32_t c, float a = 1) {
    return {float(c >> 16 & 255) / 255, float(c >> 8 & 255) / 255, float(c & 255) / 255, a};
  }
  static Color white(float a = 1) { return {1, 1, 1, a}; }
};
inline const Color soft = Color::rgb(0xA3A3A3), green = Color::rgb(0x35C072),
                   onGreen = Color::rgb(0x06200F), amber = Color::rgb(0xE3A140);
enum Align { left, center, right };
struct Canvas {
  Canvas();
  ~Canvas();
  float scale = 1;
  void begin(int w, int h);  // in points; pixels are points times scale
  bool end();                // false: nothing came of it, draw again
  void release();            // nothing on screen: give the memory back
  void round(Box, float radius, Color, bool line = false);
  void body(Box, bool under, float opacity);      // the black shape and its shadow
  void clipBody(Box, bool under, float opacity);  // until unclip: only inside the shape, and faded
  void clip(Box);
  void unclip();
  float text(const Bytes &, Box, float size, int weight, Color, Align = left, bool wrap = false,
             float tracking = 0);                      // how wide it became
  float tall(const Bytes &, float width, float size);  // how tall text becomes that wraps
  void icon(Icon, float x, float y, float size, Color);
  void pic(const Pic &, Box, float radius, bool sharp = false);
  void fade(Box body, bool under, float from);  // black coming up from below, inside the shape
  void press(Box, bool on);                     // until press(off): a touch smaller
  Pic shown() const;

  struct Tools;  // what it draws with
  std::unique_ptr<Tools> tools;
};
