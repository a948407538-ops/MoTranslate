#pragma once
#ifndef UNICODE
#define UNICODE
#define _UNICODE
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include <windows.h>
// Top-down BGRA, stride w*4. Opaque pixels 0xffRRGGBB; transparent layers
// premultiplied.
struct Image {
  int w = 0, h = 0;
  std::vector<uint32_t> pixels;
  Image() = default;
  Image(int width, int height, uint32_t color = 0)
      : w(width), h(height), pixels(size_t(width) * height, color) {}
  bool valid() const {
    return w > 0 && h > 0 && pixels.size() == size_t(w) * h;
  }
};
using Img = std::shared_ptr<Image>;
using Cancel = std::shared_ptr<std::atomic_bool>;
struct Entry {
  int l, t, r, b;
  char side;
  std::wstring text;
}; // 0..1000
using Entries = std::vector<Entry>;
using CaptureCallback = std::function<void(Img, int, int)>;
// UI thread. callback null image on cancel. fixture origin for tests.
bool selectArea(bool translate, CaptureCallback callback, Img fixture = {},
                int x = 0, int y = 0);
void cancelArea();
Img captureMonitor(int &x, int &y);
bool copyImage(HWND owner, const Image &im);
bool savePng(const Image &im, const std::wstring &path);
HWND makePin(Img original, int x, int y);
void showResult(HWND pin, Img image, bool final);
void showStatus(HWND pin, const std::wstring &text);
void restorePins();
bool hasPassthrough();
void closePins();
HWND makeOverlay(int x, int y);
void updateOverlay(HWND hwnd, Img rgba);
// Render either full image or transparent premultiplied glyphs. Runs on worker
// COM MTA.
Img render(const Image &source, const Entries &entries, bool transparent,
           bool final);
// DPAPI bytes from config. Emit cumulative entries on worker thread. Throw
// std::runtime_error on failures.
using Secret = std::vector<uint8_t>;
using Publish = std::function<void(const Entries &)>;
void translate(const Image &im, const Secret &key, Cancel cancel,
               Publish publish);
void testNetworkOffline();
struct Settings {
  std::vector<std::wstring> keys{L"Alt+F12", L"Ctrl+Alt+F1", L"Ctrl+Alt+F2",
                                 L"Ctrl+Alt+F3"};
  Secret key;
};
Settings loadSettings();
bool saveSettings(const Settings &);
Secret protect(const std::string &plain);
std::string unprotect(const Secret &data);
std::string utf8(const std::wstring &s);
std::wstring wide(const std::string &s);
