# dockerNT

[English](../../README.md) · **简体中文** · [繁體中文](zh-TW.md) · [日本語](ja.md) · [한국어](ko.md) · [Español](es.md) · [Русский](ru.md)

**在 x64 Linux 上运行 Windows 11 程序，不用虚拟机，桌面就在浏览器里。**

dockerNT 是一个用户态 NT 内核，直接响应 Windows 自带 DLL 的系统调用。未经修改的 x64 程序直接在处理器上运行。

![任务栏和开始菜单](../images/desktop.jpg)

## 特点

- **不用虚拟机。** 不需要 KVM、`--privileged` 或 root，普通容器就能运行。64 位和 32 位程序都能跑。
- **三种运行方式。** Docker；直接在 Linux 或 WSL 2 上运行；只接受容器镜像的云平台。
- **网页版 Windows 11 任务栏和开始菜单，** 带窗口预览。支持声音和全屏，桌面大小和清晰度跟随你的屏幕。
- **每个程序一个标签页。** 每个程序可以单独开一个浏览器标签页，还能从浏览器安装成独立应用。
- **手机和平板。** 最多十指的多点触控；悬浮球里有触摸键盘、连接方式、显卡状态和流量。
- **为慢网络做了优化。** 视频由浏览器解码，拖动的窗口由浏览器合成；声音和输入走单独的连接，能通时走 UDP。
- **用你自己的显卡绘制。** Edge、Chrome 等 Direct3D 11 程序可以通过 WebGPU 用打开网页的设备的显卡绘制。
- **公共模式。** 默认关闭：所有人离开后，Windows 自动恢复原状。
- **三种 Windows 来源。** 从微软下载、提取本机的 Windows（只读），或使用自己的 ISO、ESD、WIM 文件。
- **不含任何微软文件。** 你需要有 Windows 11 许可证。

**开发版已有、下一版发布：** 网页设置页、TURN 中转和 UDP/TCP 手动选择、弱网时先降画质保帧率，以及实验功能“直接传输绘制指令”。

| 每个程序一个标签页 | 设置页（下一版） |
| --- | --- |
| ![每个程序一个标签页](../images/programs.jpg) | ![设置页（下一版）](../images/settings.jpg) |

| Edge | 悬浮球 |
| --- | --- |
| ![Edge](../images/edge.jpg) | <img src="../images/ball.jpg" alt="悬浮球" width="220"> |

已经试过：Edge、Chrome、资源管理器、记事本、任务管理器、`cmd.exe`

## 部署教程

需要 x64 处理器、4 GB 内存和约 15 GB 可用空间。从[发布页](https://github.com/MCHyperCubeDev/DockerNT/releases)下载 `dockernt-1.0.1-x64.zip` 并解压。

### Windows

1. 启动 [Docker Desktop](https://www.docker.com/products/docker-desktop/)。没有 Docker 的话，用管理员身份运行 `wsl --install -d Ubuntu-24.04`。
2. 双击 `dockernt.cmd`，浏览器会自动打开，密码显示在启动窗口里。
3. 选择 Windows 的来源。装好后会自动进入桌面。

### Linux（Ubuntu 24.04）

```sh
bash dockernt.sh            # 有 Docker 就用 Docker
bash dockernt.sh --direct   # 不用 Docker
```

### 只用 Docker，不下载 zip

```sh
docker run -d --name dockernt -p 127.0.0.1:8080:8080 -v dockernt:/data \
  --user 1000:1000 --cap-drop ALL --security-opt no-new-privileges \
  -e DOCKERNT_PASSWORD='...' ghcr.io/mchypercubedev/dockernt:1.0.1
```

然后打开 <http://127.0.0.1:8080>。

### 云平台（例如 Altare）

| 栏目 | 填写 |
| --- | --- |
| 镜像 | `ghcr.io/mchypercubedev/dockernt:1.0.1` |
| 端口 | `8080`（HTTP 和 WebSocket） |
| 数据文件夹 | `/data`，15 GB |
| 内存 | 4 GB |
| 启动命令 | 留空 |
| `DOCKERNT_PASSWORD` | 至少 12 个字符，不能全是数字，至少 6 种不同的字符 |
| `TZ` | 时区，例如 `Asia/Shanghai`；不填是 UTC |

打开应用的网址，登录后选择从微软下载。启动失败时，网页会写明原因。请只通过 HTTPS 对外提供这个网页。

## 使用

- 其他命令有 `stop`（停止）、`reinstall`（重装）、`uninstall`（删除），例如 `dockernt.cmd stop`。
- **升级：** 关掉启动窗口，用新版覆盖原目录，再重新启动。云平台上改镜像的版本标签即可。装好的 Windows 会保留。
- **怎么看有没有用显卡：** 点一下页面边上的悬浮球，弹出的窗口里会写明。也可以在桌面里的 Edge 打开 `edge://gpu`。`dockerNT Graphics` 表示用了你的显卡，`Microsoft Basic Render Driver` 或 “Software only” 表示用的是处理器。改动后要重开 Edge；在网址末尾加 `?gpu=0` 可以关闭显卡绘制。

[详细说明（英文）](../run-x64.md)

## 已知限制

- 不支持应用商店应用，Direct3D 12 不能用显卡；录音是静音。
- WebGPU 绘制主要用软件显卡测试，真实显卡和手机上测试得很少。
- 1.0.1 版本在走 UDP 时视频可能卡顿，可在网址末尾加 `?udp=0`。
- 内部不强制执行 Windows 自己的安全边界（例如文件权限），请不要打开不信任的内容。直接运行时，程序能访问你的文件；用 Docker 时只能访问容器内部。

## 推荐：WinUIonWeb

dockerNT 的网页（登录、安装引导、设置和悬浮球）用的是 Furry-Xiyi 的 [WinUIonWeb](https://github.com/Furry-Xiyi/WinUIonWeb)：网页上的 WinUI 3 控件（Vue），带亚克力效果，MIT 许可证。想让你的网页应用有 Windows 11 的外观和手感，推荐试试，也欢迎给它点个星。

## 更多

[构建和细节](../run-x64.md) · [架构](../architecture.md) · [路线图](../webnt-roadmap.md) · [报告问题](https://github.com/MCHyperCubeDev/DockerNT/issues)

dockerNT 在 1.0 之前叫 WebNT，由在 Android 上运行 Windows 程序的 [PocketNT](../pocketnt.md) 衍生而来。许可证：[GPL-3.0](../../LICENSE)。本项目与 Docker, Inc. 和微软无关。
