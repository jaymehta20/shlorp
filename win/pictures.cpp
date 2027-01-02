#include "win.h"
#include <shlwapi.h>
static IWICImagingFactory *wic() {  // one per thread that asks: background threads come and go
  thread_local Com<IWICImagingFactory> f;
  if (!f) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f));
  }
  return f.Get();
}
static Com<IWICBitmapSource> open(const char *data, size_t size) {
  Com<IWICStream> s;
  Com<IWICBitmapDecoder> d;
  Com<IWICBitmapFrameDecode> f;
  auto w = wic();
  if (!w || FAILED(w->CreateStream(&s)) ||
      FAILED(s->InitializeFromMemory((BYTE *)data, DWORD(size))) ||
      FAILED(w->CreateDecoderFromStream(s.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &d)) ||
      FAILED(d->GetFrame(0, &f)))
    return nullptr;
  Com<IWICBitmapSource> out = f;
  Com<IWICMetadataQueryReader> m;
  if (SUCCEEDED(f->GetMetadataQueryReader(&m))) {  // photos lie on their side and say so
    PROPVARIANT v;
    PropVariantInit(&v);
    if (SUCCEEDED(m->GetMetadataByName(L"/app1/ifd/{ushort=274}", &v)) && v.vt == VT_UI2 &&
        v.uiVal > 1 && v.uiVal < 9) {
      static const int turn[] = {0,
                                 0,
                                 WICBitmapTransformFlipHorizontal,
                                 WICBitmapTransformRotate180,
                                 WICBitmapTransformFlipVertical,
                                 WICBitmapTransformRotate90 | WICBitmapTransformFlipHorizontal,
                                 WICBitmapTransformRotate90,
                                 WICBitmapTransformRotate270 | WICBitmapTransformFlipHorizontal,
                                 WICBitmapTransformRotate270};
      Com<IWICBitmap> all;
      Com<IWICBitmapFlipRotator> r;
      if (SUCCEEDED(w->CreateBitmapFromSource(out.Get(), WICBitmapCacheOnLoad, &all)) &&
          SUCCEEDED(w->CreateBitmapFlipRotator(&r)) &&
          SUCCEEDED(r->Initialize(all.Get(), WICBitmapTransformOptions(turn[v.uiVal]))))
        out = r;
    }
    PropVariantClear(&v);
  }
  return out;
}
/// Only the start of it is read.
bool readable(const char *data, size_t size) {
  Com<IWICStream> s;
  Com<IWICBitmapDecoder> d;
  Com<IWICBitmapFrameDecode> f;
  auto w = wic();
  return w && SUCCEEDED(w->CreateStream(&s)) &&
         SUCCEEDED(s->InitializeFromMemory((BYTE *)data, DWORD(size))) &&
         SUCCEEDED(
             w->CreateDecoderFromStream(s.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &d)) &&
         SUCCEEDED(d->GetFrame(0, &f));
}
static Pic pixels(IWICBitmapSource *s, REFWICPixelFormatGUID format) {
  Com<IWICFormatConverter> c;
  UINT w, h;
  Pic p;
  if (FAILED(wic()->CreateFormatConverter(&c)) ||
      FAILED(c->Initialize(s, format, WICBitmapDitherTypeNone, nullptr, 0,
                           WICBitmapPaletteTypeCustom)) ||
      FAILED(c->GetSize(&w, &h)) || !w || !h || uint64_t(w) * h > 200'000'000)
    return p;
  p.px.resize(size_t(w) * h);
  if (FAILED(c->CopyPixels(nullptr, w * 4, UINT(p.px.size() * 4), (BYTE *)p.px.data()))) return {};
  p.w = int(w);
  p.h = int(h);
  return p;
}
static Com<IWICBitmapSource> scaled(IWICBitmapSource *s, UINT w, UINT h) {
  Com<IWICBitmapScaler> z;
  if (FAILED(wic()->CreateBitmapScaler(&z)) ||
      FAILED(z->Initialize(s, w, h, WICBitmapInterpolationModeFant)))
    return nullptr;
  return z;
}
Pic decode(const char *data, size_t size, int square, int mostW, int mostH) {
  auto s = open(data, size);
  UINT w, h;
  if (!s || FAILED(s->GetSize(&w, &h)) || !w || !h) return {};
  if (square) {
    double k = double(square) / std::min(w, h);
    UINT a = std::max<UINT>(UINT(square), UINT(w * k + .5)),
         b = std::max<UINT>(UINT(square), UINT(h * k + .5));
    Com<IWICBitmapClipper> c;
    WICRect r{int(a - UINT(square)) / 2, int(b - UINT(square)) / 2, square, square};
    s = scaled(s.Get(), a, b);
    if (!s || FAILED(wic()->CreateBitmapClipper(&c)) || FAILED(c->Initialize(s.Get(), &r)))
      return {};
    s = c;
  } else if (double k = std::min(double(mostW) / w, double(mostH) / h); k > 0 && k < 1) {
    s = scaled(s.Get(), std::max(1u, UINT(w * k)), std::max(1u, UINT(h * k)));
    if (!s) return {};
  }
  Pic p = pixels(s.Get(), GUID_WICPixelFormat32bppPBGRA);
  p.fullW = int(w);
  p.fullH = int(h);
  return p;
}
static Bytes png(IWICBitmapSource *s) {
  Com<IStream> out;
  out.Attach(SHCreateMemStream(nullptr, 0));
  Com<IWICBitmapEncoder> e;
  Com<IWICBitmapFrameEncode> f;
  if (!out || FAILED(wic()->CreateEncoder(GUID_ContainerFormatPng, nullptr, &e)) ||
      FAILED(e->Initialize(out.Get(), WICBitmapEncoderNoCache)) ||
      FAILED(e->CreateNewFrame(&f, nullptr)) || FAILED(f->Initialize(nullptr)) ||
      FAILED(f->WriteSource(s, nullptr)) || FAILED(f->Commit()) || FAILED(e->Commit()))
    return "";
  STATSTG st{};
  out->Stat(&st, STATFLAG_NONAME);
  Bytes b(size_t(st.cbSize.QuadPart), 0);
  ULONG n = 0;
  out->Seek({}, STREAM_SEEK_SET, nullptr);
  out->Read(b.data(), ULONG(b.size()), &n);
  return n == b.size() ? b : "";
}
Bytes encodePng(const Bytes &image) {
  auto s = open(image.data(), image.size());
  return s ? png(s.Get()) : "";
}
Bytes encodePng(const Pic &p) {
  Com<IWICBitmap> b;
  return p.w && SUCCEEDED(wic()->CreateBitmapFromMemory(
                    UINT(p.w), UINT(p.h), GUID_WICPixelFormat32bppPBGRA, UINT(p.w) * 4,
                    UINT(p.px.size() * 4), (BYTE *)p.px.data(), &b))
             ? png(b.Get())
             : "";
}
Bytes asDib(const Bytes &image) {
  auto s = open(image.data(), image.size());
  if (!s) return "";
  Pic p = pixels(s.Get(), GUID_WICPixelFormat32bppBGRA);
  if (!p.w) return "";
  BITMAPINFOHEADER h{};
  h.biSize = sizeof h;
  h.biWidth = p.w;
  h.biHeight = p.h;
  h.biPlanes = 1;
  h.biBitCount = 32;
  h.biSizeImage = DWORD(p.px.size() * 4);
  Bytes out((char *)&h, sizeof h);
  out.reserve(sizeof h + p.px.size() * 4);
  for (int y = p.h;
       y--;) {  // bottom up, see-through parts on white: most apps ignore the fourth byte
    uint32_t *row = &p.px[size_t(y) * size_t(p.w)];
    for (int x = 0; x < p.w; x++)
      if (uint32_t c = row[x], a = c >> 24; a < 255) {
        auto m = [&](int k) { return (((c >> k) & 255) * a + 255 * (255 - a)) / 255 << k; };
        row[x] = 0xFF000000 | m(0) | m(8) | m(16);
      }
    out.append((char *)row, size_t(p.w) * 4);
  }
  return out;
}
