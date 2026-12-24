#include "common.hpp"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
Img readFixture(const wchar_t *path);
Entries replayLines(const Image &, const std::string &);
namespace fs = std::filesystem;
static void require(bool ok, const char *what) {
  if (!ok)
    throw std::runtime_error(what);
}
int offline(int argc, wchar_t **argv) {
  bool replay = std::wstring(argv[1]) == L"--replay";
  if (replay && argc != 5)
    return 2;
  std::ofstream log(replay ? "replay.log" : "self-test.log", std::ios::app);
  try {
    if (replay) {
      auto im = readFixture(argv[2]);
      require(im && im->valid(), "fixture read");
      std::ifstream file(fs::path(argv[3]), std::ios::binary);
      require(bool(file), "response read");
      std::string raw((std::istreambuf_iterator<char>(file)), {});
      auto entries = replayLines(*im, raw);
      require(!entries.empty(), "response parse");
      auto start = std::chrono::steady_clock::now();
      auto out = render(*im, entries, false, true);
      auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - start)
                    .count();
      require(out && savePng(*out, argv[4]), "save replay");
      log << "PASS " << im->w << "x" << im->h << " -> " << out->w << "x"
          << out->h << " entries=" << entries.size() << " renderMs=" << ms
          << std::endl;
      return 0;
    }
    require(unprotect(protect("not-a-real-key")) == "not-a-real-key", "DPAPI");
    testNetworkOffline();
    log << "DPAPI, image encoders, SSE, malformed input, cancellation OK"
        << std::endl;
    auto src = std::make_shared<Image>(580, 220, 0xff151515);
    src->pixels[5810] = 0xff00cc77;
    auto draw = [&](bool shift, bool cancel) {
      int calls = 0;
      Img result;
      int x = 0, y = 0;
      require(selectArea(
                  true,
                  [&](Img im, int a, int b) {
                    ++calls;
                    result = im;
                    x = a;
                    y = b;
                  },
                  src, -100, -50),
              "selection init");
      auto h = FindWindowW(L"MoSelect", nullptr);
      require(h, "selector handle");
      if (cancel)
        SendMessageW(h, WM_KEYDOWN, VK_ESCAPE, 0);
      else {
        SendMessageW(h, WM_LBUTTONDOWN, MK_LBUTTON | (shift ? MK_SHIFT : 0),
                     MAKELPARAM(10, 10));
        SendMessageW(h, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(80, 60));
        SendMessageW(h, WM_LBUTTONUP, 0, MAKELPARAM(80, 60));
        if (shift) {
          require(calls == 0, "shift selection");
          SendMessageW(h, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(80, 60));
          SendMessageW(h, WM_LBUTTONUP, 0, MAKELPARAM(90, 70));
          SendMessageW(h, WM_KEYDOWN, VK_RETURN, 0);
        }
        require(result && result->w == (shift ? 80 : 70) &&
                    result->h == (shift ? 60 : 50) && x == -90 && y == -40 &&
                    result->pixels[0] == 0xff00cc77,
                "crop bounds");
      }
      require(calls == 1 && bool(result) != cancel, "callback count");
    };
    draw(false, false);
    draw(true, false);
    draw(false, true);
    log << "negative origin, mouse up, Shift adjustment, Esc OK" << std::endl;
    Entries es = {{100, 120, 450, 260, 'B', L"测试 · 中文 ℝ"},
                  {550, 600, 950, 730, 'B', L"地图装置"}};
    auto normal = render(*src, es, false, true),
         floating = render(*src, es, true, true);
    require(normal && normal->w == 580 && normal->h == 220 &&
                normal->pixels != src->pixels,
            "opaque image");
    require(floating && floating->pixels.front() == 0 &&
                std::any_of(floating->pixels.begin(), floating->pixels.end(),
                            [](auto p) { return p >> 24; }),
            "glyph pixels");
    for (auto p : floating->pixels) {
      auto a = p >> 24;
      require((p & 255) <= a && ((p >> 8) & 255) <= a && ((p >> 16) & 255) <= a,
              "premultiplied");
    }
    auto h = makePin(src, 100, 100), second = makePin(src, 200, 200);
    require(h && second && h != second, "multi pin");
    showResult(h, normal, true);
    RECT r{}, s{};
    GetWindowRect(h, &r);
    SendMessageW(h, WM_MOUSEWHEEL, MAKEWPARAM(0, 120), MAKELPARAM(180, 180));
    GetWindowRect(h, &s);
    require(s.right - s.left > r.right - r.left, "zoom");
    SendMessageW(h, WM_LBUTTONDBLCLK, 0, 0);
    require(!IsWindow(h) && IsWindow(second), "pin lifetime");
    closePins();
    auto ov = makeOverlay(90, 90);
    require(ov, "overlay create");
    updateOverlay(ov, floating);
    auto f = GetWindowLongPtrW(ov, GWL_EXSTYLE);
    require(IsWindowVisible(ov) && (f & WS_EX_TRANSPARENT) &&
                (f & WS_EX_NOACTIVATE),
            "overlay flags");
    DestroyWindow(ov);
    log << "PASS DirectWrite + D2D, layered window, pins, zoom and overlay"
        << std::endl;
    return 0;
  } catch (const std::exception &e) {
    log << "FAIL " << e.what() << std::endl;
    return 1;
  }
}
