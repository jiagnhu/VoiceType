<p align="center">
  <img src="VoiceType.png" width="96" alt="VoiceType Icon" />
</p>

<h1 align="center">VoiceType</h1>

<p align="center">
  <strong>纯原生 Win32 C++17 极轻量离线语音输入工具（双模触发 · 24h 声纹唤醒待机 < 4 MB 内存）</strong>
</p>

<p align="center">
  离线运行 · 零代理依赖 · 中英混说与自动标点 · 个人声纹抗噪门控 · 长语音自动分段转写 · 黑曜石流光粒子胶囊 UI
</p>

---

## 核心特性

- **极致轻量化（纯原生 C++17，无 .NET / Python / Electron 运行时）**
  - 推理子进程按需预热与闲置自动释放，**24 小时语音唤醒待机私有提交内存仅 ~3.7 MB**（任务管理器私有工作集 < 1 MB）。
- **双模无缝共存**
  - **按住说话（Push-to-Talk）**：默认按住 `右 Alt`（可切换 `右 Ctrl` / `F8` / `F9` / `CapsLock`），松开即识别并自动粘贴到当前聚焦输入框；按 `Esc` 取消。
  - **24h 离线自定义语音唤醒**：纯 C++ 实现 `13-MFCC + Delta + CMVN + 对称带状 DTW` 匹配，说 3 遍任意自定义唤醒词即可完成录制与自适应校准，全程待机不加载 ONNX 模型。
- **个人声纹门控 + 250Hz 高通抗噪**
  - 录制唤醒词时同步提取个人基频（F0）与音色（MFCC 高斯分布）声纹档案。
  - 待机与口述期间通过 250Hz 高通滤波 + 谐波声纹校验，过滤笔记本风扇、空调底噪、键盘声与他人语音，防止误唤醒或被环境噪音声卡住不结束。
- **智能停顿判断（无焦虑倒计时）**
  - 自动结合语长、中途续说节奏与尾音拖音（如“呃—— / 就是——”的平稳/微扬基频）动态调整收尾宽容度；也支持随时按 `Enter` 或 `右 Alt` 立刻提前结束识别。
- **长语音自动分段转写（最长支持 2 分钟连续口述）**
  - 超过 22 秒的音频自动在 12–22 秒区间寻找能量最低的自然停顿点切分，逐段送入 `SenseVoice-Small (int8)` 解码并无缝拼接，彻底解决非自回归模型超过 30 秒退化丢字的问题。
- **保护蓝牙耳机音质**
  - 默认优先锁定本机 Realtek 麦克风阵列，24 小时待机不会触发蓝牙耳机 HFP 通话降质模式。
- **黑曜石流光粒子悬浮胶囊**
  - 基于 `UpdateLayeredWindow` 逐像素透明渲染，青紫极光流光音波 + 36 颗星尘彗尾粒子，不抢占输入框焦点，隐藏时 0% CPU。

---

## 快速开始

### 1. 下载离线模型与 `sherpa-onnx` 运行时 DLL

仓库不包含 228 MB 的 ONNX 模型文件与二进制 DLL，请先运行脚本自动下载：

```powershell
powershell -ExecutionPolicy Bypass -File .\download-deps.ps1
```

下载完成后目录应包含：
- `model\model.int8.onnx`（阿里 `SenseVoice-Small` int8 量化离线模型）
- `model\tokens.txt`
- `sherpa-onnx-c-api.dll`
- `onnxruntime.dll`

### 2. 编译 `VoiceType.exe`

需安装任意 MinGW-w64 工具链（推荐使用绿色便携版 [w64devkit](https://github.com/skeeto/w64devkit)）：

```powershell
powershell -ExecutionPolicy Bypass -File .\build.ps1
# 若 g++ 不在系统 PATH 中，可指定工具链 bin 目录：
powershell -ExecutionPolicy Bypass -File .\build.ps1 -ToolchainBin "C:\path\to\w64devkit\bin"
```

### 3. 运行与使用

1. 双击运行 `VoiceType.exe`，程序常驻右下角系统托盘。
2. **快捷键输入**：点击任意输入框 → 按住 `右 Alt` 说话 → 松开自动输入。
3. **24h 语音唤醒**：右键托盘图标 → `语音唤醒（24h待机）` → `录制唤醒词（说 3 遍）`，录制完成后随时喊一声唤醒词即可免按键直接口述。
4. 托盘右键支持切换快捷键、唤醒灵敏度、停顿节奏、模型内存释放策略、剪贴板自动恢复与开机自启。

---

## 文件结构

| 文件 | 说明 |
| --- | --- |
| `VoiceType.cpp` | 主程序：Win32 托盘、双模音频引擎、流光胶囊 UI、命名管道 ASR 推理子进程与长音频自动分段 |
| `WakeWordEngine.h` | 纯 C++17 离线唤醒词与个人声纹引擎（MFCC + Delta + CMVN + 对称 DTW + F0/音色声纹校验） |
| `c-api.h` | `sherpa-onnx` C API 头文件 |
| `VoiceType.rc` / `VoiceType.ico` / `VoiceType.png` | 应用图标资源 |
| `download-deps.ps1` | 一键下载 `SenseVoice-Small (int8)` 模型与 `sherpa-onnx` 运行时 DLL |
| `build.ps1` | 一键编译脚本（MinGW-w64 / w64devkit） |

---

## 致谢

- [sherpa-onnx](https://github.com/k2-fsa/sherpa-onnx) — 高性能离线语音推理框架
- [SenseVoice](https://github.com/FunAudioLLM/SenseVoice) — 阿里通义开源多语言语音理解模型

## License

[MIT](LICENSE)
