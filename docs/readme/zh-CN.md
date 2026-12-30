<img src="../../web/desktop/apps-512.png" width="96" height="96" alt="dockerNT 图标">

# dockerNT

[English](../../README.md) · **简体中文** · [繁體中文](zh-TW.md) · [日本語](ja.md) · [한국어](ko.md) · [Español](es.md) · [Русский](ru.md)

**在 x64 Linux 上运行 Windows 11 程序，不用虚拟机，桌面就在浏览器里。**

dockerNT 是一个用户态 NT 内核。它把未经修改的 Windows 程序和微软自己的 DLL 装进普通的 Linux 进程，x64 代码直接在处理器上运行，程序发出的系统调用由它响应。没有虚拟机。32 位程序也能运行。

**1.0.3 的新内容**: 悬浮球里的共享文件夹、3D 游戏的鼠标视角、声音单独走 UDP；修复了中转时没声音、网页黑屏和滚动撕裂。下一版的内容已经在 `trial` 镜像和下面的截图里：画面的线路也能选、Google 地图能显示、网络波动时画面更均匀。

![开始菜单和任务栏](../images/desktop-zh.jpg)

| 选择 Windows 的来源 | 悬浮球 |
| --- | --- |
| ![选择 Windows 的来源](../images/setup-zh.jpg) | <img src="../images/ball-zh.jpg" alt="悬浮球" width="260"> |

| 程序列表 | 单独标签页里的程序 |
| --- | --- |
| ![程序列表](../images/programs-zh.jpg) | ![单独标签页里的程序](../images/tab-zh.jpg) |

| 设置页 | 登录 |
| --- | --- |
| ![设置页](../images/settings-zh.jpg) | ![登录](../images/login-zh.jpg) |

| 窗口预览 | 任务管理器 |
| --- | --- |
| ![窗口预览](../images/preview-zh.jpg) | ![任务管理器](../images/taskmgr-zh.jpg) |

| 共享文件夹 | Google Chrome |
| --- | --- |
| ![共享文件夹](../images/files.jpg) | ![Google Chrome](../images/chrome.jpg) |

<img src="../images/phone-zh.jpg" alt="手机上的桌面" width="300">

[发布页](https://github.com/MCHyperCubeDev/DockerNT/releases) · [容器镜像](https://github.com/MCHyperCubeDev/DockerNT/pkgs/container/dockernt) · [详细说明（英文）](../run-x64.md) · [报告问题](https://github.com/MCHyperCubeDev/DockerNT/issues)

这些截图来自最新代码：桌面是 GitHub 测试机上真实的 Windows 11 26H2 中文版（个别截图是英文版）；登录、引导、设置和悬浮球是网页本身，配的是模拟桌面。

## 现状

dockerNT 还很年轻，很多程序暂时打不开。每个版本都用真实的中英文 Windows 11 26H2 自动测试。真实手机和显卡上测得很少，所以[你的反馈](https://github.com/MCHyperCubeDev/DockerNT/issues)在这里最有用。

| 方面 | 现在能用的 |
| --- | --- |
| 运行方式 | Docker；直接在 Linux 或 WSL 2 上运行；接受容器镜像的云平台 |
| Windows 来源 | 从微软下载、提取本机的 Windows（只读），或自己的 ISO、ESD、WIM 文件 |
| 桌面 | 图标、壁纸、窗口、剪贴板；大小和清晰度跟随你的屏幕 |
| 外壳 | 网页版 Windows 11 任务栏和开始菜单，带搜索和窗口预览，用 WinUIonWeb 制作 |
| 标签页 | 每个程序一个浏览器标签页，可以安装成应用 |
| 手机 | 十指多点触控、触摸键盘；悬浮球里看连接、显卡和流量 |
| 文件 | 共享文件夹：在网页里上传；在 Windows 里拖进“下载”即可在网页里下载 |
| 程序 | Microsoft Edge、Google Chrome、资源管理器、记事本、任务管理器、注册表编辑器、`cmd.exe` |
| 32 位程序 | 用 Windows 的 32 位部分运行，自动装好 |
| 图形 | Direct3D 11 通过 WebGPU 用打开网页的设备的显卡；否则用处理器 |
| 声音 | 程序的声音在浏览器里播放；录音是静音 |
| 网络 | UDP 直连或 TURN 中转，不通时走 TCP；弱网时先降画质、后减帧 |
| 共享使用 | 密码保护；公共模式（默认关闭）在所有人离开后把 Windows 恢复原状 |

dockerNT 运行 x64 和 32 位 x86 程序，不运行 ARM64 程序。

暂不支持：应用商店应用、用显卡跑 Direct3D 12、打印和录音。

**安全说明。** Windows 自己的安全边界（例如文件权限）在内部只保存、不强制执行。不要用 dockerNT 打开不信任的内容。直接运行时程序能访问你的文件，用 Docker 时只能访问容器内部。网页只通过 HTTPS 对外提供。

## 部署教程

需要 x64 处理器、4 GB 内存、约 15 GB 可用空间和 Windows 11 许可证。不需要虚拟机和 `--privileged`。

1. 从[发布页](https://github.com/MCHyperCubeDev/DockerNT/releases)下载 `dockernt-1.0.3-x64.zip` 并解压。
2. Windows 上启动 [Docker Desktop](https://www.docker.com/products/docker-desktop/)（或用管理员身份运行 `wsl --install -d Ubuntu-24.04`），双击 `dockernt.cmd`。浏览器自动打开，密码显示在启动窗口里。
3. 选择 Windows 的来源并接受微软的条款。zip 和镜像里不含任何 Windows 文件。装好后自动进入桌面。

Linux（Ubuntu 24.04）：

```sh
bash dockernt.sh            # 有 Docker 就用 Docker
bash dockernt.sh --direct   # 不用 Docker
```

只用 Docker，之后打开 <http://127.0.0.1:8080>：

```sh
docker run -d --name dockernt -p 127.0.0.1:8080:8080 -v dockernt:/data \
  --user 1000:1000 --cap-drop ALL --security-opt no-new-privileges \
  -e DOCKERNT_PASSWORD='...' ghcr.io/mchypercubedev/dockernt:1.0.3
```

云平台（例如 Altare）：镜像 `ghcr.io/mchypercubedev/dockernt:1.0.3`，端口 `8080`（HTTP 和 WebSocket），数据文件夹 `/data`（15 GB），内存 4 GB，启动命令留空。设置 `DOCKERNT_PASSWORD`（至少 12 个字符，不能全是数字，至少 6 种不同字符）和 `TZ`（例如 `Asia/Shanghai`）。

[详细的部署说明（英文）](../run-x64.md)

## 使用

点按是单击，长按是右键，单指滚动，双指缩放。页面边上的悬浮球里有帧率、延迟、画面声音键鼠的线路、流量、是否用了显卡、触摸键盘、共享文件夹、全屏、多标签页模式和设置。

其他命令有 `stop`、`reinstall`、`uninstall`，例如 `dockernt.cmd stop`。升级时用新版覆盖原目录，或改镜像标签；装好的 Windows 会保留。

## 工作原理

![dockerNT 的架构，从上到下：未修改的程序；Windows 自带的 DLL；用 seccomp 截获的系统调用；dockerNT 的内核、驱动和外壳；Linux 和浏览器](../images/dockernt-architecture.svg)

- **加载。** dockerNT 映射 `ntdll.dll` 和程序，准备好 Windows 本该准备的东西，其余交给微软自己的加载器。
- **系统调用。** seccomp 过滤器截获 Windows 代码的系统调用，由 dockerNT 处理。调用号在启动时从 DLL 里读出，因此不绑定某一个 Windows 版本。
- **进程。** 每个 Windows 进程是一个 Linux 进程。窗口、注册表改动和共享内核对象放在所有进程都映射的内存里。
- **外壳。** 桌面图标和文件夹窗口是微软的代码；任务栏和开始菜单是 dockerNT 自己的网页。
- **图形。** 微软的 Direct3D 运行库加载 dockerNT 的显示驱动，绘图交给浏览器的 WebGPU。不可用时由微软的软件渲染器绘制。
- **画面和声音。** 浏览器只接收变化的部分，自己解码视频，拖动窗口也在浏览器里完成。

[架构](../architecture.md)

## 文档

- [详细说明（英文）](../run-x64.md): 各种运行方式、设置和排错
- [架构](../architecture.md): 每个部分怎么工作
- [开发](../run-x64.md#build): 构建、命令行运行、调试、测试
- [路线图](../webnt-roadmap.md): 已完成和接下来要做的
- [版本记录](https://github.com/MCHyperCubeDev/DockerNT/releases): 每个版本带来了什么
- [PocketNT](../pocketnt.md): dockerNT 的上游项目

## 净室实现

dockerNT 由 PocketNT 的原创代码和我们的修改组成，依据公开文档、公开的结构布局，以及对 Windows 程序运行时行为的观察写成。不含微软代码，也不含任何微软文件。

## 致谢

感谢 everettjf 的 [PocketNT](https://github.com/everettjf/PocketNT)：它让 Windows 程序在 Android 上运行，dockerNT 就建立在它之上。

感谢 Furry-Xiyi 的 [WinUIonWeb](https://github.com/Furry-Xiyi/WinUIonWeb)：网页上的 WinUI 3 控件（Vue），带亚克力效果，MIT 许可证。dockerNT 的网页就是用它做的。想让你的网页应用有 Windows 11 的外观和手感，推荐试试，也欢迎给它点个星。

## 许可证

[GPL-3.0](../../LICENSE)，外加 PocketNT 关于名称和图标的[附加条款](../../ADDITIONAL-TERMS.md)。你可以使用、研究、修改和分享 dockerNT；基于它分发的东西要用同一许可证并附源码。许可证只覆盖 dockerNT，Windows 和你运行的程序各有自己的许可。

### 名称和图标

dockerNT（1.0 之前叫 WebNT）是 PocketNT 的修改版，使用自己的名称和图标。它是独立项目，与 PocketNT、Docker, Inc. 和微软无关。Windows 是微软的商标。
