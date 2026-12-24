#include "common.hpp"
#include <commctrl.h>
#include <cstdio>
#include <cstring>
#include <cwctype>
#include <dwmapi.h>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <shellapi.h>
#include <shlobj.h>
#include <stdexcept>
#include <thread>

int offline(int argc, wchar_t **argv);
namespace {
constexpr UINT TRAY = WM_APP + 10, RESULT = WM_APP + 11, OPEN = WM_APP + 12;
constexpr int FIRST = 501, AREA = 503, FULL = 504, PROBE = 510;
HWND owner{}, dialog{}, overlay{};
int selecting = 0, layerMode = 0, scheduled = 0;
Settings config;
bool registered[4]{};
bool exiting = false;
UINT taskbar;
NOTIFYICONDATAW icon{};
constexpr UINT INIT_TRAY = WM_APP + 13, RETRY_TRAY = 42;
unsigned attempts = 0;
bool trayReady = false, retrying = false;
HWND backup{};
void popup();
void settings();
void trayLog(const char *stage, DWORD error = 0) noexcept {
  try {
    wchar_t root[32768]{};
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", root, 32768);
    if (!n || n >= 32768)
      return;
    auto dir = std::filesystem::path(root) / L"MoTranslate";
    std::filesystem::create_directories(dir);
    auto path = dir / L"native-tray.log";
    bool reset = std::filesystem::exists(path) &&
                 std::filesystem::file_size(path) > 131072;
    std::ofstream f(path, reset ? std::ios::trunc : std::ios::app);
    SYSTEMTIME t{};
    GetLocalTime(&t);
    f << t.wYear << '-' << t.wMonth << '-' << t.wDay << ' ' << t.wHour << ':'
      << t.wMinute << ':' << t.wSecond << " pid=" << GetCurrentProcessId()
      << " admin=" << int(IsUserAnAdmin()) << " stage=" << stage
      << " attempt=" << attempts
      << " shell=" << int(FindWindowW(L"Shell_TrayWnd", nullptr) != nullptr)
      << " lastError=" << error << '\n';
  } catch (...) {
  }
}
const wchar_t *titles[] = {L"普通截图", L"截图翻译", L"框选悬浮", L"全屏悬浮"};
struct Job {
  HWND target;
  int kind, x, y;
  Cancel cancel;
  std::thread worker;
};
std::map<unsigned, Job> jobs;
unsigned counter = 0;
struct Frame {
  unsigned id;
  Img image;
  bool final;
  std::wstring error, answer;
};
void notify(const std::wstring &text) {
  if (!trayReady) {
    if (backup)
      SetDlgItemTextW(backup, 701, text.c_str());
    return;
  }
  icon.uFlags = NIF_INFO;
  icon.dwInfoFlags = NIIF_INFO | NIIF_NOSOUND;
  wcscpy_s(icon.szInfoTitle, L"墨译");
  wcsncpy_s(icon.szInfo, text.c_str(), _TRUNCATE);
  Shell_NotifyIconW(NIM_MODIFY, &icon);
}
INT_PTR CALLBACK backupProc(HWND h, UINT m, WPARAM wp, LPARAM) {
  if (m == WM_COMMAND) {
    switch (LOWORD(wp)) {
    case 702:
      popup();
      return TRUE;
    case 703:
      settings();
      return TRUE;
    case 704:
      PostMessageW(owner, INIT_TRAY, 0, 0);
      return TRUE;
    case 705:
      PostMessageW(owner, WM_CLOSE, 0, 0);
      return TRUE;
    case IDCANCEL:
      ShowWindow(h, SW_MINIMIZE);
      return TRUE;
    }
  }
  if (m == WM_CLOSE) {
    ShowWindow(h, SW_MINIMIZE);
    return TRUE;
  }
  if (m == WM_DESTROY)
    backup = nullptr;
  return FALSE;
}
void ensureBackup() {
  if (backup)
    return;
  backup = CreateDialogW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(200),
                         nullptr, backupProc);
  if (backup) {
    ShowWindow(backup, SW_SHOWNOACTIVATE);
    trayLog("backup");
  } else
    trayLog("backup-error", GetLastError());
}
bool submitIcon(HICON handle, DWORD bytes) {
  if (!handle)
    return false;
  NOTIFYICONDATAW entry{};
  entry.cbSize = bytes;
  entry.hWnd = owner;
  entry.uID = 1;
  entry.uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE;
  entry.uCallbackMessage = TRAY;
  entry.hIcon = handle;
  wcscpy_s(entry.szTip, L"墨译 · 左键截图，右键菜单");
  SetLastError(0);
  if (!Shell_NotifyIconW(NIM_ADD, &entry)) {
    DWORD e = GetLastError();
    // Explorer can already have accepted ADD even if the caller timed out.
    if (!Shell_NotifyIconW(NIM_MODIFY, &entry)) {
      if (attempts <= 5 || attempts % 20 == 0)
        trayLog(bytes == sizeof(entry) ? "add-failed" : "compat-failed", e);
      return false;
    }
  }
  icon = entry;
  return true;
}
void installTray() {
  if (exiting || retrying || trayReady)
    return;
  retrying = true;
  KillTimer(owner, RETRY_TRAY);
  ++attempts;
  HICON app = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1),
                                IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                                GetSystemMetrics(SM_CYSMICON), LR_SHARED);
  if (!app)
    trayLog("icon-load", GetLastError());
  HICON fallback = LoadIconW(nullptr, IDI_APPLICATION);
  bool ok = submitIcon(app, sizeof(icon)) ||
            submitIcon(fallback, NOTIFYICONDATAW_V2_SIZE);
#ifdef MO_TRAY_TEST
  if (attempts <= 3) {
    if (ok)
      Shell_NotifyIconW(NIM_DELETE, &icon);
    ok = false;
  }
#endif
  retrying = false;
  if (exiting)
    return;
  if (ok) {
    trayReady = true;
    trayLog(icon.hIcon == app ? "ready" : "ready-system-icon");
    if (backup)
      DestroyWindow(backup);
    std::wstring bad;
    for (int i = 0; i < 4; ++i)
      if (!registered[i])
        bad += config.keys[i] + L" ";
    if (!bad.empty())
      notify(L"快捷键未注册：" + bad + L"请退出旧版或在设置中修改。");
    return;
  }
  if (attempts >= 3)
    ensureBackup();
  UINT delay = attempts == 1   ? 350
               : attempts == 2 ? 900
               : attempts < 6  ? 2500
                               : 30000;
  if (!SetTimer(owner, RETRY_TRAY, delay, nullptr))
    ensureBackup();
}
WORD parseKey(std::wstring s) {
  for (auto &ch : s)
    ch = wchar_t(towupper(ch));
  BYTE m = 0;
  size_t i;
  while ((i = s.find(L'+')) != s.npos) {
    auto a = s.substr(0, i);
    s.erase(0, i + 1);
    if (a == L"CTRL")
      m |= HOTKEYF_CONTROL;
    else if (a == L"SHIFT")
      m |= HOTKEYF_SHIFT;
    else if (a == L"ALT")
      m |= HOTKEYF_ALT;
    else
      return 0;
  }
  if (s.size() >= 2 && s[0] == 'F') {
    wchar_t *end{};
    int n = wcstol(s.c_str() + 1, &end, 10);
    if (!*end && n >= 1 && n <= 24)
      return MAKEWORD(VK_F1 + n - 1, m);
  }
  if (m && s == L"SPACE")
    return MAKEWORD(VK_SPACE, m);
  if (m && s.size() == 1 &&
      ((s[0] >= 'A' && s[0] <= 'Z') || (s[0] >= '0' && s[0] <= '9')))
    return MAKEWORD(s[0], m);
  return 0;
}
std::wstring keyName(WORD k) {
  std::wstring name;
  auto f = HIBYTE(k);
  if (f & HOTKEYF_CONTROL)
    name += L"Ctrl+";
  if (f & HOTKEYF_ALT)
    name += L"Alt+";
  if (f & HOTKEYF_SHIFT)
    name += L"Shift+";
  auto v = LOBYTE(k);
  if (v >= VK_F1 && v <= VK_F24)
    return name + L"F" + std::to_wstring(v - VK_F1 + 1);
  if (name.empty())
    return {};
  if (v == VK_SPACE)
    return name + L"Space";
  if ((v >= 'A' && v <= 'Z') || (v >= '0' && v <= '9'))
    return name + wchar_t(v);
  return {};
}
void unbind() {
  for (int i = 0; i < 4; ++i)
    if (registered[i]) {
      UnregisterHotKey(owner, FIRST + i);
      registered[i] = false;
    }
}
std::wstring bindKeys(const Settings &s) {
  unbind();
  std::wstring bad;
  for (int i = 0; i < 4; ++i) {
    auto k = parseKey(s.keys[i]);
    BYTE f = HIBYTE(k);
    UINT mods = MOD_NOREPEAT | ((f & HOTKEYF_CONTROL) ? MOD_CONTROL : 0) |
                ((f & HOTKEYF_ALT) ? MOD_ALT : 0) |
                ((f & HOTKEYF_SHIFT) ? MOD_SHIFT : 0);
    registered[i] = k && RegisterHotKey(owner, FIRST + i, mods, LOBYTE(k));
    if (!registered[i])
      bad += s.keys[i] + L" ";
  }
  return bad;
}
void stopTarget(HWND h) {
  if (h)
    for (auto &[id, j] : jobs)
      if (j.target == h) {
        j.cancel->store(true);
        j.target = nullptr;
      }
}
void clearLayer() {
  stopTarget(overlay);
  if (overlay)
    DestroyWindow(overlay);
  overlay = nullptr;
  layerMode = 0;
}
void clearAll() {
  scheduled = 0;
  KillTimer(owner, 1);
  cancelArea();
  clearLayer();
  for (auto &[id, j] : jobs)
    if (j.kind != PROBE)
      j.cancel->store(true);
  closePins();
}
std::mutex queueLock;
std::map<unsigned, Frame> queue;
void scheduleResult(Frame frame) {
  std::lock_guard guard(queueLock);
  unsigned id = frame.id;
  bool first = !queue.contains(id);
  queue[id] = std::move(frame);
  if (first)
    PostMessageW(owner, RESULT, id, 0);
}
void launch(HWND h, int kind, int x, int y, Img im, Secret key) {
  unsigned id = ++counter;
  auto cancel = std::make_shared<std::atomic_bool>(false);
  auto &job = jobs[id];
  job.target = h;
  job.kind = kind;
  job.x = x;
  job.y = y;
  job.cancel = cancel;
  SetPropW(h, L"MoJob", (HANDLE)(UINT_PTR)id);
  try {
    job.worker = std::thread([=] {
      auto hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
      Frame last{id, {}, true, {}, {}};
      try {
        Entries entries;
        translate(*im, key, cancel, [&](const Entries &items) {
          entries = items;
          if (kind == PROBE || cancel->load())
            return;
          auto bitmap = render(*im, entries, kind >= AREA, false);
          if (!cancel->load() && bitmap)
            scheduleResult({id, bitmap, false, {}, {}});
        });
        if (!cancel->load()) {
          if (kind == PROBE) {
            for (auto &e : entries)
              last.answer += e.text;
          } else
            last.image = render(*im, entries, kind >= AREA, true);
        }
      } catch (const std::exception &e) {
        last.error = wide(e.what());
      } catch (...) {
        last.error = L"翻译失败，请稍后重试。";
      }
      if (SUCCEEDED(hr))
        CoUninitialize();
      scheduleResult(std::move(last));
    });
  } catch (...) {
    scheduleResult({id, {}, true, L"无法启动翻译线程。", {}});
  }
}
void receive(Frame &f) {
  auto it = jobs.find(f.id);
  if (it == jobs.end())
    return;
  auto &j = it->second;
  HWND h = j.target;
  bool valid = !exiting && !j.cancel->load() && IsWindow(h) &&
               (UINT_PTR)GetPropW(h, L"MoJob") == f.id;
  if (valid) {
    if (j.kind == PROBE) {
      SetDlgItemTextW(h, 104,
                      f.error.empty() ? f.answer.c_str() : f.error.c_str());
      EnableWindow(GetDlgItem(h, 102), TRUE);
    } else if (!f.error.empty()) {
      if (h == overlay) {
        clearLayer();
        notify(f.error);
      } else
        showStatus(h, f.error);
    } else if (f.image && f.image->valid()) {
      if (h == overlay) {
        int y = j.y;
        MONITORINFO info{sizeof(info)};
        GetMonitorInfoW(MonitorFromPoint({j.x, j.y}, MONITOR_DEFAULTTONEAREST),
                        &info);
        if (y + f.image->h > info.rcMonitor.bottom) {
          int height = GetPropW(h, L"MoHeight")
                           ? (int)(UINT_PTR)GetPropW(h, L"MoHeight")
                           : f.image->h;
          int extra = f.image->h - height;
          if (extra > 0 && y - extra >= info.rcMonitor.top) {
            auto &p = f.image->pixels;
            std::rotate(p.begin(), p.begin() + size_t(height) * f.image->w,
                        p.end());
            y -= extra;
          } else if (extra > 0) {
            f.image->h = height;
            f.image->pixels.resize(size_t(height) * f.image->w);
            if (f.final)
              notify(L"部分译文没有空位，可改用截图翻译。");
          }
        }
        SetWindowPos(h, nullptr, j.x, y, 0, 0,
                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        updateOverlay(h, f.image);
        SetPropW(h, L"MoPainted", (HANDLE)1);
        if (selecting || scheduled)
          ShowWindow(h, SW_HIDE);
      } else
        showResult(h, f.image, f.final);
    }
  }
  if (f.final) {
    if (valid && IsWindow(h))
      RemovePropW(h, L"MoJob");
    if (j.worker.joinable())
      j.worker.join();
    jobs.erase(it);
  }
}
Img sample() {
  auto im = std::make_shared<Image>(400, 90, 0xffffffff);
  auto dc = CreateCompatibleDC(nullptr);
  BITMAPINFO bi{};
  bi.bmiHeader = {sizeof(BITMAPINFOHEADER), 400, -90, 1, 32, BI_RGB};
  void *bits{};
  auto bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
  if (!bmp) {
    DeleteDC(dc);
    return {};
  }
  auto old = SelectObject(dc, bmp);
  RECT r{0, 0, 400, 90};
  FillRect(dc, &r, (HBRUSH)GetStockObject(WHITE_BRUSH));
  auto font = CreateFontW(-38, 0, 0, 0, 500, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                          ANTIALIASED_QUALITY, 0, L"Segoe UI");
  auto of = SelectObject(dc, font);
  DrawTextW(dc, L"Hello, world!", -1, &r,
            DT_CENTER | DT_VCENTER | DT_SINGLELINE);
  GdiFlush();
  std::memcpy(im->pixels.data(), bits, 400 * 90 * 4);
  for (auto &v : im->pixels)
    v |= 0xff000000u;
  SelectObject(dc, of);
  SelectObject(dc, old);
  DeleteObject(font);
  DeleteObject(bmp);
  DeleteDC(dc);
  return im;
}
INT_PTR CALLBACK settingsProc(HWND h, UINT m, WPARAM wp, LPARAM) {
  if (m == WM_INITDIALOG) {
    dialog = h;
    for (int i = 0; i < 4; ++i)
      SendDlgItemMessageW(h, 110 + i, HKM_SETHOTKEY, parseKey(config.keys[i]),
                          0);
    SendDlgItemMessageW(h, 101, EM_SETLIMITTEXT, 4096, 0);
    SetDlgItemTextW(h, 104,
                    config.key.empty() ? L"尚未配置" : L"已保存，留空沿用");
    return TRUE;
  }
  if (m == WM_DESTROY) {
    stopTarget(h);
    dialog = nullptr;
    return FALSE;
  }
  if (m == WM_CLOSE) {
    EndDialog(h, 0);
    return TRUE;
  }
  if (m != WM_COMMAND)
    return FALSE;
  auto error = [&](const wchar_t *t) {
    MessageBoxW(h, t, L"墨译", MB_ICONWARNING);
  };
  int cmd = LOWORD(wp);
  if (cmd == IDCANCEL) {
    EndDialog(h, 0);
    return TRUE;
  }
  if (cmd == 103) {
    if (MessageBoxW(h, L"清除原生版密钥？不会删除旧版配置。", L"墨译",
                    MB_YESNO | MB_ICONQUESTION) == IDYES) {
      Settings s = config;
      s.key.clear();
      if (!saveSettings(s)) {
        error(L"保存失败");
        return TRUE;
      }
      config = s;
      stopTarget(h);
      clearLayer();
      SetDlgItemTextW(h, 101, L"");
      SetDlgItemTextW(h, 104, L"已清除");
      EnableWindow(GetDlgItem(h, 102), TRUE);
    }
    return TRUE;
  }
  if (cmd != IDOK && cmd != 102)
    return FALSE;
  try {
    Settings next = config;
    wchar_t buf[4097]{};
    GetDlgItemTextW(h, 101, buf, 4097);
    std::string input = utf8(buf);
    SecureZeroMemory(buf, sizeof(buf));
    if (!input.empty()) {
      if (!std::all_of(input.begin(), input.end(),
                       [](unsigned char a) { return a > 32 && a < 127; })) {
        SecureZeroMemory(input.data(), input.size());
        error(L"密钥包含空白或无效字符。");
        return TRUE;
      }
      next.key = protect(input);
      SecureZeroMemory(input.data(), input.size());
    }
    if (cmd == 102) {
      if (next.key.empty()) {
        error(L"请先填写密钥。");
        return TRUE;
      }
      auto test = sample();
      if (!test)
        return TRUE;
      EnableWindow(GetDlgItem(h, 102), FALSE);
      SetDlgItemTextW(h, 104, L"测试中…");
      launch(h, PROBE, 0, 0, test, next.key);
      return TRUE;
    }
    for (int i = 0; i < 4; ++i) {
      auto k =
          keyName(WORD(SendDlgItemMessageW(h, 110 + i, HKM_GETHOTKEY, 0, 0)));
      if (k.empty()) {
        error(L"请使用 F1–F24 或修饰键加字母、数字或空格。");
        return TRUE;
      }
      if (std::find(next.keys.begin(), next.keys.begin() + i, k) !=
          next.keys.begin() + i) {
        error(L"快捷键不能重复。");
        return TRUE;
      }
      next.keys[i] = k;
    }
    auto bad = bindKeys(next);
    if (!bad.empty() || !saveSettings(next)) {
      bindKeys(config);
      error(bad.empty() ? L"配置无法写入。"
                        : (L"快捷键被占用：" + bad).c_str());
      return TRUE;
    }
    config = next;
    EndDialog(h, 1);
  } catch (...) {
    error(L"无法读取或保存配置。");
  }
  return TRUE;
}
void settings() {
  if (dialog) {
    SetForegroundWindow(dialog);
    return;
  }
  if (!selecting && !scheduled)
    DialogBoxW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(100), nullptr,
               settingsProc);
}
void restoreLayer() {
  if (overlay && !selecting && !scheduled && GetPropW(overlay, L"MoPainted"))
    ShowWindow(overlay, SW_SHOWNOACTIVATE);
}
void captured(int action, Img im, int x, int y) {
  selecting = 0;
  restoreLayer();
  if (!im || exiting)
    return;
  if (action == 501) {
    auto pin = makePin(im, x, y);
    if (!copyImage(owner, *im))
      notify(L"剪贴板忙，请右键贴图复制。");
    if (!pin)
      notify(L"无法显示贴图。");
    return;
  }
  if (jobs.size() >= 4) {
    notify(L"任务较多，请稍后再试。");
    return;
  }
  HWND h{};
  if (action == 502) {
    h = makePin(im, x, y);
    if (h)
      showStatus(h, L"翻译中…");
  } else {
    h = overlay = makeOverlay(x, y);
    if (h) {
      layerMode = action;
      SetPropW(h, L"MoHeight", (HANDLE)(UINT_PTR)im->h);
    }
  }
  if (h)
    launch(h, action, x, y, im, config.key);
  else
    notify(L"创建窗口失败。");
}
void trigger(int action) {
  if (exiting)
    return;
  if (action >= AREA &&
      (layerMode == action || scheduled == action || selecting == action)) {
    scheduled = 0;
    KillTimer(owner, 1);
    if (selecting == action)
      cancelArea();
    clearLayer();
    return;
  }
  if (dialog) {
    SetForegroundWindow(dialog);
    return;
  }
  if (selecting || scheduled)
    return;
  if (action != 501 && config.key.empty()) {
    settings();
    return;
  }
  if (action >= AREA)
    clearLayer();
  else if (overlay)
    ShowWindow(overlay, SW_HIDE);
  scheduled = action;
  SetTimer(owner, 1, 85, nullptr);
}
void begin() {
  int action = scheduled;
  scheduled = 0;
  if (!action || exiting)
    return;
  if (action == FULL) {
    int x = 0, y = 0;
    auto im = captureMonitor(x, y);
    if (!im)
      notify(L"无法捕获当前屏幕。");
    else
      captured(action, im, x, y);
    return;
  }
  selecting = action;
  if (!selectArea(action != 501, [action](Img im, int x, int y) {
        captured(action, im, x, y);
      })) {
    selecting = 0;
    restoreLayer();
    notify(L"无法启动框选。");
  }
}
void popup() {
  auto menu = CreatePopupMenu();
  for (int i = 0; i < 4; ++i) {
    int id = FIRST + i;
    bool clear =
        layerMode == id || ((scheduled == id || selecting == id) && id >= AREA);
    std::wstring title = clear ? L"清除悬浮译文" : titles[i];
    title += L"\t";
    title += registered[i] ? config.keys[i] : L"未注册";
    AppendMenuW(menu, MF_STRING, id, title.c_str());
  }
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  if (hasPassthrough())
    AppendMenuW(menu, MF_STRING, 601, L"解除鼠标穿透");
  AppendMenuW(menu, MF_STRING, 602, L"清除全部");
  AppendMenuW(menu, MF_STRING, 603, L"设置");
  AppendMenuW(menu, MF_STRING, 604, L"退出墨译");
  POINT p{};
  GetCursorPos(&p);
  SetForegroundWindow(owner);
  int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY,
                           p.x, p.y, 0, owner, nullptr);
  DestroyMenu(menu);
  PostMessageW(owner, WM_NULL, 0, 0);
  if (cmd >= 501 && cmd <= 504)
    trigger(cmd);
  else if (cmd == 601)
    restorePins();
  else if (cmd == 602)
    clearAll();
  else if (cmd == 603)
    settings();
  else if (cmd == 604)
    PostMessageW(owner, WM_CLOSE, 0, 0);
}
LRESULT CALLBACK proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m == taskbar && taskbar) {
    trayReady = false;
    attempts = 0;
    trayLog("taskbar-recreated");
    PostMessageW(owner, INIT_TRAY, 0, 0);
    return 0;
  }
  switch (m) {
  case INIT_TRAY:
    installTray();
    return 0;
  case TRAY:
    if (lp == WM_RBUTTONUP)
      popup();
    else if (lp == WM_LBUTTONUP)
      trigger(501);
    return 0;
  case WM_HOTKEY:
    if (wp >= 501 && wp <= 504 && registered[wp - 501])
      trigger(int(wp));
    return 0;
  case WM_TIMER:
    if (wp == RETRY_TRAY) {
      KillTimer(h, RETRY_TRAY);
      installTray();
      return 0;
    }
    if (wp == 1) {
      KillTimer(h, 1);
      begin();
    }
    return 0;
  case OPEN:
    settings();
    return 0;
  case RESULT: {
    Frame f{};
    {
      std::lock_guard guard(queueLock);
      auto it = queue.find(unsigned(wp));
      if (it == queue.end())
        return 0;
      f = std::move(it->second);
      queue.erase(it);
    }
    receive(f);
    return 0;
  }
  case WM_CLOSE:
    exiting = true;
    KillTimer(h, RETRY_TRAY);
    if (backup)
      DestroyWindow(backup);
    if (dialog)
      EndDialog(dialog, 0);
    unbind();
    if (trayReady)
      Shell_NotifyIconW(NIM_DELETE, &icon);
    clearAll();
    for (auto &[id, j] : jobs) {
      j.cancel->store(true);
      if (j.worker.joinable())
        j.worker.join();
    }
    jobs.clear();
    queue.clear();
    DestroyWindow(h);
    return 0;
  case WM_DESTROY:
    PostQuitMessage(0);
    return 0;
  }
  return DefWindowProcW(h, m, wp, lp);
}
} // namespace
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, LPWSTR, int) {
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  INITCOMMONCONTROLSEX ic{sizeof(ic), ICC_HOTKEY_CLASS | ICC_STANDARD_CLASSES};
  InitCommonControlsEx(&ic);
  int argc{};
  auto argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  std::wstring arg = argc > 1 ? argv[1] : L"";
  if (arg == L"--self-test" || arg == L"--replay") {
    int result = offline(argc, argv);
    LocalFree(argv);
    CoUninitialize();
    return result;
  }
  LocalFree(argv);
  HANDLE guard =
      CreateMutexW(nullptr, FALSE, L"Local\\MoTranslateNativeSingleton");
  if (GetLastError() == ERROR_ALREADY_EXISTS) {
    auto h = FindWindowW(L"MoNativeHost", nullptr);
    if (h)
      PostMessageW(h, OPEN, 0, 0);
    return 0;
  }
  WNDCLASSW wc{};
  wc.lpfnWndProc = proc;
  wc.hInstance = instance;
  wc.lpszClassName = L"MoNativeHost";
  RegisterClassW(&wc);
  owner = CreateWindowW(wc.lpszClassName, L"墨译原生版", WS_POPUP, 0, 0, 1, 1,
                        nullptr, nullptr, instance, nullptr);
  if (!owner)
    return 1;
  taskbar = RegisterWindowMessageW(L"TaskbarCreated");
  config = loadSettings();
  bindKeys(config);
  trayLog("startup");
  PostMessageW(owner, INIT_TRAY, 0, 0);
  if (arg == L"--settings")
    PostMessageW(owner, OPEN, 0, 0);
  MSG msg{};
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    if (backup && IsDialogMessageW(backup, &msg))
      continue;
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  CloseHandle(guard);
  CoUninitialize();
  return 0;
}
