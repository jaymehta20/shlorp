// Drawing into a see-through window, without the graphics card: a few MB instead of the 40 it costs
// to wake that up.
#pragma once
#include "win.h"
#include <d2d1.h>
#include <d2d1helper.h>
#include <dwrite_3.h>
enum class Icon { text, link, code, file, search, gear, check, clock, laptop, phone, enter };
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
  float scale = 1;
  void begin(int w, int h);  // in points; pixels are points times scale
  void end(HWND, POINT at, float opacity);
  void release();  // nothing on screen: give the memory back
  void round(Box, float radius, Color, bool line = false);
  void body(Box, bool under, float opacity);      // the black shape and its shadow
  void clipBody(Box, bool under, float opacity);  // until unclip: only inside the shape, and faded
  void clip(Box);
  void unclip();
  float text(const Bytes &, Box, float size, int weight, Color, Align = left, bool wrap = false,
             float tracking = 0);  // how wide it became
  void icon(Icon, float x, float y, float size, Color);
  void pic(const Pic &, Box, float radius, bool sharp = false);
  void fade(Box body, bool under, float from);  // black coming up from below, inside the shape
  void press(Box, bool on);                     // until press(off): a touch smaller
  Pic shown() const;

 private:
  void setup();
  Com<ID2D1Factory> d2d;
  Com<ID2D1DCRenderTarget> t;
  Com<IDWriteFactory5> dw;
  Com<IDWriteFontCollection1> fonts;
  Com<IDWriteTypography> tnum;
  Com<ID2D1SolidColorBrush> ink;
  std::map<std::pair<int, int>, Com<IDWriteTextFormat>> formats;
  std::map<Icon, Com<ID2D1PathGeometry>> icons;
  HDC dc = nullptr;
  HBITMAP bitmap = nullptr;
  void *bits = nullptr;
  SIZE size{};
  std::vector<bool> clips;  // what is open, the last one first to close: a layer, or only a clip
  Com<ID2D1Geometry> shape(Box, bool under);
};
