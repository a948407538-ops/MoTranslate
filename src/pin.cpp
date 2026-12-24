#include "common.hpp"
#include <commdlg.h>
#include <cstring>
#include <iterator>
#include <windowsx.h>

namespace {
constexpr int pad = 10;
constexpr UINT_PTR timer = 1;
BITMAPINFO format(int w, int h) {
  BITMAPINFO i{};
  auto &b = i.bmiHeader;
  b.biSize = sizeof(b);
  b.biWidth = w;
  b.biHeight = -h;
  b.biPlanes = 1;
  b.biBitCount = 32;
  b.biCompression = BI_RGB;
  return i;
}
struct Surface {
  HDC dc = CreateCompatibleDC(nullptr);
  HBITMAP bmp = nullptr;
  HGDIOBJ old = nullptr;
  uint32_t *bits = nullptr;
  SIZE size;
  Surface(int w, int h) : size{w, h} {
    if (!dc)
      return;
    auto info = format(w, h);
    void *data = nullptr;
    bmp = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &data, nullptr, 0);
    if (bmp && (old = SelectObject(dc, bmp)))
      bits = static_cast<uint32_t *>(data);
  }
  Surface(const Surface &) = delete;
  Surface &operator=(const Surface &) = delete;
  ~Surface() {
    if (old)
      SelectObject(dc, old);
    if (bmp)
      DeleteObject(bmp);
    if (dc)
      DeleteDC(dc);
  }
  bool present(HWND hwnd, POINT pos, int opacity = 100) {
    POINT src{};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, BYTE((opacity * 255 + 50) / 100),
                        AC_SRC_ALPHA};
    return UpdateLayeredWindow(hwnd, nullptr, &pos, &size, dc, &src, 0, &blend,
                               ULW_ALPHA);
  }
};

struct Pin {
  HWND hwnd = nullptr;
  Img original, result;
  int w = 0, h = 0, scroll = 0, opacity = 100;
  double zoom = 1;
  bool translated = false, selected = false, pass = false, hover = false,
       hot = false, drag = false;
  POINT grip{};
  std::wstring status;
  Img image() const { return translated ? result : original; }
  int height() const {
    return translated
               ? std::max(1,
                          int(std::lround(double(w) * result->h / result->w)))
               : h;
  }
  int overflow() const { return std::max(0, height() - h); }
  RECT button() const {
    int n = std::min({22, w, h});
    return {pad + w - n, pad, pad + w, pad + n};
  }
  bool paint(POINT pos);
  void repaint() {
    RECT r{};
    if (hwnd && GetWindowRect(hwnd, &r))
      paint({r.left, r.top});
  }
  void message(const std::wstring &text) {
    if (!hwnd)
      return;
    KillTimer(hwnd, timer);
    status = text;
    if (!text.empty() && text != L"翻译中…")
      SetTimer(hwnd, timer, 3500, nullptr);
    repaint();
  }
  void passthrough(bool enable);
  void wheel(POINT mouse, double steps, bool shift);
  void menu(POINT pt);
  void copy() {
    auto im = image();
    message(copyImage(hwnd, *im) ? L"已复制图片" : L"复制失败");
  }
  void save();
};
// Modal menus/dialogs may dispatch close or result messages. Retain the current
// pin and the image being exported across these nested message loops.
using PinPtr = std::shared_ptr<Pin>;
std::vector<PinPtr> pins;
PinPtr lookup(HWND hwnd) {
  for (const auto &p : pins)
    if (p->hwnd == hwnd)
      return p;
  return {};
}

bool Pin::paint(POINT pos) {
  const int stride = w + 2 * pad;
  Surface s(stride, h + 2 * pad);
  if (!s.bits)
    return false;
  // Premultiplied shadow rings, outside the opaque viewport.
  for (int d = 1; d <= pad; ++d) {
    unsigned a = (pad - d) * (pad - d);
    uint32_t c = a << 24;
    if (selected) {
      a = std::min(255u, 4 * a);
      c = (a << 24) | ((30 * a / 255) << 16) | ((138 * a / 255) << 8) | a;
    }
    int l = pad - d, r = pad + w + d, b = pad + h + d - 1;
    std::fill_n(s.bits + l * stride + l, r - l, c);
    std::fill_n(s.bits + b * stride + l, r - l, c);
    for (int y = l + 1; y < b; ++y)
      s.bits[y * stride + l] = s.bits[y * stride + r - 1] = c;
  }
  HDC dc = s.dc;
  IntersectClipRect(dc, pad, pad, pad + w, pad + h);
  auto im = image();
  int scaled = height(),
      offset = translated ? std::clamp(scroll, 0, overflow()) : 0;
  if (w == im->w && scaled == im->h) {
    for (int y = 0; y < std::min(h, scaled); ++y)
      std::memcpy(s.bits + (pad + y) * stride + pad,
                  im->pixels.data() + size_t(y + offset) * w, size_t(w) * 4);
  } else {
    auto info = format(im->w, im->h);
    SetStretchBltMode(dc, HALFTONE);
    SetBrushOrgEx(dc, 0, 0, nullptr);
    StretchDIBits(dc, pad, pad - offset, w, scaled, 0, 0, im->w, im->h,
                  im->pixels.data(), &info, DIB_RGB_COLORS, SRCCOPY);
  }
  if (scaled < h)
    PatBlt(dc, pad, pad + scaled, w, h - scaled, WHITENESS);
  if (!status.empty()) {
    HFONT font =
        CreateFontW(-15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                    DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                    ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
    auto old = SelectObject(dc, font ? HGDIOBJ(font)
                                     : GetStockObject(DEFAULT_GUI_FONT));
    SIZE e{};
    GetTextExtentPoint32W(dc, status.c_str(), int(status.size()), &e);
    RECT box{pad, pad + std::max(0, h - int(e.cy) - 8),
             pad + std::min(w, int(e.cx) + 14), pad + h};
    auto brush = CreateSolidBrush(RGB(32, 39, 50));
    FillRect(dc, &box, brush);
    DeleteObject(brush);
    SetTextColor(dc, RGB(255, 255, 255));
    SetBkMode(dc, TRANSPARENT);
    InflateRect(&box, -6, 0);
    DrawTextW(dc, status.c_str(), -1, &box,
              DT_NOPREFIX | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    SelectObject(dc, old);
    if (font)
      DeleteObject(font);
  }
  if (hover && !pass) {
    RECT b = button();
    auto brush = CreateSolidBrush(hot ? RGB(216, 62, 76) : RGB(35, 40, 48));
    auto pen = CreatePen(PS_SOLID, 2, RGB(255, 255, 255));
    auto oldBrush = SelectObject(dc, brush);
    auto oldPen = SelectObject(dc, GetStockObject(NULL_PEN));
    Ellipse(dc, b.left, b.top, b.right, b.bottom);
    SelectObject(dc, pen);
    int inset = (b.right - b.left) / 3;
    InflateRect(&b, -inset, -inset);
    MoveToEx(dc, b.left, b.top, nullptr);
    LineTo(dc, b.right, b.bottom);
    MoveToEx(dc, b.left, b.bottom - 1, nullptr);
    LineTo(dc, b.right, b.top - 1);
    SelectObject(dc, oldPen);
    SelectObject(dc, oldBrush);
    DeleteObject(pen);
    DeleteObject(brush);
  }
  // GDI can zero alpha while drawing text and scaling bitmaps.
  GdiFlush();
  for (int y = pad; y < pad + h; ++y) {
    auto row = s.bits + y * stride + pad;
    for (int x = 0; x < w; ++x)
      row[x] |= 0xff000000u;
  }
  return s.present(hwnd, pos, opacity);
}

void Pin::passthrough(bool enable) {
  if (!hwnd || pass == enable)
    return;
  pass = enable;
  drag = selected = hover = hot = false;
  if (GetCapture() == hwnd)
    ReleaseCapture();
  auto flags = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
  constexpr LONG_PTR mask = WS_EX_TRANSPARENT | WS_EX_NOACTIVATE;
  SetWindowLongPtrW(hwnd, GWL_EXSTYLE, enable ? flags | mask : flags & ~mask);
  SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0,
               SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE | SWP_FRAMECHANGED);
  if (enable && GetActiveWindow() == hwnd)
    SetActiveWindow(nullptr);
  message(enable ? L"已穿透，右键托盘图标恢复" : L"");
}

void Pin::wheel(POINT mouse, double steps, bool shift) {
  if (shift) {
    if (translated) {
      scroll = std::clamp(scroll - int(std::lround(steps * 48)), 0, overflow());
      message(L"");
    }
    return;
  }
  double next =
      std::clamp(zoom * std::pow(1.12, std::clamp(steps, -32., 32.)), 0.1, 8.);
  int nw = std::max(1, int(std::lround(original->w * next)));
  int nh = std::max(1, int(std::lround(original->h * next)));
  if (nw > 12000 || nh > 12000 || (nw + 2 * pad) * (nh + 2 * pad) > 18000000)
    return;
  RECT r{};
  GetWindowRect(hwnd, &r);
  double sx = double(nw) / w, sy = double(nh) / h;
  POINT pos{mouse.x - pad - std::lround((mouse.x - r.left - pad) * sx),
            mouse.y - pad - std::lround((mouse.y - r.top - pad) * sy)};
  int ow = w, oh = h, os = scroll;
  w = nw;
  h = nh;
  scroll = int(std::lround(scroll * sx));
  if (translated)
    scroll = std::clamp(scroll, 0, overflow());
  if (!paint(pos)) {
    w = ow;
    h = oh;
    scroll = os;
    return;
  }
  zoom = next;
  if (drag)
    grip = {mouse.x - pos.x, mouse.y - pos.y};
}

void Pin::save() {
  auto im = image();
  wchar_t path[32768] = L"贴图.png";
  OPENFILENAMEW ofn{};
  ofn.lStructSize = sizeof(ofn);
  ofn.hwndOwner = hwnd;
  ofn.lpstrFilter = L"PNG 图片 (*.png)\0*.png\0";
  ofn.lpstrDefExt = L"png";
  ofn.lpstrFile = path;
  ofn.nMaxFile = DWORD(std::size(path));
  ofn.Flags =
      OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
  if (GetSaveFileNameW(&ofn) && hwnd)
    message(savePng(*im, path) ? L"已保存" : L"保存失败，请检查路径和权限");
}

void Pin::menu(POINT pt) {
  HMENU root = CreatePopupMenu(), levels = CreatePopupMenu();
  if (!root || !levels) {
    if (root)
      DestroyMenu(root);
    if (levels)
      DestroyMenu(levels);
    return;
  }
  AppendMenuW(root, MF_STRING, 1, L"复制图片\tCtrl+C");
  AppendMenuW(root, MF_STRING, 2, L"另存为 PNG…\tCtrl+S");
  AppendMenuW(root, MF_STRING | (result ? MF_ENABLED : MF_GRAYED), 3,
              translated ? L"显示原图" : L"显示译图");
  for (int n : {100, 90, 75, 50, 25})
    AppendMenuW(levels, MF_STRING | (opacity == n ? MF_CHECKED : 0), n,
                (std::to_wstring(n) + L"%").c_str());
  if (!AppendMenuW(root, MF_POPUP, reinterpret_cast<UINT_PTR>(levels),
                   L"不透明度"))
    DestroyMenu(levels);
  AppendMenuW(root, MF_STRING, 4, L"鼠标穿透（从托盘恢复）");
  AppendMenuW(root, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(root, MF_STRING, 5, L"关闭贴图\tEsc");
  int cmd = TrackPopupMenu(root, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON,
                           pt.x, pt.y, 0, hwnd, nullptr);
  DestroyMenu(root);
  if (!hwnd)
    return;
  switch (cmd) {
  case 1:
    copy();
    break;
  case 2:
    save();
    break;
  case 3:
    if (result) {
      translated = !translated;
      message(L"");
    }
    break;
  case 4:
    passthrough(true);
    break;
  case 5:
    DestroyWindow(hwnd);
    break;
  case 100:
  case 90:
  case 75:
  case 50:
  case 25:
    opacity = cmd;
    repaint();
    break;
  }
}

LRESULT CALLBACK pinProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  auto p = lookup(hwnd);
  if (!p)
    return DefWindowProcW(hwnd, msg, wp, lp);
  if (p->pass && msg == WM_NCHITTEST)
    return HTTRANSPARENT;
  if (p->pass && msg == WM_MOUSEACTIVATE)
    return MA_NOACTIVATE;
  if (p->pass && ((msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST) ||
                  msg == WM_KEYDOWN || msg == WM_CONTEXTMENU))
    return 0;
  POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
  RECT button = p->button();
  switch (msg) {
  case WM_NCDESTROY:
    p->hwnd = nullptr;
    std::erase(pins, p);
    break;
  case WM_TIMER:
    if (wp == timer) {
      p->message(L"");
      return 0;
    }
    break;
  case WM_ACTIVATE:
    if (LOWORD(wp) == WA_INACTIVE) {
      p->drag = false;
      if (GetCapture() == hwnd)
        ReleaseCapture();
      if (p->selected) {
        p->selected = false;
        p->repaint();
      }
    }
    break;
  case WM_LBUTTONDBLCLK:
    DestroyWindow(hwnd);
    return 0;
  case WM_LBUTTONDOWN:
    if (p->hover && PtInRect(&button, pt)) {
      DestroyWindow(hwnd);
      return 0;
    }
    SetForegroundWindow(hwnd);
    SetFocus(hwnd);
    SetCapture(hwnd);
    p->drag = p->selected = true;
    p->grip = pt;
    p->repaint();
    return 0;
  case WM_LBUTTONUP:
    if (GetCapture() == hwnd)
      ReleaseCapture();
    p->drag = false;
    return 0;
  case WM_CAPTURECHANGED:
    p->drag = false;
    return 0;
  case WM_MOUSEMOVE: {
    bool hot = PtInRect(&button, pt);
    if (!p->hover || p->hot != hot) {
      TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd, 0};
      TrackMouseEvent(&track);
      p->hover = true;
      p->hot = hot;
      p->repaint();
    }
    if (p->drag && (wp & MK_LBUTTON)) {
      ClientToScreen(hwnd, &pt);
      SetWindowPos(hwnd, HWND_TOPMOST, pt.x - p->grip.x, pt.y - p->grip.y, 0, 0,
                   SWP_NOSIZE | SWP_NOACTIVATE);
    }
    return 0;
  }
  case WM_MOUSELEAVE:
    p->hover = p->hot = false;
    p->repaint();
    return 0;
  case WM_MOUSEWHEEL:
  case WM_MOUSEHWHEEL:
    p->wheel(pt, double(GET_WHEEL_DELTA_WPARAM(wp)) / WHEEL_DELTA,
             (wp & MK_SHIFT) != 0);
    return 0;
  case WM_CONTEXTMENU:
    if (lp == -1)
      GetCursorPos(&pt);
    p->menu(pt);
    return 0;
  case WM_KEYDOWN:
    if (wp == VK_ESCAPE) {
      DestroyWindow(hwnd);
      return 0;
    }
    if (GetKeyState(VK_CONTROL) & 0x8000) {
      if (wp == 'C') {
        p->copy();
        return 0;
      }
      if (wp == 'S') {
        p->save();
        return 0;
      }
    }
    break;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT CALLBACK overlayProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == WM_NCHITTEST)
    return HTTRANSPARENT;
  if (msg == WM_MOUSEACTIVATE)
    return MA_NOACTIVATE;
  return DefWindowProcW(hwnd, msg, wp, lp);
}
HWND layer(LPCWSTR name, WNDPROC proc, DWORD extra, int x, int y) {
  WNDCLASSW wc{};
  wc.style = CS_DBLCLKS;
  wc.lpfnWndProc = proc;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.lpszClassName = name;
  if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
    return nullptr;
  DWORD ex = WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | extra;
  return CreateWindowExW(ex, name, L"", WS_POPUP, x, y, 1, 1, nullptr, nullptr,
                         wc.hInstance, nullptr);
}
} // namespace

HWND makePin(Img original, int x, int y) {
  if (!original || !original->valid())
    return nullptr;
  auto p = std::make_shared<Pin>();
  p->original = original;
  p->w = original->w;
  p->h = original->h;
  HWND hwnd = layer(L"MoPin", pinProc, 0, x - pad, y - pad);
  if (!hwnd)
    return nullptr;
  p->hwnd = hwnd;
  pins.push_back(p);
  if (!p->paint({x - pad, y - pad})) {
    DestroyWindow(hwnd);
    return nullptr;
  }
  ShowWindow(hwnd, SW_SHOWNOACTIVATE);
  return hwnd;
}
void showResult(HWND hwnd, Img image, bool final) {
  auto p = lookup(hwnd);
  if (!p || !image || !image->valid())
    return;
  if (!p->result)
    p->translated = true;
  p->result = image;
  if (final)
    p->scroll = 0;
  p->message(final && p->overflow() ? L"Shift + 滚轮上下滚动" : L"");
}
void showStatus(HWND hwnd, const std::wstring &text) {
  if (auto p = lookup(hwnd))
    p->message(text);
}
void restorePins() {
  auto snapshot = pins;
  for (auto &p : snapshot)
    p->passthrough(false);
}
bool hasPassthrough() {
  return std::any_of(pins.begin(), pins.end(),
                     [](const PinPtr &p) { return p->pass; });
}
void closePins() {
  auto snapshot = pins;
  for (auto &p : snapshot)
    if (p->hwnd)
      DestroyWindow(p->hwnd);
}
HWND makeOverlay(int x, int y) {
  return layer(L"MoOverlay", overlayProc, WS_EX_NOACTIVATE | WS_EX_TRANSPARENT,
               x, y);
}
void updateOverlay(HWND hwnd, Img rgba) {
  RECT r{};
  if (!hwnd || !rgba || !rgba->valid() || !GetWindowRect(hwnd, &r) ||
      GetClassLongPtrW(hwnd, GCLP_WNDPROC) !=
          reinterpret_cast<ULONG_PTR>(overlayProc))
    return;
  Surface s(rgba->w, rgba->h);
  if (!s.bits)
    return;
  std::memcpy(s.bits, rgba->pixels.data(),
              rgba->pixels.size() * sizeof(uint32_t));
  if (s.present(hwnd, {r.left, r.top}))
    ShowWindow(hwnd, SW_SHOWNOACTIVATE);
}
