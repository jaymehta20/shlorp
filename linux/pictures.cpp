// Pictures, with the reader that every GTK desktop has.
#include "linux.h"
#include <algorithm>
#include <gdk-pixbuf/gdk-pixbuf.h>

struct Freed {
  void operator()(void *o) const { g_object_unref(o); }
};
using Pixels = std::unique_ptr<GdkPixbuf, Freed>;

/// How big it is, and how big it has to be.
struct Size {
  int square = 0, mostW = 0, mostH = 0, w = 0, h = 0;
};
/// Read no bigger than it has to be.
static Pixels read(const char *data, size_t size, Size *wanted) {
  std::unique_ptr<GdkPixbufLoader, Freed> l(gdk_pixbuf_loader_new());
  g_signal_connect(
      l.get(), "size-prepared", G_CALLBACK(+[](GdkPixbufLoader *l, int w, int h, void *wanted) {
        auto &s = *static_cast<Size *>(wanted);
        s.w = w;
        s.h = h;
        w = std::max(1, w);
        h = std::max(1, h);
        // it may still be turned on its side, so both sides fit both ways
        double k = s.square ? double(s.square) / std::min(w, h)
                            : double(std::max(s.mostW, s.mostH)) / std::max(w, h);
        if (int64_t(w) * h > 200'000'000)
          gdk_pixbuf_loader_set_size(l, 0, 0);  // nothing at all
        else if (k > 0 && k < 1)
          gdk_pixbuf_loader_set_size(l, std::max(1, int(w * k + .5)), std::max(1, int(h * k + .5)));
      }),
      wanted);
  bool ok = gdk_pixbuf_loader_write(l.get(), reinterpret_cast<const guchar *>(data), size, nullptr);
  ok = gdk_pixbuf_loader_close(l.get(), nullptr) && ok;
  GdkPixbuf *p = ok ? gdk_pixbuf_loader_get_pixbuf(l.get()) : nullptr;
  // photos lie on their side and say so
  const char *side = p ? gdk_pixbuf_get_option(p, "orientation") : nullptr;
  if (side && *side >= '5') std::swap(wanted->w, wanted->h);
  return Pixels(p ? gdk_pixbuf_apply_embedded_orientation(p) : nullptr);
}
Pic decode(const char *data, size_t size, int square, int mostW, int mostH) {
  Size wanted{square, mostW, mostH};
  Pixels p = read(data, size, &wanted);
  if (!p) return {};
  int w = gdk_pixbuf_get_width(p.get()), h = gdk_pixbuf_get_height(p.get()), left = 0, top = 0;
  if (square) {
    if (std::min(w, h) != square) {  // a small one
      double k = double(square) / std::min(w, h);
      w = std::max(square, int(w * k + .5));
      h = std::max(square, int(h * k + .5));
      p.reset(gdk_pixbuf_scale_simple(p.get(), w, h, GDK_INTERP_BILINEAR));
      if (!p) return {};
    }
    left = (w - square) / 2;
    top = (h - square) / 2;
    w = h = square;
  }
  int each = gdk_pixbuf_get_n_channels(p.get()), row = gdk_pixbuf_get_rowstride(p.get());
  const guchar *from = gdk_pixbuf_read_pixels(p.get());
  Pic out{w, h, {}, wanted.w, wanted.h};
  out.px.reserve(size_t(w) * size_t(h));
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      const guchar *c = from + size_t(top + y) * size_t(row) + (left + x) * each;
      uint32_t a = each == 4 ? c[3] : 255;
      auto m = [a](uint32_t v) { return (v * a + 127) / 255; };
      out.px.push_back(a << 24 | m(c[0]) << 16 | m(c[1]) << 8 | m(c[2]));
    }
  return out;
}

static Bytes png(GdkPixbuf *p) {
  char *b = nullptr;
  gsize n = 0;
  if (!p || !gdk_pixbuf_save_to_buffer(p, &b, &n, "png", nullptr, nullptr)) return "";
  Bytes out(b, n);
  g_free(b);
  return out;
}
Bytes encodePng(const Bytes &image) {
  Size all;
  return png(read(image.data(), image.size(), &all).get());
}
Bytes encodePng(const Pic &p) {
  if (!p.w) return "";
  Pixels to(gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, p.w, p.h));
  guchar *all = gdk_pixbuf_get_pixels(to.get());
  int row = gdk_pixbuf_get_rowstride(to.get());
  for (int y = 0; y < p.h; y++)
    for (int x = 0; x < p.w; x++) {
      uint32_t c = p.px[size_t(y) * size_t(p.w) + size_t(x)], a = c >> 24;
      guchar *o = all + size_t(y) * size_t(row) + x * 4;
      for (int i = 0; i < 3; i++)
        o[i] = guchar(a ? (c >> (16 - 8 * i) & 255) * 255 / a : 0);
      o[3] = guchar(a);
    }
  return png(to.get());
}
