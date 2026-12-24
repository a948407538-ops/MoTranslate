#include "common.hpp"
#include <cstdlib>
#include <cwchar>
#include <utility>
#include <windowsx.h>

namespace {
// All rectangles are physical pixels with exclusive right and bottom edges.
struct Surface {
  HDC dc = nullptr;
  HBITMAP bitmap = nullptr;
  HGDIOBJ old = nullptr;
  uint32_t *bits = nullptr;
  Surface() = default;
  Surface(const Surface &) = delete;
  Surface &operator=(const Surface &) = delete;
  ~Surface() {
    if (old)
      SelectObject(dc, old);
    if (bitmap)
      DeleteObject(bitmap);
    if (dc)
      DeleteDC(dc);
  }
  bool init(int w, int h) {
    BITMAPINFO info{};
    auto &hdr = info.bmiHeader;
    hdr.biSize = sizeof(hdr);
    hdr.biWidth = w;
    hdr.biHeight = -h;
    hdr.biPlanes = 1;
    hdr.biBitCount = 32;
    hdr.biCompression = BI_RGB;
    dc = CreateCompatibleDC(nullptr);
    if (!dc)
      return false;
    void *data = nullptr;
    bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &data, nullptr, 0);
    bits = static_cast<uint32_t *>(data);
    return bitmap && bits && (old = SelectObject(dc, bitmap)) != nullptr;
  }
};

Img snapshot(int x, int y, int w, int h) {
  Surface s;
  if (w <= 0 || h <= 0 || !s.init(w, h))
    return {};
  HDC desktop = GetDC(nullptr);
  if (!desktop)
    return {};
  BOOL ok = BitBlt(s.dc, 0, 0, w, h, desktop, x, y, SRCCOPY | CAPTUREBLT);
  ReleaseDC(nullptr, desktop);
  if (!ok || !GdiFlush())
    return {};
  auto image = std::make_shared<Image>(w, h);
  std::transform(s.bits, s.bits + image->pixels.size(), image->pixels.begin(),
                 [](uint32_t pixel) { return pixel | 0xff000000u; });
  return image;
}

constexpr wchar_t selectorClass[] = L"MoSelect";
enum Drag {
  Idle = 0,
  West = 1,
  East = 2,
  North = 4,
  South = 8,
  Move = 16,
  Draw = 32
};
struct Selector {
  HWND window{};
  CaptureCallback callback;
  Img frame;
  Image shade;
  Surface back;
  HFONT font{};
  POINT origin{}, pos{}, anchor{};
  RECT box{}, before{};
  int drag = Idle;
  bool editing = false, translating = false, fixture = false;

  ~Selector() {
    if (font)
      DeleteObject(font);
  }

  int hit() const {
    RECT margin = box;
    InflateRect(&margin, 6, 6);
    if (IsRectEmpty(&box) || !PtInRect(&margin, pos))
      return Draw;
    auto edge = [](LONG p, LONG a, LONG b, int low, int high) {
      if (std::min(std::abs(p - a), std::abs(p - b)) > 6)
        return 0;
      return p - a < b - p ? low : high;
    };
    int sides = edge(pos.x, box.left, box.right, West, East) |
                edge(pos.y, box.top, box.bottom, North, South);
    return sides ? sides : Move;
  }
  void cursor() const {
    LPCWSTR id = IDC_CROSS;
    switch (drag ? drag : hit()) {
    case Move:
      id = IDC_SIZEALL;
      break;
    case West:
    case East:
      id = IDC_SIZEWE;
      break;
    case North:
    case South:
      id = IDC_SIZENS;
      break;
    case North | West:
    case South | East:
      id = IDC_SIZENWSE;
      break;
    case North | East:
    case South | West:
      id = IDC_SIZENESW;
      break;
    }
    SetCursor(LoadCursorW(nullptr, id));
  }
  void adjust() {
    LONG dx = pos.x - anchor.x, dy = pos.y - anchor.y;
    box = before;
    if (drag == Move) {
      OffsetRect(&box, std::clamp(dx, -before.left, frame->w - before.right),
                 std::clamp(dy, -before.top, frame->h - before.bottom));
      return;
    }
    if (drag == Draw)
      box = {anchor.x, anchor.y, pos.x, pos.y};
    if (drag & West)
      box.left += dx;
    if (drag & East)
      box.right += dx;
    if (drag & North)
      box.top += dy;
    if (drag & South)
      box.bottom += dy;
    auto bound = [](LONG &a, LONG &b, LONG limit) {
      a = std::clamp(a, 0L, limit);
      b = std::clamp(b, 0L, limit);
      if (a > b)
        std::swap(a, b);
    };
    bound(box.left, box.right, frame->w);
    bound(box.top, box.bottom, frame->h);
  }
  Img crop() const {
    int w = box.right - box.left, h = box.bottom - box.top;
    auto result = std::make_shared<Image>(w, h);
    for (int i = 0; i < h; ++i)
      std::copy_n(frame->pixels.data() + size_t(box.top + i) * frame->w +
                      box.left,
                  w, result->pixels.data() + size_t(i) * w);
    return result;
  }
  void hint() const {
    RECT bounds{0, 0, frame->w, frame->h};
    if (!fixture) {
      MONITORINFO mi{};
      mi.cbSize = sizeof(mi);
      POINT screen{origin.x + pos.x, origin.y + pos.y};
      if (GetMonitorInfoW(MonitorFromPoint(screen, MONITOR_DEFAULTTONEAREST),
                          &mi)) {
        bounds = mi.rcMonitor;
        OffsetRect(&bounds, -origin.x, -origin.y);
      }
    }
    wchar_t size[48]{}, text[160]{};
    if (!IsRectEmpty(&box))
      std::swprintf(size, 48, L"%ld × %ld   ", box.right - box.left,
                    box.bottom - box.top);
    const wchar_t *action = translating ? L"松开翻译 · 按住 Shift 可调整"
                                        : L"松开复制并贴图 · 按住 Shift 可调整";
    if (!IsRectEmpty(&box) && (drag != Draw || editing))
      action = L"拖动边角调整或框内移动 · 回车或双击确认";
    std::swprintf(text, 160, L"%ls%ls · Esc 或右键取消", size, action);
    HDC dc = back.dc;
    HGDIOBJ prev = SelectObject(dc, font ? (HGDIOBJ)font
                                         : GetStockObject(DEFAULT_GUI_FONT));
    SIZE extent{};
    int length = lstrlenW(text);
    GetTextExtentPoint32W(dc, text, length, &extent);
    LONG w = extent.cx + 20, h = extent.cy + 12;
    LONG x = std::max(bounds.left, std::min(pos.x + 16, bounds.right - w));
    LONG y = pos.y + 22;
    if (y + h > bounds.bottom)
      y = std::max(bounds.top, pos.y - h - 16);
    RECT label{x, y, x + w, y + h};
    SetBkColor(dc, RGB(12, 20, 32));
    SetTextColor(dc, RGB(255, 255, 255));
    ExtTextOutW(dc, x + 10, y + 6, ETO_OPAQUE, &label, text, length, nullptr);
    SelectObject(dc, prev);
  }
  void paint(HDC target) const {
    HDC dc = back.dc;
    int w = frame->w, h = frame->h;
    GdiFlush(); // finish any previous GDI reads before writing the DIB directly
    std::copy(shade.pixels.begin(), shade.pixels.end(), back.bits);
    if (!IsRectEmpty(&box)) {
      for (LONG y = box.top; y < box.bottom; ++y) {
        size_t start = size_t(y) * w + box.left;
        std::copy_n(frame->pixels.data() + start, box.right - box.left,
                    back.bits + start);
      }
      auto brush = (HBRUSH)GetStockObject(DC_BRUSH);
      SetDCBrushColor(dc, RGB(55, 220, 255));
      FrameRect(dc, &box, brush);
      for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) {
          if (i == 1 && j == 1)
            continue;
          LONG x = box.left + i * (box.right - box.left) / 2,
               y = box.top + j * (box.bottom - box.top) / 2;
          RECT handle{x - 3, y - 3, x + 4, y + 4};
          FillRect(dc, &handle, brush);
        }
    }
    if (IsRectEmpty(&box) || drag == Draw) {
      HPEN pen = CreatePen(PS_DOT, 1, RGB(255, 255, 255));
      if (pen) {
        auto old = SelectObject(dc, pen);
        SetBkMode(dc, TRANSPARENT);
        MoveToEx(dc, pos.x, 0, nullptr);
        LineTo(dc, pos.x, h);
        MoveToEx(dc, 0, pos.y, nullptr);
        LineTo(dc, w, pos.y);
        SelectObject(dc, old);
        DeleteObject(pen);
      }
    }
    hint();
    BitBlt(target, 0, 0, w, h, dc, 0, 0, SRCCOPY);
  }
};

// Keep the current dispatch alive across nested WM_CAPTURECHANGED and
// callbacks.
std::shared_ptr<Selector> active;
void finish(Selector &s, bool accept) {
  if (active.get() != &s)
    return;
  Img result;
  if (accept) {
    if (IsRectEmpty(&s.box))
      return;
    try {
      result = s.crop();
    } catch (...) {
      result.reset();
    }
  }
  auto callback = std::move(s.callback);
  auto keep = std::move(active);
  if (s.window)
    DestroyWindow(s.window);
  if (callback)
    callback(result, result ? s.origin.x + s.box.left : 0,
             result ? s.origin.y + s.box.top : 0);
}

LRESULT CALLBACK selectorProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  auto current = active;
  if (!current || current->window != hwnd)
    return DefWindowProcW(hwnd, msg, wp, lp);
  auto &s = *current;
  POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
  switch (msg) {
  case WM_ERASEBKGND:
    return 1;
  case WM_PAINT: {
    PAINTSTRUCT ps{};
    HDC dc = BeginPaint(hwnd, &ps);
    if (dc)
      s.paint(dc);
    EndPaint(hwnd, &ps);
    return 0;
  }
  case WM_SETCURSOR:
    s.cursor();
    return TRUE;
  case WM_NCDESTROY:
    s.window = nullptr;
    finish(s, false);
    return DefWindowProcW(hwnd, msg, wp, lp);
  case WM_DISPLAYCHANGE:
  case WM_CLOSE:
  case WM_RBUTTONDOWN:
  case WM_CANCELMODE:
    finish(s, false);
    return 0;
  case WM_KEYDOWN:
  case WM_SYSKEYDOWN:
    if (wp == VK_ESCAPE) {
      finish(s, false);
      return 0;
    }
    if (wp == VK_RETURN && !s.drag) {
      finish(s, true);
      return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
  case WM_LBUTTONDBLCLK:
    if (PtInRect(&s.box, p)) {
      finish(s, true);
      return 0;
    }
    [[fallthrough]];
  case WM_LBUTTONDOWN:
    s.pos = s.anchor = p;
    s.drag = s.hit();
    s.before = s.box;
    s.editing = s.drag != Draw || (wp & MK_SHIFT);
    if (s.drag == Draw)
      SetRectEmpty(&s.box);
    SetCapture(hwnd);
    break;
  case WM_MOUSEMOVE:
    s.pos = p;
    if (s.drag)
      s.adjust();
    break;
  case WM_LBUTTONUP:
    if (!s.drag)
      return 0;
    s.pos = p;
    s.adjust();
    s.drag = Idle;
    if (GetCapture() == hwnd)
      ReleaseCapture();
    if (IsRectEmpty(&s.box))
      s.box = s.before;
    else if (!s.editing && !(wp & MK_SHIFT)) {
      finish(s, true);
      return 0;
    }
    break;
  case WM_CAPTURECHANGED:
    if (!s.drag)
      return 0;
    s.box = s.before;
    s.drag = Idle;
    break;
  default:
    return DefWindowProcW(hwnd, msg, wp, lp);
  }
  s.cursor();
  InvalidateRect(hwnd, nullptr, FALSE);
  return 0;
}
} // namespace

Img captureMonitor(int &x, int &y) {
  POINT pos{};
  MONITORINFO mi{};
  mi.cbSize = sizeof(mi);
  if (!GetCursorPos(&pos) ||
      !GetMonitorInfoW(MonitorFromPoint(pos, MONITOR_DEFAULTTONEAREST), &mi))
    return {};
  x = mi.rcMonitor.left;
  y = mi.rcMonitor.top;
  try {
    return snapshot(x, y, mi.rcMonitor.right - x, mi.rcMonitor.bottom - y);
  } catch (...) {
    return {};
  }
}

void cancelArea() {
  if (active)
    finish(*active, false);
}

bool selectArea(bool translate, CaptureCallback callback, Img fixture, int x,
                int y) {
  if (active || !callback)
    return false;
  WNDCLASSW wc{};
  wc.style = CS_DBLCLKS;
  wc.lpfnWndProc = selectorProc;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.lpszClassName = selectorClass;
  if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
    return false;
  std::shared_ptr<Selector> s;
  try {
    s = std::make_shared<Selector>();
    s->fixture = bool(fixture);
    s->translating = translate;
    s->callback = std::move(callback);
    if (!fixture) {
      x = GetSystemMetrics(SM_XVIRTUALSCREEN);
      y = GetSystemMetrics(SM_YVIRTUALSCREEN);
      fixture = snapshot(x, y, GetSystemMetrics(SM_CXVIRTUALSCREEN),
                         GetSystemMetrics(SM_CYVIRTUALSCREEN));
    }
    if (!fixture || !fixture->valid() || !s->back.init(fixture->w, fixture->h))
      return false;
    s->origin = {x, y};
    s->frame = std::move(fixture);
    s->shade = *s->frame;
    for (auto &pixel : s->shade.pixels) {
      const auto rb = (((pixel & 0xff00ffu) * 140u) >> 8) & 0xff00ffu;
      const auto g = (((pixel & 0xff00u) * 140u) >> 8) & 0xff00u;
      pixel = 0xff000000u | rb | g;
    }
  } catch (...) {
    return false;
  }
  s->font =
      CreateFontW(-17, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                  OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                  DEFAULT_PITCH, L"Microsoft YaHei UI");
  HWND hwnd = CreateWindowExW(
      WS_EX_TOPMOST | WS_EX_TOOLWINDOW, selectorClass, L"框选区域", WS_POPUP, x,
      y, s->frame->w, s->frame->h, nullptr, nullptr, wc.hInstance, nullptr);
  if (!hwnd)
    return false;
  s->window = hwnd;
  active = s;
  if (!s->fixture && GetCursorPos(&s->pos))
    ScreenToClient(hwnd, &s->pos);
  ShowWindow(hwnd, SW_SHOW);
  SetForegroundWindow(hwnd);
  SetFocus(hwnd);
  UpdateWindow(hwnd);
  return true;
}
