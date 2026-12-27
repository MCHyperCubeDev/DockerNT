WebNT x64

Windows
  1. 有 Docker Desktop：先启动它，再双击 webnt.cmd
     没有 Docker：先用管理员身份运行 wsl --install -d Ubuntu-24.04，再双击 webnt.cmd
     （装了 Docker 但不想用：在命令行运行 webnt.cmd -Direct）
  2. 选择系统文件来源：1 提取本机的 Windows（会请求一次管理员权限）；2 从微软下载，约 6 GB
  3. 浏览器会打开桌面页面，输入窗口里显示的密码

Linux（x64，Ubuntu 24.04）
  bash webnt.sh             有 Docker 就用 Docker，否则直接运行
  bash webnt.sh --direct    不用 Docker

停止 stop，重装 reinstall，删除 uninstall，例如 webnt.cmd stop 或 bash webnt.sh stop
请预留约 15 GB 空间。压缩包里没有微软的文件，你需要有 Windows 11 许可证。
直接运行时，桌面里的程序能访问当前用户的文件；用 Docker 时只能访问容器内部。


Windows
  1. With Docker Desktop: start it, then double-click webnt.cmd
     Without: as an administrator run wsl --install -d Ubuntu-24.04, then double-click webnt.cmd
     (webnt.cmd -Direct does without Docker where it is installed)
  2. Choose where Windows comes from: 1 this computer's files (asks once for an administrator's permission), 2 a download of 6 GB
  3. The browser opens the desktop's page. The password is in the window

Linux (x64, Ubuntu 24.04)
  bash webnt.sh             takes Docker if it runs, or else runs directly
  bash webnt.sh --direct    does without Docker

Other commands: stop, reinstall, uninstall. Leave about 15 GB free. Nothing of Microsoft's is in this package: you need a license
for Windows 11. Run directly, the programs on the desktop can reach your files; in Docker only what is in the container.
