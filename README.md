# 墨译 MoTranslate
演示视频：https://www.bilibili.com/video/BV1KbS8zzEQ5/?vd_source=96d54a62225979f0ab7126f334b03f04#reply117842611603153
没找到让人满意的屏幕翻译软件，就和 AI 一起写了一个。

目前只接了 DeepSeek 开放平台的接口，如果有用的话会继续完善。

（参考了 Snipaste 和 Immersive Translate）

[English version below ↓](#english)

---

## 怎么用

框选一块屏幕，译文会直接贴在原文旁边。

不是另开窗口那种，是长在画面里。

四个键：

| 快捷键 | 做什么 |
|---|---|
| `Alt + F12` | 普通截图，复制加贴图，不联网 |
| `Ctrl + Alt + F1` | 截图翻译，生成双语贴图 |
| `Ctrl + Alt + F2` | 框选悬浮，只显示中文，鼠标能直接点穿 |
| `Ctrl + Alt + F3` | 翻译鼠标所在整块屏幕，不用框选 |

都能改。悬浮的两个键再按一次就清掉。

框选的时候松手直接完成，按住 Shift 才能微调。

---

## 为什么不用现成的

试过一些。要么是识别完再翻译，英文单词被拆得七零八落；要么翻译结果另开一页，看游戏界面的时候得来回切。

参考 Immersive Translate 的思路，做了个"译文覆盖在原位置"的版本。参考 Snipaste 的思路，做了贴图和穿透悬浮。

最后还是自己写。

---

## 几个地方花的时间比较久

**公式不能被乱画。** 一开始模型会把数学公式也当成文字返回，然后在原图上重画一遍，整个页面全乱了。后来加了识别，公式区域直接跳过，原文不动。

**位置得自己算。** 模型只说"这句话大概在左上方"，真正落在哪个像素得本地算。找文字带、避开图标、找空白处，白底文档还要防着盖住已有笔画。这块改了很多轮。

**双语并排，不替换原文。** 中文贴在英文附近的空位，原文完整保留，方便对照。

**体积。** 一开始的 Python 版本 286 MB，装完 Qt 和离线模型之后就没法叫"小工具"了。后来砍掉不用的部分，再全部用 C++ 重写，最后是 751 KB，单个 exe，双击就开。

---

## 下载

Releases 里有打包好的 `MoTranslate-Native-Windows-x64.zip`，解压直接运行 `MoTranslate.exe`。

也可以直接下单个 `MoTranslate.exe`，不用解压。

Windows 10/11 x64。不需要管理员权限。不需要装 Python、Qt、OCR。

第一次跑要填 DeepSeek 的 API Key，右键托盘图标进设置。

如果之前用过 Python 版本，原生版会尝试读它的加密配置，快捷键也能沿用。

托盘万一起不来，会出现一个备用窗口，快捷键照常能用，托盘恢复后窗口自己关掉。诊断日志在 `%LOCALAPPDATA%\MoTranslate\native-tray.log`。

---

## 实现

纯 C++20 加 Win32，没用任何第三方运行时。

截屏 GDI，图片编码 WIC，文字用 DirectWrite 和 Direct2D 画，网络走 WinHTTP，密钥用 Windows 自带的 DPAPI 加密。模型是 `deepseek-flash`，关掉深度思考，流式返回，一次请求。

图片大了先压。超过 180,000 像素压成 JPEG，最长边 2048；小的直接 PNG。

```
src/
├── main.cpp        托盘、热键、设置、任务调度
├── capture.cpp     截屏、框选
├── api.cpp         编码、请求、流式解析
├── bands.hpp       灰度投影、文字带
├── layout.cpp      位置打分、避让、绘制
├── pin.cpp         贴图和悬浮层
├── storage.cpp     配置、剪贴板、PNG、加密
└── tests.cpp       离线自检
```

自己编译需要 LLVM-MinGW x64，跑 `build.cmd` 就行。也可以用 `CMakeLists.txt` 走标准 CMake 流程。

---

## 离线能测

不用联网也不用真钥匙：

```bat
MoTranslate.exe --self-test
MoTranslate.exe --replay input.png response.txt preview.png
```

回放用的响应是每行一段的文本：

```
左,上,右,下,方向|译文
```

坐标 0–1000，方向是 A/B/L/R。

---

## 现在还有问题的地方

- 悬浮是静态的，画面滚动了得重新截
- 位置是算出来的，密集列表偶尔会贴错行
- 独占全屏的游戏可能截不到
- 没做代码签名，第一次运行 Windows 可能提示 SmartScreen

---

## 打算继续做的

- 更多翻译接口
- 悬浮跟随画面
- 位置算法再调

有人在用就继续。

---

## 说明

墨译不会自动切别的翻译服务，不会执行截图里的指令，截图只发给 DeepSeek 用于翻译。

API Key 用 Windows DPAPI 加密，绑当前账户。截图不自动存盘。没有开机启动，没有后台轮询，没有自动更新。

内嵌的 nlohmann/json 是 MIT 协议。构建用的 LLVM-MinGW 协议文本在 `LLVM-LICENSE.TXT` 里。

---
---

# English

> **MoTranslate** — screen translation that puts the Chinese right next to the original.

Couldn't find a screen translator I actually liked, so I built one with AI.

Right now it only supports the DeepSeek open platform API. If people use it, I'll keep improving it.

(Inspired by Snipaste and Immersive Translate.)

---

## How it works

Select any area of your screen. The translation is drawn directly next to the original text — not in a separate window, but literally on top of the picture.

Four hotkeys:

| Hotkey | What it does |
|---|---|
| `Alt + F12` | Plain capture — copy and pin to screen, no network |
| `Ctrl + Alt + F1` | Capture and translate — produces a bilingual pin |
| `Ctrl + Alt + F2` | Selection overlay — Chinese only, click-through |
| `Ctrl + Alt + F3` | Translate the whole monitor under the cursor, no selection needed |

All hotkeys are configurable. Press either overlay hotkey again to clear it.

Release the mouse to finish a selection; hold Shift if you need to fine-tune.

---

## Why not an existing tool

I tried a few. Either the text was recognised first and then translated, which shredded English words into fragments; or the result opened in a separate page, which means switching back and forth while looking at a game screen.

I took the "translation overlaid in place" idea from Immersive Translate, and the pinning and click-through overlay ideas from Snipaste.

In the end I just wrote it.

---

## What took the longest

**Formulas must not get redrawn.** At first the model treated math as text and returned it too, so the whole page was redrawn and became a mess. Now formulas are detected and skipped — the original stays untouched.

**Positioning is computed locally.** The model only says "this line is roughly upper-left"; which exact pixels to use is decided on your machine. Finding text bands, avoiding icons, locating whitespace, and on white documents avoiding existing strokes. Many rounds on this.

**Bilingual side by side, never replacing the original.** The Chinese is placed in nearby free space, and the original stays fully readable for comparison.

**Size.** The first Python build was 286 MB — after Qt and the offline model, it was hard to call it a small tool. I cut the unused parts, then rewrote everything in C++. The result is 751 KB, a single exe, double-click to run.

---

## Download

Grab `MoTranslate-Native-Windows-x64.zip` from Releases and run `MoTranslate.exe`.

You can also download the standalone `MoTranslate.exe` — no unzip needed.

Windows 10/11 x64. No administrator rights required. No Python, Qt, or OCR needed.

On first run, enter your DeepSeek API key: right-click the tray icon → Settings.

If you used the earlier Python build, the native version will try to read its encrypted config and reuse your hotkeys.

If the tray icon fails to appear, a fallback window shows up — hotkeys still work, and the window closes itself once the tray recovers. Diagnostics go to `%LOCALAPPDATA%\MoTranslate\native-tray.log`.

---

## Implementation

Pure C++20 and Win32, no third-party runtime.

GDI for capture, WIC for image encoding, DirectWrite and Direct2D for text, WinHTTP for networking, Windows DPAPI for the API key. The model is `deepseek-flash` with thinking disabled, streamed in a single request.

Large images are compressed first: anything over 180,000 pixels becomes JPEG (longest side 2048), smaller ones stay PNG.

```
src/
├── main.cpp        tray, hotkeys, settings, job scheduling
├── capture.cpp     screen capture, selection UI
├── api.cpp         encoding, requests, streaming parser
├── bands.hpp       grayscale projection, text bands
├── layout.cpp      placement scoring, collision, drawing
├── pin.cpp         pins and overlay layers
├── storage.cpp     config, clipboard, PNG, encryption
└── tests.cpp       offline self-test
```

Building requires LLVM-MinGW x64. Just run `build.cmd`, or use `CMakeLists.txt` for a standard CMake flow.

---

## Offline testing

No network and no real key needed:

```bat
MoTranslate.exe --self-test
MoTranslate.exe --replay input.png response.txt preview.png
```

The replay response is plain text, one segment per line:

```
left,top,right,bottom,side|translation
```

Coordinates run 0–1000; side is A/B/L/R.

---

## Known issues

- The overlay is static — if the page scrolls, capture again
- Placement is computed, so dense lists can occasionally land on the wrong row
- Exclusive-fullscreen games may not be captured
- Not code-signed, so Windows may show a SmartScreen prompt on first run

---

## Planned

- More translation backends
- Overlay that follows the screen
- Further tuning of placement

I'll keep going as long as people use it.

---

## Notes

MoTranslate never switches to other translation services on its own, never executes instructions found in screenshots, and only sends the image to DeepSeek for translation.

The API key is encrypted with Windows DPAPI, bound to the current account. Screenshots are never auto-saved. No startup entries, no background polling, no auto-update.

Bundled nlohmann/json is under the MIT license. LLVM-MinGW's license text is in `LLVM-LICENSE.TXT`.
