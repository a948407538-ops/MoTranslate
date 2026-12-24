#pragma once
#include "common.hpp"
#include <array>
#include <numeric>
#include <utility>

// All rectangles use exclusive right/bottom edges in source pixels.
namespace bands {
struct Box {
  int l, t, r, b;
  int w() const { return r - l; }
  int h() const { return b - t; }
  bool intersects(Box v) const {
    return l <= v.r && r >= v.l && t <= v.b && b >= v.t;
  }
  bool operator==(const Box &) const = default;
};
using Boxes = std::vector<Box>;
using Counts = std::vector<int>;
inline int rnd(double x) { return int(std::lround(x)); }
inline std::vector<std::pair<int, int>> spans(const Counts &v, double threshold,
                                              int gap) {
  std::vector<std::pair<int, int>> ranges;
  for (int i = 0; i < int(v.size()); ++i)
    if (v[i] >= threshold) {
      if (ranges.empty() || i - ranges.back().second > gap)
        ranges.emplace_back(i, i + 1);
      else
        ranges.back().second = i + 1;
    }
  return ranges;
}
struct Gray {
  int w, h;
  std::vector<uint8_t> data;
  explicit Gray(const Image &src)
      : w(src.w), h(src.h), data(src.pixels.size()) {
    std::transform(
        src.pixels.begin(), src.pixels.end(), data.begin(), [](uint32_t p) {
          return uint8_t((77 * ((p >> 16) & 255) + 150 * ((p >> 8) & 255) +
                          29 * (p & 255) + 128) >>
                         8);
        });
  }
  const uint8_t *row(int y) const { return data.data() + size_t(y) * w; }
  Box refine(Box p) const {
    int height = p.h();
    if (height < 4 || height > std::max(62., h * .12))
      return p;
    int pad = std::clamp(int(height * .7), 5, 38), top = std::max(0, p.t - pad),
        end = std::min(h, p.b + pad);
    Counts hist(end - top);
    for (int y = top; y < end; ++y) {
      auto s = row(y);
      for (int x = p.l; x + 1 < p.r; ++x)
        hist[y - top] += std::abs(s[x] - s[x + 1]) > 37;
    }
    double threshold = std::max(
        .035 * (p.w() - 1), .31 * *std::max_element(hist.begin(), hist.end()));
    double best = 1e9;
    Box result = p;
    for (auto [a, b] : spans(hist, std::floor(threshold) + 1, 1)) {
      double delta = std::abs(a + b + 2 * top - p.t - p.b) * .5;
      if (b - a < height * .43 || b - a > height * 1.6 || delta > pad)
        continue;
      double density = std::accumulate(hist.begin() + a, hist.begin() + b, 0.) /
                       (b - a) / (p.w() - 1);
      double cost =
          delta + .25 * std::abs(height - (b - a)) - density * height * .4;
      if (cost < best) {
        best = cost;
        result.t = std::max(0, top + a - 1);
        result.b = std::min(h, top + b + 1);
      }
    }
    return result;
  }
  // Compute the horizontal edge map only inside the search window. Gate by
  // polarity so texture on the wrong side of the background isn't a stroke.
  struct Edges {
    int width;
    Counts hist;
    std::vector<uint8_t> mask;
    Edges(const Gray &g, Box roi, int left, int right, bool list = false)
        : width(roi.w() - 1), hist(roi.h()), mask(size_t(width) * roi.h()) {
      int below = 0;
      for (int y = roi.t; y < roi.b; ++y) {
        auto s = g.row(y);
        for (int x = roi.l; x < roi.r; ++x)
          below += s[x] < (list ? 128 : 130);
      }
      bool bright = below > roi.w() * roi.h() / 2;
      for (int y = 0; y < roi.h(); ++y) {
        auto s = g.row(y + roi.t);
        for (int x = roi.l; x + 1 < roi.r; ++x) {
          int a = s[x], b = s[x + 1];
          if (std::abs(a - b) <= (list ? 32 : 33))
            continue;
          if (bright ? std::max(a, b) <= (list ? 122 : 143)
                     : std::min(a, b) >= (list ? 125 : 112))
            continue;
          mask[size_t(y) * width + (x - roi.l)] = 1;
          if (x >= left && x + 1 < right)
            ++hist[y];
        }
      }
    }
    Counts columns(int a, int b) const {
      Counts v(width);
      for (int y = a; y < b; ++y)
        for (int x = 0; x < width; ++x)
          v[x] += mask[size_t(y) * width + x];
      return v;
    }
  };
  Boxes project(const Boxes &boxes, int first, int last, double drift) const {
    Box p = boxes[first];
    int n = last - first;
    for (int i = first + 1; i < last; ++i) {
      p.r = std::max(p.r, boxes[i].r);
      p.t = std::min(p.t, boxes[i].t);
      p.b = std::max(p.b, boxes[i].b);
    }
    int H = p.h(), W = p.w();
    if (H > std::max(74., h * .1) || W < 12 || H < 4)
      return {};
    int cy = rnd((p.t + p.b) * .5 + drift),
        pad = std::min(
            132, std::max({12, int(H * 1.25), rnd(h * (n > 1 ? .082 : .04))}));
    Box roi{std::max(0, p.l - std::min(W / 3, rnd(w * .08))),
            std::max(0, cy - pad),
            std::min(w, p.r + std::min(W / 4, rnd(w * .07))),
            std::min(h, cy + pad)};
    if (roi.h() < 5)
      return {};
    Edges e(*this, roi, p.l, p.r);
    int peak = *std::max_element(e.hist.begin(), e.hist.end());
    if (peak < 4)
      return {};
    auto rows = spans(e.hist, std::max(3., peak * .29), 2);
    std::erase_if(rows, [H](auto v) {
      return v.second - v.first < std::max(4., H * .28) ||
             v.second - v.first > H * 1.9;
    });
    Boxes result;
    double best = 1e9;
    for (int j = 0; j < int(rows.size()); ++j) {
      auto [a, z] = rows[j];
      for (int merge = 0; merge <= 1; ++merge) {
        if (merge && (j + 1 == int(rows.size()) ||
                      rows[j + 1].first - z > std::max(8., H * .33) ||
                      rows[j + 1].second - a >= H * 1.85))
          break;
        int b = rows[j + merge].second;
        int gap = std::clamp(int((b - a) * (n == 1 ? 1.6 : .85)), 10,
                             n == 1 ? 38 : 20);
        auto cols = spans(e.columns(a, b), std::max(1., (b - a) * .065), gap);
        std::erase_if(cols, [W, n](auto v) {
          return v.second - v.first < std::max(8., W * .12 / n);
        });
        double density =
            std::accumulate(e.hist.begin() + a, e.hist.begin() + b, 0.) /
            (b - a) / peak;
        for (int k = 0; k + n <= int(cols.size()); ++k) {
          int l = cols[k].first + roi.l, r = cols[k + n - 1].second + roi.l;
          if (std::abs((l + r - p.l - p.r) * .5) > std::max(25., W * .4))
            continue;
          double sw = 0, sww = 0, sd = 0, sdd = 0;
          int widestGap = 0;
          bool ok = true;
          for (int i = 0; i < n; ++i) {
            auto [x, q] = cols[k + i];
            Box ref = boxes[first + i];
            double width = q - x, d = (x + q + 2 * roi.l - ref.l - ref.r) * .5;
            if (width < .21 * ref.w()) {
              ok = false;
              break;
            }
            if (i)
              widestGap = std::max(widestGap, x - cols[k + i - 1].second);
            sw += width;
            sww += width * width;
            sd += d;
            sdd += d * d;
          }
          if (!ok)
            continue;
          auto sigma = [n](double sum, double sq) {
            return std::sqrt(std::max(0., sq / n - (sum / n) * (sum / n)));
          };
          double score =
              .9 * std::abs((a + b) * .5 + roi.t - cy) / pad +
              .6 * std::abs(double(r - l) / W - .87) - .8 * density +
              .17 * std::abs(double(b - a) / H - .8) - merge * .47 +
              (2.5 * widestGap + 2 * sigma(sw, sww) + sigma(sd, sdd)) / W;
          if (score >= best)
            continue;
          best = score;
          result.clear();
          for (int i = k; i < k + n; ++i)
            result.push_back({std::max(0, roi.l + cols[i].first - 1),
                              std::max(0, roi.t + a - 1),
                              std::min(w, roi.l + cols[i].second + 2),
                              std::min(h, roi.t + b + 1)});
        }
      }
    }
    return result;
  }
  void alignList(const Boxes &src, Boxes &out) const {
    for (int i = 0, j; i < int(src.size()); i = j) {
      Box p = src[i];
      int left = p.l;
      for (j = i + 1; j < int(src.size()); ++j) {
        Box q = src[j];
        int d = q.t - src[j - 1].t;
        if (std::abs(q.r - p.r) >= w * .025 || d <= p.h() * .8 ||
            d >= p.h() * 2.65 || std::abs(q.l - p.l) >= w * .12)
          break;
        left = std::min(left, q.l);
      }
      if (j - i < 6)
        continue;
      Box roi{std::max(0, left - int(w * .012)), std::max(0, p.t - p.h()),
              std::min(w, p.r + 3),
              std::min(h, src[j - 1].b + int(p.h() * 4.2))};
      Edges e(*this, roi, roi.l, roi.r, true);
      Boxes match;
      for (auto [a, z] : spans(e.hist, std::max(4., roi.w() * .017), 3)) {
        if (z - a < std::max(5., p.h() * .31))
          continue;
        Counts col = e.columns(a, z), xs;
        for (int x = 0; x < int(col.size()); ++x)
          if (col[x] >= 2)
            xs.push_back(x);
        if (xs.empty() || xs.back() < .7 * roi.w())
          continue;
        int start = xs[0];
        for (size_t k = 1; k < xs.size(); ++k)
          if (xs[k] - xs[k - 1] > std::max(34., roi.w() * .14)) {
            if (k - 1 < xs.size() * .18)
              start = xs[k];
            break;
          }
        Box q{std::max(0, start + roi.l - 2), std::max(0, roi.t + a - 2),
              std::min(w, xs.back() + roi.l + 3), std::min(h, roi.t + z + 2)};
        if (!match.empty() && q.t - match.back().b < p.h() * .28) {
          Box prev = match.back();
          match.pop_back();
          q.l = std::min(q.l, prev.l);
          q.t = prev.t;
          q.r = std::max(q.r, prev.r);
        }
        match.push_back(q);
      }
      if (int(match.size()) == j - i &&
          std::equal(
              match.begin(), match.end(), src.begin() + i,
              [this](Box a, Box b) { return std::abs(a.t - b.t) < h * .13; }))
        std::copy(match.begin(), match.end(), out.begin() + i);
    }
  }
  Boxes snap(const Boxes &src, bool final) const {
    Boxes out;
    out.reserve(src.size());
    for (Box p : src)
      out.push_back(refine(p));
    if (!final)
      return out;
    Box prev{};
    double delta = 0;
    for (int i = 0, j; i < int(src.size()); i = j) {
      Box p = src[i];
      for (j = i + 1; j < int(src.size()); ++j) {
        Box a = src[j - 1], v = src[j];
        if (std::abs(v.t - a.t) >= std::max(4., v.h() * .42) || v.l < a.r - 3 ||
            v.l - a.r >= w * .09)
          break;
      }
      double drift = 0;
      if (p.t > prev.t && p.t - prev.t < std::max(100, 4 * p.h()) &&
          std::min(p.r, prev.r) - std::max(p.l, prev.l) >
              .55 * std::min(p.w(), prev.w())) {
        drift = delta;
        if (p.r > w * .96 && j == i + 1 && std::abs(p.r - prev.r) < w * .02 &&
            p.t - prev.t > 1.2 * p.h())
          drift += std::clamp(delta * .15, 0., 4.);
      }
      Boxes fit = project(src, i, j, drift);
      if (fit.empty()) {
        prev = {};
        delta = 0;
        continue;
      }
      std::copy(fit.begin(), fit.end(), out.begin() + i);
      prev = p;
      delta = (fit[0].t + fit[0].b - p.t - p.b) * .5;
    }
    alignList(src, out);
    return out;
  }
};
} // namespace bands
