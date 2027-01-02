// Drawing with Cairo, and text with Pango.
#include "linux.h"
#include <array>
#include <cmath>
#include <fontconfig/fontconfig.h>
#include <pango/pangofc-fontmap.h>
#include <pango/pangocairo.h>
#include <sys/mman.h>
#include <unistd.h>
#include <utility>

struct Canvas::Tools {
  cairo_surface_t *surface = nullptr;
  cairo_t *c = nullptr;
  PangoContext *words = nullptr;
  std::vector<float> clips;  // what is open: how visible, or -1 when it is only a clip
  std::map<std::pair<int, int>, PangoFontDescription *> fonts;
  cairo_surface_t *shade = nullptr;  // the black shape and its shadow, while they stay the same
  std::array<float, 7> last{};       // what they were made of the last time
  void forgetShade() {
    if (shade) cairo_surface_destroy(shade);
    shade = nullptr;
  }
  void ink(Color k) { cairo_set_source_rgba(c, k.r, k.g, k.b, k.a); }
  void rounded(Box, double k);
  void shape(Box, bool under);
  void setup();
  PangoLayout *layout(const Bytes &, float width, float pt, int weight, bool wrap, float tracking);
};
Canvas::Canvas() : tools(std::make_unique<Tools>()) {}
Canvas::~Canvas() {
  release();
}

/// The font is inside the program, and fontconfig only takes files: these have no place on a disk.
static void loadFonts() {
  for (int id : {400, 500, 600}) {
    int f = memfd_create("font", MFD_CLOEXEC);
    if (f < 0) continue;
    if (!writeAll(f, resource(id))) {
      close(f);
      continue;
    }
    Bytes path = "/proc/self/fd/" + std::to_string(f);  // it stays open: read when it is needed
    FcConfigAppFontAddFile(FcConfigGetCurrent(), reinterpret_cast<const FcChar8 *>(path.c_str()));
  }
  // GTK has sometimes looked for fonts already, and then remembers what there was
  pango_fc_font_map_config_changed(PANGO_FC_FONT_MAP(pango_cairo_font_map_get_default()));
}

void Canvas::Tools::setup() {
  if (words) return;
  loadFonts();
  words = pango_font_map_create_context(pango_cairo_font_map_get_default());
  cairo_font_options_t *o = cairo_font_options_create();
  cairo_font_options_set_antialias(o, CAIRO_ANTIALIAS_GRAY);
  cairo_font_options_set_hint_style(o, CAIRO_HINT_STYLE_NONE);
  cairo_font_options_set_hint_metrics(o, CAIRO_HINT_METRICS_OFF);
  pango_cairo_context_set_font_options(words, o);
  pango_context_set_round_glyph_positions(words, FALSE);
  cairo_font_options_destroy(o);
}
void Canvas::begin(int w, int h) {
  auto &t = *tools;
  t.setup();
  int pw = int(std::ceil(float(w) * scale)), ph = int(std::ceil(float(h) * scale));
  if (!t.surface || cairo_image_surface_get_width(t.surface) != pw ||
      cairo_image_surface_get_height(t.surface) != ph) {
    release();
    t.surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pw, ph);
  }
  t.c = cairo_create(t.surface);
  cairo_set_operator(t.c, CAIRO_OPERATOR_CLEAR);
  cairo_paint(t.c);
  cairo_set_operator(t.c, CAIRO_OPERATOR_OVER);
  cairo_scale(t.c, scale, scale);
}
bool Canvas::end() {
  cairo_destroy(tools->c);
  tools->c = nullptr;
  cairo_surface_flush(tools->surface);
  return true;
}
void Canvas::release() {
  if (tools->surface) cairo_surface_destroy(tools->surface);
  tools->surface = nullptr;
  tools->forgetShade();
}
cairo_surface_t *drawn(const Canvas &c) {
  return c.tools->surface;
}
Pic Canvas::shown() const {
  Pic p;
  if (auto *s = tools->surface) {
    p.w = cairo_image_surface_get_width(s);
    p.h = cairo_image_surface_get_height(s);
    auto *b = reinterpret_cast<uint32_t *>(cairo_image_surface_get_data(s));
    p.px.assign(b, b + size_t(p.w) * size_t(p.h));  // four bytes a pixel: a row has no rest
  }
  return p;
}

void Canvas::Tools::rounded(Box b, double k) {
  k = std::min(k, double(std::min(b.w, b.h)) / 2);
  cairo_new_path(c);
  cairo_arc(c, b.right() - k, b.y + k, k, -M_PI_2, 0);
  cairo_arc(c, b.right() - k, b.bottom() - k, k, 0, M_PI_2);
  cairo_arc(c, b.x + k, b.bottom() - k, k, M_PI_2, M_PI);
  cairo_arc(c, b.x + k, b.y + k, k, M_PI, 3 * M_PI_2);
  cairo_close_path(c);
}
void Canvas::round(Box b, float k, Color color, bool line) {
  tools->ink(color);
  if (line) {
    tools->rounded({b.x + .5f, b.y + .5f, b.w - 1, b.h - 1}, k - .5f);
    cairo_set_line_width(tools->c, 1);
    cairo_stroke(tools->c);
  } else {
    tools->rounded(b, k);
    cairo_fill(tools->c);
  }
}
/// The same outline as on the Mac: hanging from the edge of the screen it flares out, under an
/// icon it is rounded like a menu.
void Canvas::Tools::shape(Box b, bool under) {
  double k = std::min(under ? 18.f : 26.f, b.h / 2), i = k * .36, x = under ? -k : 9,
         y = std::fabs(x), l = b.x, r = b.right(), t = b.y, z = b.bottom();
  cairo_new_path(c);
  cairo_move_to(c, l - x, t);
  cairo_curve_to(c, l - x * .36, t, l, t + y * .36, l, t + y);
  cairo_line_to(c, l, z - k);
  cairo_curve_to(c, l, z - i, l + i, z, l + k, z);
  cairo_line_to(c, r - k, z);
  cairo_curve_to(c, r - i, z, r, z - i, r, z - k);
  cairo_line_to(c, r, t + y);
  cairo_curve_to(c, r, t + y * .36, r + x * .36, t, r + x, t);
  cairo_close_path(c);
}
void Canvas::body(Box b, bool under, float opacity) {
  auto &t = *tools;
  auto paint = [&] {
    cairo_save(tools->c);  // the shadow only outside the shape: the rest would be covered
    tools->shape(b, under);
    cairo_rectangle(tools->c, b.x - 100, b.y - 100, b.w + 200, b.h + 200);
    cairo_set_fill_rule(tools->c, CAIRO_FILL_RULE_EVEN_ODD);
    cairo_clip(tools->c);
    for (int i = 12; i--;) {  // a soft shadow, a little lower than the shape
      float d = float(i) * 1.7f;
      Box s{b.x - d + 3, b.y + (under ? 10 - d : -30), b.w + 2 * d - 6,
            b.h + (under ? 2 * d - 6 : 30 + 6 + d)};
      round(s, 20 + d, {0, 0, 0, .034f * opacity});
    }
    cairo_restore(tools->c);
    tools->ink({0, 0, 0, 1});
    tools->shape(b, under);
    cairo_fill(tools->c);
  };
  // while it moves, every frame is another one: drawn straight away
  std::array<float, 7> now{b.x, b.y, b.w, b.h, float(under), opacity, scale};
  if (std::exchange(t.last, now) != now) {
    t.forgetShade();
    return paint();
  }
  // whole pixels around it, so that the copy is the same as drawing it here
  int x = std::max(0, int(std::floor((b.x - 20) * scale))),
      y = std::max(0, int(std::floor((b.y - 12) * scale)));
  if (!t.shade) {
    int right = std::min(cairo_image_surface_get_width(t.surface),
                         int(std::ceil((b.right() + 20) * scale))),
        bottom = std::min(cairo_image_surface_get_height(t.surface),
                          int(std::ceil((b.bottom() + 28) * scale)));
    t.shade = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, right - x, bottom - y);
    cairo_t *whole = std::exchange(t.c, cairo_create(t.shade));
    cairo_translate(t.c, -x, -y);
    cairo_scale(t.c, scale, scale);
    paint();
    cairo_destroy(std::exchange(t.c, whole));
  }
  cairo_save(t.c);
  cairo_identity_matrix(t.c);
  cairo_set_source_surface(t.c, t.shade, x, y);
  cairo_paint(t.c);
  cairo_restore(t.c);
}
void Canvas::clipBody(Box b, bool under, float opacity) {
  cairo_save(tools->c);
  tools->shape(b, under);
  cairo_clip(tools->c);
  if (opacity < 1) cairo_push_group(tools->c);
  tools->clips.push_back(opacity < 1 ? opacity : -1);
}
void Canvas::clip(Box b) {
  cairo_save(tools->c);
  cairo_rectangle(tools->c, b.x, b.y, b.w, b.h);
  cairo_clip(tools->c);
  tools->clips.push_back(-1);
}
void Canvas::unclip() {
  float visible = tools->clips.back();
  tools->clips.pop_back();
  if (visible >= 0) {
    cairo_pop_group_to_source(tools->c);
    cairo_paint_with_alpha(tools->c, visible);
  }
  cairo_restore(tools->c);
}

PangoLayout *Canvas::Tools::layout(const Bytes &s, float width, float pt, int weight, bool wrap,
                                   float tracking) {
  auto &font = fonts[{int(pt * 10), weight}];
  if (!font) {
    font = pango_font_description_from_string("Shlorp UI");
    pango_font_description_set_weight(font, PangoWeight(weight));
    pango_font_description_set_absolute_size(font, double(pt) * PANGO_SCALE);
  }
  PangoLayout *l = pango_layout_new(words);
  pango_layout_set_font_description(l, font);
  pango_layout_set_text(l, s.data(), int(s.size()));
  pango_layout_set_width(l, int(width * PANGO_SCALE));
  PangoAttrList *how = pango_attr_list_new();
  pango_attr_list_insert(how, pango_attr_font_features_new("tnum=1"));
  if (tracking)
    pango_attr_list_insert(how, pango_attr_letter_spacing_new(int(tracking * PANGO_SCALE)));
  pango_layout_set_attributes(l, how);
  pango_attr_list_unref(how);
  if (wrap)
    pango_layout_set_wrap(l, PANGO_WRAP_WORD_CHAR);
  else {
    pango_layout_set_single_paragraph_mode(l, TRUE);
    pango_layout_set_ellipsize(l, PANGO_ELLIPSIZE_END);
  }
  return l;
}
float Canvas::tall(const Bytes &s, float width, float pt) {
  tools->setup();
  PangoLayout *l = tools->layout(s, width, pt, 400, true, 0);
  float lines = float(pango_layout_get_line_count(l));
  g_object_unref(l);
  return lines * pt * 1.4f;
}
float Canvas::text(const Bytes &s, Box b, float pt, int weight, Color color, Align align, bool wrap,
                   float tracking) {
  auto &t = *tools;
  PangoLayout *l = t.layout(s, b.w, pt, weight, wrap, tracking);
  pango_layout_set_alignment(l, align == left     ? PANGO_ALIGN_LEFT
                                : align == center ? PANGO_ALIGN_CENTER
                                                  : PANGO_ALIGN_RIGHT);
  t.ink(color);
  // by the line below the letters, which is where it has to be the same as on Windows
  double y = b.y + (wrap ? pt * 1.1 : 0);
  if (!wrap) {
    PangoRectangle r;
    pango_layout_get_extents(l, nullptr, &r);
    y += (double(b.h) * PANGO_SCALE - r.height) / 2 / PANGO_SCALE +
         double(pango_layout_get_baseline(l)) / PANGO_SCALE;
  }
  PangoLayoutIter *i = pango_layout_get_iter(l);
  do {
    PangoRectangle r;
    pango_layout_iter_get_line_extents(i, nullptr, &r);
    cairo_move_to(t.c, b.x + double(r.x) / PANGO_SCALE, y);
    pango_cairo_show_layout_line(t.c, pango_layout_iter_get_line_readonly(i));
    y += pt * 1.4;
  } while (pango_layout_iter_next_line(i));
  pango_layout_iter_free(i);
  int w = 0;
  pango_layout_get_size(l, &w, nullptr);
  g_object_unref(l);
  return float(w) / PANGO_SCALE;
}

#include "icons.h"
static void path(cairo_t *c, const char *p) {
  double n[6];
  auto read = [&](int count) {
    for (int i = 0; i < count; i++) {
      char *e;
      n[i] = g_ascii_strtod(p, &e);
      p = e;
    }
  };
  cairo_new_path(c);
  while (char what = *p++)
    switch (what) {
      case 'M':
        read(2);
        cairo_move_to(c, n[0], n[1]);
        break;
      case 'L':
        read(2);
        cairo_line_to(c, n[0], n[1]);
        break;
      case 'C':
        read(6);
        cairo_curve_to(c, n[0], n[1], n[2], n[3], n[4], n[5]);
        break;
      case 'Z':
        cairo_close_path(c);
        break;
    }
}
void Canvas::icon(Icon i, float x, float y, float size, Color color) {
  cairo_save(tools->c);
  cairo_translate(tools->c, x, y);
  cairo_scale(tools->c, size / 256, size / 256);
  path(tools->c, paths[int(i)]);
  tools->ink(color);
  cairo_fill(tools->c);
  cairo_restore(tools->c);
}
void Canvas::pic(const Pic &p, Box b, float k, bool sharp) {
  if (!p.w) return;
  auto *c = tools->c;
  auto *s = cairo_image_surface_create_for_data(
      reinterpret_cast<unsigned char *>(const_cast<uint32_t *>(p.px.data())), CAIRO_FORMAT_ARGB32,
      p.w, p.h, p.w * 4);
  cairo_save(c);
  tools->rounded(b, k);
  cairo_clip(c);
  cairo_translate(c, b.x, b.y);
  cairo_scale(c, b.w / float(p.w), b.h / float(p.h));
  cairo_set_source_surface(c, s, 0, 0);
  cairo_pattern_set_filter(cairo_get_source(c), sharp ? CAIRO_FILTER_NEAREST : CAIRO_FILTER_GOOD);
  cairo_paint(c);
  cairo_restore(c);
  cairo_surface_destroy(s);
}
void Canvas::fade(Box b, bool under, float from) {
  auto *g = cairo_pattern_create_linear(0, from, 0, b.bottom());
  cairo_pattern_add_color_stop_rgba(g, 0, 0, 0, 0, 0);
  cairo_pattern_add_color_stop_rgba(g, 1, 0, 0, 0, 1);
  clip({b.x, from, b.w, b.bottom() - from});
  tools->shape(b, under);
  cairo_set_source(tools->c, g);
  cairo_fill(tools->c);
  unclip();
  cairo_pattern_destroy(g);
}
void Canvas::press(Box b, bool on) {
  cairo_identity_matrix(tools->c);
  cairo_scale(tools->c, scale, scale);
  if (!on) return;
  double x = b.x + b.w / 2, y = b.y + b.h / 2;
  cairo_translate(tools->c, x, y);
  cairo_scale(tools->c, .97, .97);
  cairo_translate(tools->c, -x, -y);
}
