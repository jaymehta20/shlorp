#include "draw.h"
#include <cmath>
static D2D1_RECT_F R(Box b) {
  return {b.x, b.y, b.right(), b.bottom()};
}
static D2D1_COLOR_F C(Color c) {
  return {c.r, c.g, c.b, c.a};
}

void Canvas::setup() {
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
  setup();
  if (!t) {
    auto p = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96);
    d2d->CreateDCRenderTarget(&p, &t);
    t->CreateSolidColorBrush(D2D1::ColorF(0), &ink);
    t->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
  }
  SIZE s{int(std::ceil(w * scale)), int(std::ceil(h * scale))};
  if (!dc || s.cx != size.cx || s.cy != size.cy) {
    if (!dc) dc = CreateCompatibleDC(nullptr);
    BITMAPINFO b{};
    b.bmiHeader = {sizeof(BITMAPINFOHEADER), s.cx, -s.cy, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    HBITMAP next = CreateDIBSection(dc, &b, DIB_RGB_COLORS, &bits, nullptr, 0);
    SelectObject(dc, next);
    if (bitmap) DeleteObject(bitmap);
    bitmap = next;
    size = s;
  }
  RECT r{0, 0, size.cx, size.cy};
  t->BindDC(dc, &r);
  t->SetDpi(96 * scale, 96 * scale);
  t->BeginDraw();
  t->SetTransform(D2D1::Matrix3x2F::Identity());
  t->Clear(D2D1::ColorF(0, 0));
}
void Canvas::end(HWND w, POINT at, float opacity) {
  HRESULT done = t->EndDraw();
#ifdef DEBUG
  if (FAILED(done)) printf("draw failed %lx\n", done), fflush(stdout);
#endif
  if (done == HRESULT(D2DERR_RECREATE_TARGET)) {
    t.Reset();
    ink.Reset();
    return;
  }
  POINT zero{};
  BLENDFUNCTION b{AC_SRC_OVER, 0, BYTE(std::lround(opacity * 255)), AC_SRC_ALPHA};
  UpdateLayeredWindow(w, nullptr, &at, &size, dc, &zero, 0, &b, ULW_ALPHA);
}
void Canvas::release() {
  t.Reset();
  ink.Reset();
  if (dc) DeleteDC(dc);
  if (bitmap) DeleteObject(bitmap);
  dc = nullptr;
  bitmap = nullptr;
  bits = nullptr;
  size = {};
}
Pic Canvas::shown() const {
  Pic p;
  if (bits) {
    p.w = size.cx;
    p.h = size.cy;
    p.px.assign((uint32_t *)bits, (uint32_t *)bits + size_t(p.w) * size_t(p.h));
  }
  return p;
}

void Canvas::round(Box b, float k, Color c, bool line) {
  ink->SetColor(C(c));
  if (line) {
    b = {b.x + .5f, b.y + .5f, b.w - 1, b.h - 1};
    t->DrawRoundedRectangle({R(b), k - .5f, k - .5f}, ink.Get(), 1);
  } else
    t->FillRoundedRectangle({R(b), k, k}, ink.Get());
}
/// The same outline as on the Mac: hanging from the edge of the screen it flares out, under the
/// icon it is rounded like a menu.
Com<ID2D1Geometry> Canvas::shape(Box b, bool under) {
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
  for (int i = 12; i--;) {  // a soft shadow, a little lower than the shape
    float d = float(i) * 1.7f;
    Box s{b.x - d + 3, b.y + (under ? 10 - d : -30), b.w + 2 * d - 6,
          b.h + (under ? 2 * d - 6 : 30 + 6 + d)};
    round(s, 20 + d, {0, 0, 0, .034f * opacity});
  }
  ink->SetColor({0, 0, 0, 1});
  t->FillGeometry(shape(b, under).Get(), ink.Get());
}
void Canvas::clipBody(Box b, bool under, float opacity) {
  auto g = shape(b, under);
  t->PushLayer(
      D2D1::LayerParameters(D2D1::InfiniteRect(), g.Get(), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE,
                            D2D1::IdentityMatrix(), opacity),
      nullptr);
  clips.push_back(true);
}
void Canvas::clip(Box b) {
  t->PushAxisAlignedClip(R(b), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
  clips.push_back(false);
}
/// In the wrong order Windows throws the whole picture away, and Wine does not.
void Canvas::unclip() {
  clips.back() ? t->PopLayer() : t->PopAxisAlignedClip();
  clips.pop_back();
}

float Canvas::text(const Bytes &s, Box b, float pt, int weight, Color c, Align align, bool wrap,
                   float tracking) {
  auto &f = formats[{int(pt * 10), weight}];
  if (!f) {
    dw->CreateTextFormat(L"Shlorp UI", fonts.Get(), DWRITE_FONT_WEIGHT(weight),
                         DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, pt, L"", &f);
    if (!f) return 0;
  }
  Wide w = wide(s);
  Com<IDWriteTextLayout> l;
  dw->CreateTextLayout(w.c_str(), UINT32(w.size()), f.Get(), b.w, b.h, &l);
  if (!l) return 0;
  DWRITE_TEXT_RANGE all{0, UINT32(w.size())};
  l->SetTypography(tnum.Get(), all);
  l->SetWordWrapping(wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
  l->SetTextAlignment(align == left     ? DWRITE_TEXT_ALIGNMENT_LEADING
                      : align == center ? DWRITE_TEXT_ALIGNMENT_CENTER
                                        : DWRITE_TEXT_ALIGNMENT_TRAILING);
  if (!wrap) {
    DWRITE_TRIMMING cut{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
    Com<IDWriteInlineObject> dots;
    dw->CreateEllipsisTrimmingSign(f.Get(), &dots);
    l->SetTrimming(&cut, dots.Get());
    l->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
  } else
    l->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, pt * 1.4f, pt * 1.1f);
  if (tracking)
    if (Com<IDWriteTextLayout1> one; SUCCEEDED(l.As(&one)))
      one->SetCharacterSpacing(0, tracking, 0, all);
  ink->SetColor(C(c));
  t->DrawTextLayout({b.x, b.y}, l.Get(), ink.Get(),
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
  auto &g = icons[i];
  if (!g) {
    d2d->CreatePathGeometry(&g);
    Com<ID2D1GeometrySink> k;
    g->Open(&k);
    k->SetFillMode(D2D1_FILL_MODE_WINDING);
    draw(k.Get(), paths[int(i)]);
    k->Close();
  }
  D2D1_MATRIX_3X2_F was;
  t->GetTransform(&was);
  t->SetTransform(D2D1::Matrix3x2F::Scale(s / 256, s / 256) * D2D1::Matrix3x2F::Translation(x, y) *
                  *D2D1::Matrix3x2F::ReinterpretBaseType(&was));
  ink->SetColor(C(c));
  t->FillGeometry(g.Get(), ink.Get());
  t->SetTransform(was);
}
void Canvas::pic(const Pic &p, Box b, float k, bool sharp) {
  if (!p.w) return;
  Com<ID2D1Bitmap> m;
  auto props = D2D1::BitmapProperties(
      D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
  if (FAILED(t->CreateBitmap({UINT(p.w), UINT(p.h)}, p.px.data(), UINT(p.w) * 4, props, &m)))
    return;
  if (!k)
    return t->DrawBitmap(m.Get(), R(b), 1,
                         sharp ? D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR
                               : D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
  Com<ID2D1BitmapBrush> brush;
  t->CreateBitmapBrush(m.Get(), &brush);
  if (!brush) return;
  brush->SetInterpolationMode(D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
  brush->SetTransform(D2D1::Matrix3x2F::Scale(b.w / float(p.w), b.h / float(p.h)) *
                      D2D1::Matrix3x2F::Translation(b.x, b.y));
  t->FillRoundedRectangle({R(b), k, k}, brush.Get());
}
void Canvas::fade(Box b, bool under, float from) {
  Com<ID2D1GradientStopCollection> stops;
  Com<ID2D1LinearGradientBrush> g;
  D2D1_GRADIENT_STOP two[] = {{0, {0, 0, 0, 0}}, {1, {0, 0, 0, 1}}};
  t->CreateGradientStopCollection(two, 2, &stops);
  t->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({0, from}, {0, b.bottom()}),
                               stops.Get(), &g);
  clip({b.x, from, b.w, b.bottom() - from});
  t->FillGeometry(shape(b, under).Get(), g.Get());
  unclip();
}
void Canvas::press(Box b, bool on) {
  t->SetTransform(on ? D2D1::Matrix3x2F::Scale(.97f, .97f, {b.x + b.w / 2, b.y + b.h / 2})
                     : D2D1::Matrix3x2F::Identity());
}
