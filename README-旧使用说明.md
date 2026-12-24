# 墨译 · C++ 原生版 1.0 RC1

Windows 10（建议 22H2）/ 11 x64。直接运行 MoTranslate.exe，不需管理员权限、不需要安装 Python、Qt、Snipaste、OCR 或离线模型。无自动更新、无开机启动。未进行商业代码签名。

## 首次使用

1. 先从托盘退出 Python 版，以免全局热键冲突。已有贴图不跨进程迁移，请先保存需要保留的图片。双击 EXE。左键托盘图标普通截图，右键菜单进入设置。重复启动会打开设置。
2. 优先读取 `%LOCALAPPDATA%\MoTranslate\native.json`；没有原生设置时，尝试读取同一 Windows 账户的 Lite 加密配置和前四组快捷键。密钥不写入程序、不随压缩包分发。首次保存后原生设置独立，不改 Python 版本的文件。清除原生密钥不会清除 Python 版或吊销服务端密钥。
3. 按需点“测试样图”：仅向 DeepSeek 发送生成的 Hello, world! 图片，会产生一次 API 请求。输入新密钥后点保存。热键支持 F1–F24 以及 Ctrl、Alt、Shift 与字母、数字、空格、功能键的组合。若有冲突请退出占用程序或改键。

## 默认操作

- Alt + F12：普通截图。拖选松手立即复制并原地贴图，不联网。按住 Shift 可微调选框，回车或双击确认，Esc / 右键取消。
- Ctrl + Alt + F1：截图并翻译。模型流式返回，原图保留，可切换原图/译图。译图视窗初始与原选区同宽高，额外内容在下方可用 Shift + 滚轮查看。
- Ctrl + Alt + F2：框选悬浮。只显示文字和描边，不拦截鼠标；再次按键清除或取消。
- Ctrl + Alt + F3：鼠标所在显示器的整屏悬浮，无需框选。再按一次清除。不含 F4 功能。
- 托盘不可用时会出现备用窗口，已注册的快捷键照常可用；托盘恢复后窗口自动关闭。诊断信息写在 `%LOCALAPPDATA%\MoTranslate\native-tray.log`。
- 贴图：单击选中、拖动、双击或 Esc 关闭，悬停显示 ×；鼠标滚轮等比缩放。Ctrl+C 复制、Ctrl+S 另存为 PNG。右键调整透明度、切换原图和译图、启用鼠标穿透；可从托盘恢复穿透或清除全部。
- 悬浮是静态的，页面滚动或游戏移动后需清除重截；不录屏、不持续请求。独占全屏、受保护窗口或硬件叠加层可能黑屏，建议使用无边框窗口。定位是近似的，复杂背景有可能漏译、错位；悬浮区域无空间时请扩大选区或改用翻译贴图。

## 隐私

普通截图仅写剪贴板和贴图；所有截图均不自动落盘。启用翻译后会发送当前选区图片（全屏模式包括整个目标显示器上的通知、聊天等）到 https://api.deepseek.com/chat/completions，模型 deepseek-flash，关闭深度思考。大图缩小压缩，采用 SSE 单请求。取消不能撤回已上传的内容或保证不计费。确认无敏感信息再使用全屏模式。不要分享自己的配置文件。

## 构建及验证

本次实际使用 llvm-mingw 20261215 UCRT x86_64（Clang 23.1.8）的 clang++ 和 windres。将官方工具链 bin 加入构建终端 PATH 或放在项目下同名工具链目录，运行 build.cmd。输出 bin\MoTranslate.exe。源码包含 nlohmann/json 3.12.0 头和 MIT 许可，编译器和旧项目不在源码包内。标准 CMake 工程为可选入口，本轮仅验证 build.cmd。

- MoTranslate.exe --self-test：在当前目录写 self-test.log，仅使用合成图和假密钥，不调用在线服务或读真实配置。退出码 0 代表成功。
- MoTranslate.exe --replay 输入图片 路径到响应.txt 输出.png：仅本地回放，响应为 UTF-8 每行 `左,上,右,下,B|译文`，范围 0–1000，方向 A/B/L/R。输出指定 PNG 并写 replay.log。请使用新的输出路径。
- 源码包 verify 中两个可选开发测试脚本需另备 Python：smoke.py 使用临时本地配置测试托盘与快捷键；loopback.py 使用本地回环假服务、合成图和测试凭据，不使用真实密钥。使用软件本身无需 Python。

依赖与许可详见压缩包内 LICENSE.json.txt、LLVM-LICENSE.TXT。LLVM MinGW：https://github.com/mstorsjo/llvm-mingw/releases/tag/20261215 。
