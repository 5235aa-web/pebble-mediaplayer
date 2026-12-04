<div align="center">
  <img src="assets/pebble.png" alt="Pebble Logo" width="88" />
  <h1>Pebble</h1>
  <p><strong>一款轻量级、现代UI、具备硬核画质解码能力的 Windows 影院播放器。</strong></p>
  <p>
    <strong>简体中文</strong> · <a href="README.en.md">English</a>
  </p>
</div>

---

## 界面预览

<table>
  <tr>
    <td align="center">
      <img src="docs/1.png" alt="白天模式 · 苍翠主题" /><br />
      <sub><b>白天模式 · 苍翠主题</b></sub>
    </td>
    <td align="center">
      <img src="docs/2.png" alt="光学遥测 HUD" /><br />
      <sub><b>白天模式 · 鎏金主题与光学遥测 HUD</b></sub>
    </td>
  </tr>
  <tr>
    <td align="center">
      <img src="docs/3.png" alt="夜间模式 · 英文控制面板" /><br />
      <sub><b>夜间模式 · 画质与色彩调节（EN）</b></sub>
    </td>
    <td align="center">
      <img src="docs/4.png" alt="夜间模式 · 中文控制面板" /><br />
      <sub><b>夜间模式 · 画质与色彩调节（简体中文）</b></sub>
    </td>
  </tr>
</table>

---

## 快速使用（推荐直接下载 Release）

无需安装复杂运行库，绿色解压即用：

1. 前往本仓库右侧的 **[Releases](../../releases)** 页面，下载最新发布的压缩包。
2. 将压缩包解压到任意文件夹。
3. 双击 **`pebblemedia.exe`** 即可直接打开播放！

> **可选 — 添加到 Windows 右键菜单与「打开方式」：**  
> 在播放器内按 `Ctrl + K` 打开命令面板，选择 **「添加到系统右键菜单与「打开方式」」**（或在命令行运行一次 `pebblemedia.exe --register-shell`）。之后如果移动了文件夹位置，再执行一次即可自动更新路径。

---

## 核心特色

### 1. 极致轻量、秒开不臃肿
- **纯原生 C++23 宿主**：基于 **Win32 + DirectComposition** 透明分层合成窗口打造，主程序 `pebblemedia.exe` 体积不到 **1 MB**。
- **零浏览器内核冗余**：前端界面复用 Windows 系统自带的 Edge **WebView2**，告别 Electron 类播放器动辄几百 MB 的打包体积与高内存占用，本地播放与网络挂载均直连系统原生接口（`WinHTTP` / `MPR`），无常驻后台进程。

### 2. 现代影院级界面设计
- **悬浮磨砂玻璃 HUD**：无边框 DWM 圆角窗口、悬浮控制岛与胶囊标题栏，指针离开后界面与光标自动隐身，并通过精确热区穿透保证零遮挡。
- **白天 / 夜间模式与 5 种主题色**：支持一键切换昼夜模式（`D`）、5 款宝石主题色（`G`：鎏金 / 苍翠 / 玫瑰 / 钴蓝 / 岩灰），以及中英双语即时切换。
- **效率交互**：自带 `Ctrl + K` 全局命令面板（搜命令、跳章节、直接粘贴媒体路径/URL）与 `Tab` 光学遥测卡片（实时查看解码器、色彩空间、色调映射、帧率与丢帧数）。

### 3. 强悍的视频与音频播放能力（`libmpv` + `libplacebo`）
- **零拷贝硬解管线**：采用 `gpu-next` + `d3d11` + `d3d11va` 硬件解码，流畅应对高码率 4K UHD / HEVC Main10 原盘片源。
- **HDR 色调映射与高阶缩放**：内置 `libplacebo` 色调映射（支持 `spline`、`bt.2390`、`hable` 等模式及 DXGI HDR10 直出）、`ewa_lanczossharp` 锐化缩放、动漫去色带预设、画面旋转与实时色彩调校。
- **字幕与音频增强**：`libass` 特效字幕渲染、`uchardet` 智能字符集识别（自动防外挂字幕乱码）、字幕延迟与缩放微调；WASAPI 音频输出配合动态响度增强（`B`）。
- **专业播控细节**：支持单帧步进（`.` / `,`）、A-B 片段循环（`L`）、`0.25×`–`4.0×` 倍速、含字幕 PNG 截图（`S`），以及支持断点记忆的播放队列。

### 4. 开箱即用的网络挂载中心（`Ctrl + U`）
无需在本地硬盘预先下载整部影片，直接挂载 NAS、服务器或网盘库即可原画秒播：
- **WebDAV**：完整 `PROPFIND` 目录浏览，支持 Basic / Digest / NTLM 鉴权，并支持内网自签名 HTTPS 证书忽略开关。
- **AList / OpenList**：原生 API 对接，自动获取真实直链并透传网盘所需的自定义请求头（兼容百度网盘、115、PikPak、夸克等各类网盘聚合）。
- **SMB 局域网共享**：支持 `\\host\share` 与 `smb://host/share`，可选账号密码认证，走 Windows UNC 路径满速直读内网大文件。
- **HTTP 目录索引 & 流媒体直链**：支持解析 Nginx / Caddy / Apache 自动目录页，也可直接粘贴播放 `http(s)://`、`rtsp://`、`rtmp://` 网络流。
- **追剧友好**：自动匹配并挂载同目录远端字幕，支持一键将同目录剧集入队连播，历史队列重启后自动重新解析最新直链并延续上次进度。

---

## 常用快捷键

| 快捷键 | 功能 | 快捷键 | 功能 |
| :--- | :--- | :--- | :--- |
| `Ctrl + O` | 打开本地视频 / 音频 | `Ctrl + U` | 打开网络挂载中心 |
| `Ctrl + K` | 打开命令面板 | `Space` | 播放 / 暂停 |
| `←` / `→` | 快退 / 快进 | `↑` / `↓` | 音量加 / 减 |
| `M` / `B` | 静音 / 音量增强 | `F` / 双击 | 全屏切换 |
| `T` / `D` / `G` | 置顶 / 昼夜模式 / 主题色 | `P` / `Tab` | 播放队列 / 光学遥测 HUD |
| `C` / `Z` / `X` | 显示隐藏字幕 / 字幕延迟 ±0.1s | `L` / `R` / `S` | A-B 循环 / 旋转 90° / 截图 |
| `.` / `,` | 下一帧 / 上一帧 | `PgUp` / `PgDn` | 上一章节 / 下一章节 |

---

## 从源码编译

### 环境要求
- Windows 10 / 11（x64）
- Visual Studio 2022 及以上（MSVC C++23 工具链）
- CMake 3.26+ 与 Ninja
- [vcpkg](https://github.com/microsoft/vcpkg)（依赖 `wil`、`unofficial-webview2`）
- 自行准备与 `third_party/libmpv/libmpv.lib` 匹配的 `libmpv-2.dll` 放入 `third_party/libmpv/` 目录

### 编译命令
```powershell
cmake --preset msvc-release
cmake --build --preset msvc-release
```

编译产物位于 `build/release/`（分发时仅需携带 `pebblemedia.exe`、`libmpv-2.dll`、`WebView2Loader.dll` 与 `ui/` 目录）。

---

## 开源协议

本项目基于 [Apache License 2.0](LICENSE) 开源。
