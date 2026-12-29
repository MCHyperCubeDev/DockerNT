dockerNT 1.0.1（x64）

Windows
  1. 有 Docker Desktop：先启动它，再双击 dockernt.cmd
     没有 Docker：先用管理员身份运行 wsl --install -d Ubuntu-24.04，再双击 dockernt.cmd
     （装了 Docker 但不想用：在命令行运行 dockernt.cmd -Direct）
  2. 浏览器会打开 dockerNT 页面，输入窗口里显示的密码
  3. 第一次使用时在网页里选择系统文件来源：提取本机的 Windows（会请求一次管理员权限）、从微软下载（约 6 GB），
     或选择自己的 ISO/ESD 文件。装好后自动进入桌面。桌面出现之前不要关闭启动窗口

Linux（x64，Ubuntu 24.04）
  bash dockernt.sh             有 Docker 就用 Docker，否则直接运行
  bash dockernt.sh --direct    不用 Docker

桌面大小跟随浏览器窗口。页面边上有悬浮球，可以拖动，点开有全屏、手机输入法和运行状态。点一下页面后才有声音；录音是静音。浏览器支持 WebGPU 时，Edge 等程序用你这台电脑的显卡画；画面不对时，在网址末尾加 ?gpu=0 改用处理器。
停止 stop，补装本机的 Edge 用 edge，重装 reinstall，删除 uninstall，例如 dockernt.cmd stop 或 bash dockernt.sh stop
请预留约 15 GB 空间。升级：关掉启动窗口，用新版覆盖原目录，再双击 dockernt.cmd，装好的 Windows 会保留。1.1 之前装好的 Windows 缺少 32 位程序需要的文件，网页会先让你选从哪里补装，完成后才进入桌面。压缩包里没有微软的文件，你需要有 Windows 11 许可证。
直接运行时，桌面里的程序能访问当前用户的文件；用 Docker 时只能访问容器内部。


Windows
  1. With Docker Desktop: start it, then double-click dockernt.cmd
     Without: as an administrator run wsl --install -d Ubuntu-24.04, then double-click dockernt.cmd
     (dockernt.cmd -Direct does without Docker where it is installed)
  2. The browser opens dockerNT's page. The password is in the window
  3. The first time, choose on the page where Windows comes from: this computer's files (asks once for an administrator's
     permission), a download of 6 GB from Microsoft, or your own ISO or ESD file. The desktop follows by itself. Leave the
     window open until then

Linux (x64, Ubuntu 24.04)
  bash dockernt.sh             takes Docker if it runs, or else runs directly
  bash dockernt.sh --direct    does without Docker

The desktop is as large as the browser's window; the ball at its side opens full screen, a phone's keyboard and what goes on.
Sound begins with the first click on the page; recording is silent.
With WebGPU in the browser, programs such as Edge are drawn by its computer's GPU. If that looks wrong, add ?gpu=0 to the address.
Other commands: stop, edge (adds this computer's Edge to an older installation), x86 (adds what 32-bit programs need to one), reinstall, uninstall. Leave about 15 GB free. Nothing of Microsoft's is in this package: you need a license
for Windows 11. Run directly, the programs on the desktop can reach your files; in Docker only what is in the container.
