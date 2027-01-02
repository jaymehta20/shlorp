// Drawing into a see-through window, without the graphics card: a few MB instead of the 40 it costs
// to wake that up.
#include "win.h"
#include <array>
#include <cmath>
#include <d2d1.h>
#include <d2d1helper.h>
#include <dwrite_3.h>

struct Canvas::Tools {
  Com<ID2D1Factory> d2d;
  Com<ID2D1DCRenderTarget> t;
  Com<IDWriteFactory5> dw;
  Com<IDWriteFontCollection1> fonts;
  Com<IDWriteTypography> tnum;
  Com<ID2D1SolidColorBrush> ink;
  std::map<std::pair<int, int>, Com<IDWriteTextFormat>> formats;
  std::map<Icon, Com<ID2D1PathGeometry>> icons;
  Com<ID2D1Bitmap> body;  // the black shape and its shadow, once they stay as they are
  std::array<float, 9> bodyOf{};
  HDC dc = nullptr;
  HBITMAP bitmap = nullptr;
  void *bits = nullptr;
  SIZE size{};
  std::vector<bool> clips;  // what is open, the last one first to close: a layer, or only a clip
  void setup();
  Com<IDWriteTextLayout> layout(const Wide &, float width, float height, float pt, int weight,
                                bool wrap);
  Com<ID2D1Geometry> shape(Box, bool under);
};
Canvas::Canvas() : tools(std::make_unique<Tools>()) {}
Canvas::~Canvas() = default;

static D2D1_RECT_F R(Box b) {
  return {b.x, b.y, b.right(), b.bottom()};
}
static D2D1_COLOR_F C(Color c) {
  return {c.r, c.g, c.b, c.a};
}

void Canvas::Tools::setup() {
  if (d2d) return;
  D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d.GetAddressOf());
  DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory5), &dw);
  if (!dw) return;
  Com<IDWriteInMemoryFontFileLoader> loader;
  Com<IDWriteFontSetBuilder1> set;
  Com<IDWriteFontSet> done;
  dw->CreateInMemoryFontFileLoader(&loader);
  dw->RegisterFontFileLoader(loader.Get());
  dw->CreateFontSetBuilder(&set);
  for (int id : {400, 500, 600}) {
    HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(id), RT_RCDATA);
    Com<IDWriteFontFile> f;
    if (r && SUCCEEDED(loader->CreateInMemoryFontFileReference(
                 dw.Get(), LockResource(LoadResource(nullptr, r)), SizeofResource(nullptr, r),
                 nullptr, &f)))
      set->AddFontFile(f.Get());
  }
  set->CreateFontSet(&done);
  dw->CreateFontCollectionFromFontSet(done.Get(), &fonts);
#ifdef DEBUG
  UINT32 at;
  BOOL found = FALSE;
  if (fonts) fonts->FindFamilyName(L"Shlorp UI", &at, &found);
  if (!found) printf("draw failed: our font is missing\n"), fflush(stdout);
#endif
  dw->CreateTypography(&tnum);
  tnum->AddFontFeature({DWRITE_FONT_FEATURE_TAG_TABULAR_FIGURES, 1});
}
void Canvas::begin(int w, int h) {
  tools->setup();
  if (!tools->t) {
    auto p = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96);
    tools->d2d->CreateDCRenderTarget(&p, &tools->t);
    tools->t->CreateSolidColorBrush(D2D1::ColorF(0), &tools->ink);
    tools->t->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
  }
  SIZE s{int(std::ceil(w * scale)), int(std::ceil(h * scale))};
  if (!tools->dc || s.cx != tools->size.cx || s.cy != tools->size.cy) {
    if (!tools->dc) tools->dc = CreateCompatibleDC(nullptr);
    BITMAPINFO b{};
    b.bmiHeader = {sizeof(BITMAPINFOHEADER), s.cx, -s.cy, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    HBITMAP next = CreateDIBSection(tools->dc, &b, DIB_RGB_COLORS, &tools->bits, nullptr, 0);
    SelectObject(tools->dc, next);
    if (tools->bitmap) DeleteObject(tools->bitmap);
    tools->bitmap = next;
    tools->size = s;
  }
  RECT r{0, 0, tools->size.cx, tools->size.cy};
  tools->t->BindDC(tools->dc, &r);
  tools->t->SetDpi(96 * scale, 96 * scale);
  tools->t->BeginDraw();
  tools->t->SetTransform(D2D1::Matrix3x2F::Identity());
  tools->t->Clear(D2D1::ColorF(0, 0));
}
bool Canvas::end() {
  HRESULT done = tools->t->EndDraw();
#ifdef DEBUG
  if (FAILED(done)) printf("draw failed %lx\n", done), fflush(stdout);
#endif
  if (done == HRESULT(D2DERR_RECREATE_TARGET)) {
    tools->t.Reset();
    tools->ink.Reset();
    tools->body.Reset();
    return false;
  }
  return true;
}
SIZE drawn(const Canvas &c) {
  return c.tools->size;
}
void put(const Canvas &c, HWND w, POINT at, float opacity) {
  POINT zero{};
  BLENDFUNCTION b{AC_SRC_OVER, 0, BYTE(std::lround(opacity * 255)), AC_SRC_ALPHA};
  UpdateLayeredWindow(w, nullptr, &at, &c.tools->size, c.tools->dc, &zero, 0, &b, ULW_ALPHA);
}
void Canvas::release() {
  tools->t.Reset();
  tools->ink.Reset();
  tools->body.Reset();
  tools->bodyOf = {};
  if (tools->dc) DeleteDC(tools->dc);
  if (tools->bitmap) DeleteObject(tools->bitmap);
  tools->dc = nullptr;
  tools->bitmap = nullptr;
  tools->bits = nullptr;
  tools->size = {};
}
Pic Canvas::shown() const {
  Pic p;
  if (tools->bits) {
    p.w = tools->size.cx;
    p.h = tools->size.cy;
    p.px.assign((uint32_t *)tools->bits, (uint32_t *)tools->bits + size_t(p.w) * size_t(p.h));
  }
  return p;
}

void Canvas::round(Box b, float k, Color c, bool line) {
  tools->ink->SetColor(C(c));
  if (line) {
    b = {b.x + .5f, b.y + .5f, b.w - 1, b.h - 1};
    tools->t->DrawRoundedRectangle({R(b), k - .5f, k - .5f}, tools->ink.Get(), 1);
  } else
    tools->t->FillRoundedRectangle({R(b), k, k}, tools->ink.Get());
}
/// The same outline as on the Mac: hanging from the edge of the screen it flares out, under the
/// icon it is rounded like a menu.
Com<ID2D1Geometry> Canvas::Tools::shape(Box b, bool under) {
  Com<ID2D1PathGeometry> g;
  Com<ID2D1GeometrySink> s;
  d2d->CreatePathGeometry(&g);
  g->Open(&s);
  float k = std::min(under ? 18.f : 26.f, b.h / 2), i = k * .36f, x = under ? -k : 9,
        y = std::fabs(x), l = b.x, r = b.right(), t = b.y, z = b.bottom();
  s->BeginFigure({l - x, t}, D2D1_FIGURE_BEGIN_FILLED);
  s->AddBezier({{l - x * .36f, t}, {l, t + y * .36f}, {l, t + y}});
  s->AddLine({l, z - k});
  s->AddBezier({{l, z - i}, {l + i, z}, {l + k, z}});
  s->AddLine({r - k, z});
  s->AddBezier({{r - i, z}, {r, z - i}, {r, z - k}});
  s->AddLine({r, t + y});
  s->AddBezier({{r, t + y * .36f}, {r + x * .36f, t}, {r + x, t}});
  s->EndFigure(D2D1_FIGURE_END_CLOSED);
  s->Close();
  return g;
}
void Canvas::body(Box b, bool under, float opacity) {
  auto paint = [&](ID2D1RenderTarget *t) {
    auto shadow = [&] {
      for (int i = 12; i--;) {  // a soft shadow, a little lower than the shape
        float d = float(i) * 1.7f;
        Box s{b.x - d + 3, b.y + (under ? 10 - d : -30), b.w + 2 * d - 6,
              b.h + (under ? 2 * d - 6 : 30 + 6 + d)};
        tools->ink->SetColor({0, 0, 0, .034f * opacity});
        t->FillRoundedRectangle({R(s), 20 + d, 20 + d}, tools->ink.Get());
      }
    };
    // the black covers the middle, so the shadow is only drawn around it: without a GPU that counts
    constexpr float k = 26, away = 10000;  // k: the widest corner of the shape
    float l = b.x + k, r = b.right() - k, top = b.y + k, z = b.bottom() - k;
    if (l < r && top < z)
      for (D2D1_RECT_F part :
           {D2D1_RECT_F{-away, -away, away, top}, D2D1_RECT_F{-away, z, away, away},
            D2D1_RECT_F{-away, top, l, z}, D2D1_RECT_F{r, top, away, z}}) {
        t->PushAxisAlignedClip(part, D2D1_ANTIALIAS_MODE_ALIASED);
        shadow();
        t->PopAxisAlignedClip();
      }
    else
      shadow();
    tools->ink->SetColor({0, 0, 0, 1});
    t->FillGeometry(tools->shape(b, under).Get(), tools->ink.Get());
  };
  // On its way it is another one every time, and is drawn straight away. The second time it is the
  // same, it is kept as a picture.
  std::array<float, 9> of{b.x,
                          b.y,
                          b.w,
                          b.h,
                          float(under),
                          opacity,
                          scale,
                          float(tools->size.cx),
                          float(tools->size.cy)};
  if (of != tools->bodyOf) {
    tools->bodyOf = of;
    tools->body.Reset();
    return paint(tools->t.Get());
  }
  if (!tools->body) {
    Com<ID2D1BitmapRenderTarget> own;
    if (SUCCEEDED(tools->t->CreateCompatibleRenderTarget(&own))) {
      own->BeginDraw();
      own->Clear(D2D1::ColorF(0, 0));
      paint(own.Get());
      if (SUCCEEDED(own->EndDraw())) own->GetBitmap(&tools->body);
    }
    if (!tools->body) return paint(tools->t.Get());
  }
  auto size = tools->body->GetSize();
  tools->t->DrawBitmap(tools->body.Get(), {0, 0, size.width, size.height}, 1,
                       D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR);
}
void Canvas::clipBody(Box b, bool under, float opacity) {
  auto g = tools->shape(b, under);
  tools->t->PushLayer(
      D2D1::LayerParameters(D2D1::InfiniteRect(), g.Get(), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                            D2D1::IdentityMatrix(), opacity),
      nullptr);
  tools->clips.push_back(true);
}
void Canvas::clip(Box b) {
  tools->t->PushAxisAlignedClip(R(b), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
  tools->clips.push_back(false);
}
/// In the wrong order Windows throws the whole picture away, and Wine does not.
void Canvas::unclip() {
  tools->clips.back() ? tools->t->PopLayer() : tools->t->PopAxisAlignedClip();
  tools->clips.pop_back();
}

/// Null when Windows cannot make it.
Com<IDWriteTextLayout> Canvas::Tools::layout(const Wide &w, float width, float height, float pt,
                                             int weight, bool wrap) {
  Com<IDWriteTextLayout> l;
  auto &f = formats[{int(pt * 10), weight}];
  if (!f)
    dw->CreateTextFormat(L"Shlorp UI", fonts.Get(), DWRITE_FONT_WEIGHT(weight),
                         DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, pt, L"", &f);
  if (f) dw->CreateTextLayout(w.c_str(), UINT32(w.size()), f.Get(), width, height, &l);
  if (!l) return l;
  l->SetTypography(tnum.Get(), {0, UINT32(w.size())});
  l->SetWordWrapping(wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
  if (wrap) l->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, pt * 1.4f, pt * 1.1f);
  return l;
}
float Canvas::tall(const Bytes &s, float width, float pt) {
  tools->setup();
  auto l = tools->layout(wide(s), width, 100'000, pt, 400, true);
  DWRITE_TEXT_METRICS m{};
  if (l) l->GetMetrics(&m);
  return m.height;
}
float Canvas::text(const Bytes &s, Box b, float pt, int weight, Color c, Align align, bool wrap,
                   float tracking) {
  Wide w = wide(s);
  auto l = tools->layout(w, b.w, b.h, pt, weight, wrap);
  if (!l) return 0;
  l->SetTextAlignment(align == left     ? DWRITE_TEXT_ALIGNMENT_LEADING
                      : align == center ? DWRITE_TEXT_ALIGNMENT_CENTER
                                        : DWRITE_TEXT_ALIGNMENT_TRAILING);
  if (!wrap) {
    DWRITE_TRIMMING cut{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
    Com<IDWriteInlineObject> dots;
    tools->dw->CreateEllipsisTrimmingSign(l.Get(), &dots);
    l->SetTrimming(&cut, dots.Get());
    l->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
  }
  if (tracking)
    if (Com<IDWriteTextLayout1> one; SUCCEEDED(l.As(&one)))
      one->SetCharacterSpacing(0, tracking, 0, {0, UINT32(w.size())});
  tools->ink->SetColor(C(c));
  tools->t->DrawTextLayout({b.x, b.y}, l.Get(), tools->ink.Get(),
                           D2D1_DRAW_TEXT_OPTIONS_CLIP | D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
  DWRITE_TEXT_METRICS m{};
  l->GetMetrics(&m);
  return m.widthIncludingTrailingWhitespace;
}

#include "icons.h"
static void draw(ID2D1GeometrySink *s, const char *p) {
  auto num = [&] {
    char *e;
    float v = strtof(p, &e);
    p = e;
    return v;
  };
  auto at = [&] {
    float x = num();
    return D2D1_POINT_2F{x, num()};
  };
  while (char c = *p++)
    switch (c) {
      case 'M':
        s->BeginFigure(at(), D2D1_FIGURE_BEGIN_FILLED);
        break;
      case 'L':
        s->AddLine(at());
        break;
      case 'C': {
        auto a = at(), b = at();
        s->AddBezier({a, b, at()});
        break;
      }
      case 'Z':
        s->EndFigure(D2D1_FIGURE_END_CLOSED);
        break;
    }
}
void Canvas::icon(Icon i, float x, float y, float s, Color c) {
  auto &g = tools->icons[i];
  if (!g) {
    tools->d2d->CreatePathGeometry(&g);
    Com<ID2D1GeometrySink> k;
    g->Open(&k);
    k->SetFillMode(D2D1_FILL_MODE_WINDING);
    draw(k.Get(), paths[int(i)]);
    k->Close();
  }
  D2D1_MATRIX_3X2_F was;
  tools->t->GetTransform(&was);
  tools->t->SetTransform(D2D1::Matrix3x2F::Scale(s / 256, s / 256) *
                         D2D1::Matrix3x2F::Translation(x, y) *
                         *D2D1::Matrix3x2F::ReinterpretBaseType(&was));
  tools->ink->SetColor(C(c));
  tools->t->FillGeometry(g.Get(), tools->ink.Get());
  tools->t->SetTransform(was);
}
void Canvas::pic(const Pic &p, Box b, float k, bool sharp) {
  if (!p.w) return;
  Com<ID2D1Bitmap> m;
  auto props = D2D1::BitmapProperties(
      D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
  if (FAILED(tools->t->CreateBitmap({UINT(p.w), UINT(p.h)}, p.px.data(), UINT(p.w) * 4, props, &m)))
    return;
  if (!k)
    return tools->t->DrawBitmap(m.Get(), R(b), 1,
                                sharp ? D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR
                                      : D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
  Com<ID2D1BitmapBrush> brush;
  tools->t->CreateBitmapBrush(m.Get(), &brush);
  if (!brush) return;
  brush->SetInterpolationMode(D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
  brush->SetTransform(D2D1::Matrix3x2F::Scale(b.w / float(p.w), b.h / float(p.h)) *
                      D2D1::Matrix3x2F::Translation(b.x, b.y));
  tools->t->FillRoundedRectangle({R(b), k, k}, brush.Get());
}
void Canvas::fade(Box b, bool under, float from) {
  Com<ID2D1GradientStopCollection> stops;
  Com<ID2D1LinearGradientBrush> g;
  D2D1_GRADIENT_STOP two[] = {{0, {0, 0, 0, 0}}, {1, {0, 0, 0, 1}}};
  tools->t->CreateGradientStopCollection(two, 2, &stops);
  tools->t->CreateLinearGradientBrush(
      D2D1::LinearGradientBrushProperties({0, from}, {0, b.bottom()}), stops.Get(), &g);
  clip({b.x, from, b.w, b.bottom() - from});
  tools->t->FillGeometry(tools->shape(b, under).Get(), g.Get());
  unclip();
}
void Canvas::press(Box b, bool on) {
  tools->t->SetTransform(on ? D2D1::Matrix3x2F::Scale(.97f, .97f, {b.x + b.w / 2, b.y + b.h / 2})
                            : D2D1::Matrix3x2F::Identity());
}
