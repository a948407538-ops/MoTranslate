#include "bands.hpp"
#include <d2d1.h>
#include <dwrite.h>
#include <map>
#include <stdexcept>
#include <wincodec.h>

namespace {
using namespace bands;
void check(HRESULT hr) {
  if (FAILED(hr))
    throw std::runtime_error("Text rendering failed (HRESULT " +
                             std::to_string(hr) + ")");
}
template <class T> struct Com {
  T *p = nullptr;
  Com() = default;
  Com(const Com &) = delete;
  Com &operator=(const Com &) = delete;
  ~Com() {
    if (p)
      p->Release();
  }
  T *operator->() const { return p; }
};
struct Choice {
  Box box{};
  int fs = 0, stroke = 0;
  bool light = true;
  DWRITE_TEXT_ALIGNMENT align = DWRITE_TEXT_ALIGNMENT_LEADING;
  double score = 1e10;
  int wrapWidth = 0;
};
int lineStep(int fs) { return int(std::ceil(fs * 1.36)); }

struct Painter {
  Com<IDWriteFactory> write;
  Com<ID2D1Factory> draw;
  Com<IWICImagingFactory> wic;
  std::map<int, Com<IDWriteTextFormat>> formats;
  Painter() {
    check(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,
                              __uuidof(IDWriteFactory),
                              reinterpret_cast<IUnknown **>(&write.p)));
    check(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,
                            __uuidof(ID2D1Factory), nullptr,
                            reinterpret_cast<void **>(&draw.p)));
    check(CoCreateInstance(CLSID_WICImagingFactory, nullptr,
                           CLSCTX_INPROC_SERVER, IID_IWICImagingFactory,
                           reinterpret_cast<void **>(&wic.p)));
  }
  void layout(Com<IDWriteTextLayout> &out, const std::wstring &text, int fs,
              int width) {
    auto &f = formats[fs];
    if (!f.p) {
      check(write->CreateTextFormat(
          L"Microsoft YaHei", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
          DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, float(fs),
          L"zh-CN", &f.p));
      check(f->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM,
                              float(lineStep(fs)),
                              float(std::round(fs * 1.04))));
    }
    // DirectWrite's line breaking keeps Latin words together, applies CJK
    // punctuation rules and handles UTF-16 clusters without splitting pairs.
    check(write->CreateTextLayout(text.data(), UINT32(text.size()), f.p,
                                  float(width), 1000000.f, &out.p));
    for (UINT32 i = 0; i < text.size();) {
      UINT32 start = i, cp = text[i++];
      if (cp >= 0xd800 && cp <= 0xdbff && i < text.size() &&
          text[i] >= 0xdc00 && text[i] <= 0xdfff)
        cp = 0x10000 + ((cp - 0xd800) << 10) + (text[i++] - 0xdc00);
      const wchar_t *font = nullptr;
      if ((cp >= 0x2070 && cp <= 0x22ff) || (cp >= 0x1d400 && cp <= 0x1d7ff) ||
          (cp >= 0x2a00 && cp <= 0x2aff))
        font = L"Cambria Math";
      else if (cp >= 0x1f300 && cp <= 0x1faff)
        font = L"Segoe UI Emoji";
      if (font)
        check(
            out->SetFontFamilyName(font, DWRITE_TEXT_RANGE{start, i - start}));
    }
  }
  // Rasterize grayscale coverage, not ClearType RGB. Only glyph-sized tiles
  // need a WIC surface, even for very tall scrollable translation panels.
  static uint32_t over(uint32_t dest, uint32_t rgb, unsigned alpha) {
    if (!alpha)
      return dest;
    if (alpha == 255)
      return 0xff000000u | rgb;
    unsigned inv = 255 - alpha;
    auto channel = [=](int bit) {
      return (((rgb >> bit & 255) * alpha + (dest >> bit & 255) * inv + 127) /
              255)
             << bit;
    };
    return ((alpha + ((dest >> 24) * inv + 127) / 255) << 24) | channel(16) |
           channel(8) | channel(0);
  }
  void paint(Image &dst, const std::wstring &text, const Choice &c) {
    Box b = c.box;
    int pad = std::min(3, (b.w() - 1) / 2);
    Com<IDWriteTextLayout> lines;
    // Reuse the measured wrap width, otherwise trailing spaces or CJK
    // punctuation can force an extra line in the tightly cropped box.
    int inner = b.w() - 2 * pad, wrap = c.wrapWidth ? c.wrapWidth : inner;
    int offset =
        c.align == DWRITE_TEXT_ALIGNMENT_CENTER
            ? (wrap - inner) / 2
            : (c.align == DWRITE_TEXT_ALIGNMENT_TRAILING ? wrap - inner : 0);
    layout(lines, text, c.fs, wrap);
    check(lines->SetTextAlignment(c.align));
    constexpr int tile = 1024;
    for (int y = 0; y < b.h(); y += tile)
      for (int x = 0; x < b.w(); x += tile) {
        int tw = std::min(tile, b.w() - x), th = std::min(tile, b.h() - y);
        int s = c.stroke, W = tw + 2 * s, H = th + 2 * s;
        Com<IWICBitmap> bitmap;
        check(wic->CreateBitmap(W, H, GUID_WICPixelFormat32bppPBGRA,
                                WICBitmapCacheOnLoad, &bitmap.p));
        {
          Com<ID2D1RenderTarget> rt;
          auto props = D2D1::RenderTargetProperties(
              D2D1_RENDER_TARGET_TYPE_SOFTWARE,
              D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                                D2D1_ALPHA_MODE_PREMULTIPLIED),
              96, 96);
          check(draw->CreateWicBitmapRenderTarget(bitmap.p, props, &rt.p));
          Com<ID2D1SolidColorBrush> brush;
          check(rt->CreateSolidColorBrush(D2D1::ColorF(1.f, 1.f, 1.f, 1.f),
                                          &brush.p));
          rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
          rt->BeginDraw();
          rt->Clear(D2D1::ColorF(0.f, 0.f, 0.f, 0.f));
          rt->DrawTextLayout(
              D2D1::Point2F(float(pad + s - x - offset), float(1 + s - y)),
              lines.p, brush.p);
          check(rt->EndDraw());
        }
        std::vector<uint32_t> mask(size_t(W) * H);
        check(bitmap->CopyPixels(nullptr, UINT(W * 4), UINT(mask.size() * 4),
                                 reinterpret_cast<BYTE *>(mask.data())));
        for (int v = 0; v < th; ++v) {
          auto target =
              dst.pixels.data() + size_t(b.t + y + v) * dst.w + b.l + x;
          for (int u = 0; u < tw; ++u) {
            auto a = mask.data() + (v + s) * W + u + s;
            unsigned fg = *a >> 24, outline = 0;
            if (s && fg < 255) {
              for (int j = -s; j <= s; ++j)
                for (int i = -s; i <= s; ++i)
                  if (i * i + j * j <= s * s + 1)
                    outline = std::max(outline, unsigned(a[j * W + i] >> 24));
            }
            if (outline)
              target[u] =
                  over(target[u], c.light ? 0x0c0c0c : 0xfcfcfc, outline);
            if (fg)
              target[u] = over(target[u], c.light ? 0xfff8e4 : 0x0f1218, fg);
          }
        }
      }
  }
};

// Reject occupied paper even when an icon/formula accounts for only a tiny
// fraction of a long translation. Other backgrounds use density and variance.
bool inspect(const Gray &gray, Choice &c, bool paragraph, bool vertical,
             bool edge, bool transparent) {
  Box b = c.box;
  int dark = 0, edges = 0;
  int64_t sum = 0, sq = 0;
  std::array<int, 256> hist{};
  bool separator = false;
  for (int y = b.t; y < b.b; ++y) {
    auto row = gray.row(y);
    int line = 0;
    for (int x = b.l; x < b.r; ++x) {
      int g = row[x];
      line += g;
      sq += g * g;
      dark += g < 155;
      if (x > b.l)
        edges += std::abs(g - row[x - 1]) > 35;
      if (paragraph)
        ++hist[g];
    }
    sum += line;
    separator |= line > 65 * b.w();
  }
  int area = b.w() * b.h();
  double mean = double(sum) / area,
         noise = std::sqrt(std::max(0., double(sq) / area - mean * mean));
  double density = double(edges) / ((b.w() - 1) * b.h());
  if (density > .28 || (mean > 210 && dark > 3))
    return false;
  if (paragraph) {
    if (density > .06 || noise > 36)
      return false;
    int m = 0, count = hist[0];
    while (count * 2 < area && m < 255)
      count += hist[++m];
    if (std::accumulate(hist.begin() + std::max(0, m - 35),
                        hist.begin() + std::min(256, m + 36), 0) < area - 5)
      return false;
  }
  c.light = mean < 135;
  c.stroke = transparent ? 2
                         : ((mean > 210 && noise < 12)
                                ? 0
                                : ((noise > 24 || density > .06) ? 2 : 1));
  c.score += density * 115 + noise * .22;
  if (edge && vertical && separator)
    c.score += 28;
  if (!vertical && b.w() > 40) {
    int top = std::max(0, b.t - 50), bottom = std::min(gray.h, b.b + 50),
        dividers = 0;
    for (int x = b.l; x < b.r; ++x) {
      int bright = 0;
      for (int y = top; y < bottom; ++y)
        bright += gray.row(y)[x] > 218;
      if (bright > (bottom - top) * .48 && ++dividers >= 3) {
        c.score += 120;
        break;
      }
    }
  }
  return true;
}

Choice pick(Painter &painter, const Gray &g, const Boxes &blocked,
            const Entry &e, Box p, bool transparent, bool fine) {
  int W = g.w, H = g.h, base = std::clamp(p.h(), 13, 24);
  bool paragraph = e.text.size() > 24 && !(fine && e.text.size() <= 36 &&
                                           p.h() < std::max(36., H * .045));
  bool right = fine && p.l > .78 * W && p.r > .96 * W,
       edge = p.r > .94 * W && !paragraph;
  if (right || (fine && !paragraph && e.text.size() > 5 && p.w() < W * .13))
    base = std::min(16, base);
  auto align = right ? DWRITE_TEXT_ALIGNMENT_TRAILING
                     : (paragraph ? DWRITE_TEXT_ALIGNMENT_LEADING
                                  : DWRITE_TEXT_ALIGNMENT_CENTER);
  std::string order = "BARL";
  auto idx = order.find(e.side);
  if (idx != std::string::npos)
    std::rotate(order.begin(), order.begin() + idx, order.begin() + idx + 1);
  char pref = order.front();
  Counts sizes{base, std::max(11, rnd(.9 * base)),
               std::max(11, rnd(.79 * base))};
  if (edge || (fine && (H-p.b < lineStep(base)+8 || p.t < lineStep(base)+8)))
    sizes.insert(sizes.end(), {16, 13, 11});
  std::sort(sizes.rbegin(), sizes.rend());
  sizes.erase(std::unique(sizes.begin(), sizes.end()), sizes.end());
  Choice best;
  for (int fs : sizes) {
    if (fs > base || (base - fs) * 3 >= best.score || H < lineStep(fs) + 2 ||
        W < fs + 6)
      continue;
    Com<IDWriteTextLayout> text;
    painter.layout(text, e.text, fs, W);
    int lastWidth = -1;
    DWRITE_TEXT_METRICS metrics{};
    for (char side : order) {
      bool vertical = side == 'B' || side == 'A';
      double initial = (side != pref) * (paragraph ? 42 : 20) + (base - fs) * 3;
      if (edge)
        initial += (fs < 14 ? 16 : std::max(0, fs - 22) * 4);
      if (initial >= best.score)
        continue;
      int maxw = vertical
                     ? std::min(W - 4, std::max(p.w() + 16,
                                                paragraph ? rnd(W * .66) : 180))
                     : (side == 'R' ? W - p.r - 5 : p.l - 5);
      if (maxw < fs + 6)
        continue;
      if (maxw != lastWidth) {
        check(text->SetMaxWidth(float(maxw - 6)));
        check(text->GetMetrics(&metrics));
        lastWidth = maxw;
      }
      int n = int(metrics.lineCount), width = int(std::ceil(metrics.width)) + 6,
          height = n * lineStep(fs) + 2;
      if (vertical && n == 1 && fs <= 13)
        height = fs + 4;
      if (n > (paragraph ? 9 : 3) || width > maxw || height > H ||
          (edge && side == 'R' && n > 1))
        continue;
      initial += 3 * (n - 1);
      int left = 0, top = 0;
      std::array<std::pair<int, int>, 24> shifts{};
      int count = 1;
      if (vertical) {
        left =
            std::clamp(right ? p.r - width + 3
                             : (paragraph ? p.l - 3 : (p.l + p.r - width) / 2),
                       0, W - width);
        int sign = side == 'B' ? 1 : -1;
        top = sign > 0 ? p.b + 2 : p.t - height - 2;
        shifts[count++] = {-fs, 0};
        shifts[count++] = {fs, 0};
        shifts[count++] = {0, sign * (fs / 2)};
        if (fine && paragraph && side == pref)
          for (int k = fs; k < 3 * fs; k += std::max(5, fs / 3))
            shifts[count++] = {0, sign * k};
        if (edge && fine && fs <= 13)
          for (int k = 1; k <= 3; ++k)
            shifts[count++] = {0, sign * k};
      } else {
        left = side == 'R' ? p.r + 3 : p.l - width - 3;
        top = (p.t + p.b - height) / 2;
        shifts[count++] = {0, -fs / 2};
        shifts[count++] = {0, fs / 2};
      }
      for (int i = 0; i < count; ++i) {
        auto [dx, dy] = shifts[i];
        double cost = initial + (std::abs(dx) + std::abs(dy)) * .28;
        if (cost >= best.score)
          continue;
        Box b{left + dx, top + dy, left + dx + width, top + dy + height};
        if (b.l < 0 || b.t < 0 || b.r > W || b.b > H ||
            (p.l > .78 * W && b.l < .83 * W && b.l < p.l - 35))
          continue;
        if (std::any_of(blocked.begin(), blocked.end(),
                        [b](Box q) { return b.intersects(q); }))
          continue;
        Choice c{b, fs, 0, true, align, cost, maxw - 6};
        if (inspect(g, c, paragraph, vertical, edge, transparent) &&
            c.score < best.score)
          best = c;
      }
    }
  }
  return best;
}
} // namespace

Img render(const Image &source, const Entries &entries, bool transparent,
           bool final) {
  using namespace bands;
  if (!source.valid())
    return {};
  int W = source.w, H = source.h;
  Boxes boxes, blocked;
  std::vector<const Entry *> items;
  std::wstring missing;
  auto append = [&](const std::wstring &text) {
    if (missing.size() >= 6000 || text.empty())
      return;
    if (!missing.empty())
      missing += transparent ? L"\n" : L"  ·  ";
    missing.append(text, 0, std::min<size_t>(6000, text.size()));
    if (missing.size() > 6000)
      missing.resize(6000);
    if (!missing.empty() && missing.back() >= 0xd800 &&
        missing.back() <= 0xdbff)
      missing.pop_back();
  };
  auto pixel = [](int value, int size) {
    return rnd(std::clamp(value, 0, 1000) * .001 * size);
  };
  for (const auto &e : entries) {
    Box p{pixel(e.l, W), pixel(e.t, H), pixel(e.r, W), pixel(e.b, H)};
    if (e.side == 'P') {
      if (p.w() > 0 && p.h() > 0)
        blocked.push_back(p);
      continue;
    }
    if (e.text.empty())
      continue;
    if (e.side == '?' || p.w() < 3 || p.h() < 2 || items.size() >= 100) {
      append(e.text);
      continue;
    }
    boxes.push_back(p);
    items.push_back(&e);
  }
  Painter painter;
  std::vector<std::pair<const std::wstring *, Choice>> placed;
  if (!items.empty()) {
    Gray gray(source);
    auto snapped = gray.snap(boxes, final);
    blocked.insert(blocked.end(), snapped.begin(), snapped.end());
    for (size_t i = 0; i < items.size(); ++i) {
      auto &e = *items[i];
      Choice best =
          pick(painter, gray, blocked, e, snapped[i], transparent, final);
      if (best.fs) {
        placed.emplace_back(&e.text, best);
        blocked.push_back(best.box);
      } else
        append(e.text);
    }
  }
  int height = H;
  if (!missing.empty()) {
    int fs = std::min(transparent ? 15 : std::clamp(H / 6, 10, 16),
                      std::max(1, W - 6));
    int margin = std::min(2, std::max(0, (W - fs - 6) / 2));
    Com<IDWriteTextLayout> panel;
    painter.layout(panel, missing, fs, std::max(1, W - 2 * margin - 6));
    DWRITE_TEXT_METRICS m{};
    check(panel->GetMetrics(&m));
    if (!std::isfinite(m.height) || m.height > 60000 ||
        double(W) * (height + m.height + 8) > 48000000)
      throw std::runtime_error("译文过长，请分段框选。");
    height += int(std::ceil(m.height)) + 8;
    placed.emplace_back(&missing,
                        Choice{{margin, H + 3, W - margin, height - 3},
                               fs,
                               transparent ? 2 : 0});
  }
  auto out = std::make_shared<Image>(W, height, transparent ? 0 : 0xff161616u);
  if (!transparent)
    std::copy(source.pixels.begin(), source.pixels.end(), out->pixels.begin());
  for (const auto &[s, c] : placed)
    painter.paint(*out, *s, c);
  return out;
}
