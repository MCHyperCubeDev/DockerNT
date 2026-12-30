# Runs the desktop in Docker, or without it in WSL 2.
#   dockernt [start|stop|edge|x86|reinstall|uninstall] [-Docker|-Direct] [-Source local|download|FILE] [-Port 8080] [-NoBrowser]
# Without -Docker or -Direct it takes Docker if that is installed. -Direct takes the default distribution of WSL, or -Distro NAME.
# Where Windows comes from is asked in the browser the first time, or said with -Source: "local" takes the files of the Windows this computer runs, "download"
# is 6 GB from Microsoft, FILE is an ISO, ESD or WIM file. Nothing of this computer's Windows is changed: the containers see its folders
# read-only, and only while the files are copied into a volume of Docker's or into WSL.
# "edge" adds the Edge of this Windows to a Windows that was installed without.
# A Windows that was installed with a dockerNT before 1.1 has no part for 32-bit programs. "start" asks for it in the same way before the
# desktop comes, and "x86" adds it without a question, from "local" without -Source. It has to be the same Windows.
# "hives -Folder DIR" is for dockernt.sh in WSL: only writes the copy of the registry.
param([string]$Command = 'start', [string]$Source = '', [int]$Port = 8080, [switch]$NoBrowser, [switch]$Docker, [switch]$Direct,
      [string]$Distro = '', [string]$Folder)
$ErrorActionPreference = 'Stop'
$image = 'webnt'; $volume = 'webnt-data'; $name = 'webnt'
$zh = (Get-UICulture).Name -like 'zh*'
function Say($english, $chinese) { if ($zh) { Write-Host $chinese } else { Write-Host $english } }
function Stop-With($english, $chinese) { Say $english $chinese; exit 1 }
# What docker says on its error stream is no error of PowerShell's.
function Docker-Quietly { $ErrorActionPreference = 'Continue'; & docker @args 2>$null | Out-Null; $LASTEXITCODE -eq 0 }

# Nothing the containers do needs a privilege. Docker's own filter of system calls stays on.
$limits = '--user', '1000:1000', '--cap-drop', 'ALL', '--security-opt', 'no-new-privileges'
# What entry.sh takes from the environment, where it is set in ours: set DOCKERNT_PUBLIC=1, then dockernt.
$settings = 'DOCKERNT_ADMIN_PASSWORD', 'DOCKERNT_PUBLIC', 'DOCKERNT_PUBLIC_MINUTES', 'DOCKERNT_NO_PASSWORD', 'DOCKERNT_GPU', 'DOCKERNT_UDP', 'DOCKERNT_COMMANDS',
    'DOCKERNT_TURN_KEY_ID', 'DOCKERNT_TURN_KEY', 'DOCKERNT_TURN', 'DOCKERNT_TURN_GB'

function Test-Docker {
    if (-not (Get-Command docker -ErrorAction SilentlyContinue)) {
        Stop-With 'Docker is missing. Install Docker Desktop: https://www.docker.com/products/docker-desktop/' `
                  '没有找到 Docker。请先安装 Docker Desktop：https://www.docker.com/products/docker-desktop/'
    }
    $ErrorActionPreference = 'Continue'
    $os = & docker info -f '{{.OSType}}/{{.Architecture}}' 2>$null
    if ($os -ne 'linux/x86_64') {
        Stop-With "Docker has to run and to be set to Linux containers (it says: $os)." "请先启动 Docker Desktop，并切换到 Linux 容器（当前：$os）。"
    }
}

function Install-Image {
    $file = Join-Path $PSScriptRoot 'webnt-image.tar.gz'
    if (-not (Test-Path $file)) {
        if (Docker-Quietly image inspect $image) { return }
        Stop-With "$file is missing." "缺少文件：$file"
    }
    # Loading it again is quick if it is the same, and an update if it is not.
    if (-not (Docker-Quietly load -i $file)) { Stop-With 'Docker cannot load the image.' 'Docker 无法载入镜像。' }
}

# A running Windows keeps the files of its registry locked. It writes a copy of them for an administrator; SAM and
# SECURITY, which have the accounts and their passwords, are not among them.
function Save-Hives([string]$To) {
    if ($env:PROCESSOR_ARCHITECTURE -ne 'AMD64') { Stop-With 'This takes a Windows for x64.' '需要 x64 版的 Windows。' }
    $v = Get-ItemProperty 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion'
    Say "This computer has Windows $($v.EditionID) $($v.DisplayVersion), build $($v.CurrentBuildNumber).$($v.UBR)." `
        "本机系统：Windows $($v.EditionID) $($v.DisplayVersion)，版本 $($v.CurrentBuildNumber).$($v.UBR)。"
    if ([int]$v.CurrentBuildNumber -lt 26100) {
        Say 'Nothing older than Windows 11 24H2 has been tried. This one may not work.' '比 Windows 11 24H2 更早的版本没有测试过，不一定能用。'
    }
    Say 'Windows asks for permission now, to write a copy of its registry (SYSTEM, SOFTWARE, DEFAULT). It is deleted afterwards.' `
        '接下来 Windows 会请求管理员权限，用来导出一份注册表副本（SYSTEM、SOFTWARE、DEFAULT）。用完即删。'
    $quoted = $To.Replace("'", "''")
    $save = (('HKLM\SYSTEM', 'SYSTEM'), ('HKLM\SOFTWARE', 'SOFTWARE'), ('HKU\.DEFAULT', 'DEFAULT') |
        ForEach-Object { "reg.exe save '$($_[0])' '$quoted\$($_[1])' /y; if (`$LASTEXITCODE) { exit 1 }; " }) -join ''
    $arguments = '-NoProfile', '-NonInteractive', '-EncodedCommand', [Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($save))
    $me = [Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()
    $how = @{}
    if (-not $me.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) { $how.Verb = 'RunAs' }
    try { $p = Start-Process powershell.exe -ArgumentList $arguments -Wait -PassThru -WindowStyle Hidden @how }
    catch { Stop-With 'Without the permission this cannot go on.' '没有获得管理员权限，无法继续。' }
    if ($p.ExitCode) { Stop-With 'Windows did not write the copy of its registry.' '导出注册表副本失败。' }
}

# A folder for the copy of the registry, and the options for docker to show it and the folders of this Windows.
function New-Hives {
    $to = Join-Path ([IO.Path]::GetTempPath()) ('webnt-' + [guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory $to | Out-Null
    $to
}
function Get-Mounts([string]$Hives) {
    $menu = Join-Path $env:ProgramData 'Microsoft\Windows\Start Menu'
    $default = Join-Path (Split-Path $env:PUBLIC) 'Default'
    $edge = Join-Path ${env:ProgramFiles(x86)} 'Microsoft\Edge\Application'
    ($env:SystemRoot, '/host/Windows'), ($default, '/host/Users/Default'), ($menu, '/host/ProgramData/Microsoft/Windows/Start Menu'),
        ($edge, '/host/Program Files (x86)/Microsoft/Edge/Application') | Where-Object { Test-Path $_[0] } |
        ForEach-Object { '--mount'; "type=bind,source=$($_[0]),target=$($_[1]),readonly" }
    '--mount'; "type=bind,source=$Hives,target=/host/hives"  # it writes there to ask for the registry
}

function Install-Windows {
    Docker-Quietly rm -f $name | Out-Null  # not while it uses the old files
    if ($Source -eq 'local') {
        $hives = New-Hives
        try {
            Save-Hives $hives
            Say 'Copying the files. This takes some minutes.' '正在复制系统文件，需要几分钟。'
            $mounts = Get-Mounts $hives
            & docker run --rm @limits --network none @mounts -v "${volume}:/data" $image local (Get-UICulture).Name
        }
        finally { Remove-Item -Recurse -Force $hives }
    }
    elseif ($Source -eq 'download') {
        Say 'By downloading Windows you accept its license terms. You need a license for Windows 11.' '下载 Windows 即表示接受微软的许可条款，你需要有 Windows 11 许可证。'
        & docker run --rm @limits -v "${volume}:/data" $image download (Get-UICulture).Name
    }
    else {
        if (-not (Test-Path -PathType Leaf $Source)) { Stop-With "There is no file $Source." "找不到文件：$Source" }
        & docker run --rm @limits --network none -v "${volume}:/data" --mount "type=bind,source=$((Resolve-Path $Source).Path),target=/image,readonly" $image image
    }
    if ($LASTEXITCODE) { Stop-With 'Windows could not be installed.' '安装 Windows 失败。' }
}

# Asks in the browser instead, with "setup" or "setup-x86" of launch/entry.sh, and stays until Windows is installed. Then the container that sees this Windows' folders is gone.
function Install-InBrowser([string]$What = 'setup') {
    $told = 0
    $hives = New-Hives
    try {
        Start-Container $What (@('-e', 'WEBNT_LOCAL=1') + (Get-Mounts $hives))
        Say 'Choose in the browser where Windows comes from. Leave this window open until the desktop is there.' '请在浏览器里选择系统文件来源。桌面出现之前不要关闭这个窗口。'
        while ("$(& docker inspect -f '{{.State.Running}}' $name)" -eq 'true') {
            if (Test-Path "$hives\request") {
                Remove-Item "$hives\request"
                # In a process of its own: if it fails, that is an answer too.
                $p = Start-Process powershell.exe -Wait -PassThru -NoNewWindow -ArgumentList '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$PSCommandPath`"", 'hives', '-Folder', "`"$hives`""
                [IO.File]::WriteAllText("$hives\answer", $(if ($p.ExitCode) { 'refused' } else { "ok $((Get-UICulture).Name)" }))
            }
            $log = @(Get-Log)
            $failed = @($log -match '^failed: ').Count
            if ($failed -gt $told) {
                $told = $failed
                $log | Select-Object -Last 9 | ForEach-Object { Write-Host $_ }
                Say 'That did not work. The page says why, and you can choose again there.' '安装没有成功，原因见上面和网页。可以在网页里重新选择。'
            }
            Start-Sleep -Milliseconds 500
        }
    }
    finally { Remove-Item -Recurse -Force $hives }
    if (-not (Test-Installed)) {
        & docker logs --tail 30 $name
        Stop-With 'Windows was not installed.' 'Windows 没有安装完成。'
    }
    $script:NoBrowser = $true  # it is open, and goes on by itself
}

# Docker writes what the container said to its own standard error, which PowerShell 5 would take for errors.
function Get-Log { $ErrorActionPreference = 'Continue'; & docker logs $name 2>&1 | ForEach-Object { "$_" } }

function Test-Installed { Docker-Quietly run --rm @limits --network none -v "${volume}:/data" $image installed }  # with all its parts
function Test-Windows { Docker-Quietly run --rm @limits --network none -v "${volume}:/data" $image windows }
# Whatever is missing comes before the desktop.
function Get-WhatIsMissing {
    if (Test-Installed) { return }
    if (-not (Test-Windows)) { Get-Windows }
    elseif ($Source) { Add-X86 }
    else { Install-InBrowser 'setup-x86' }
}
function Get-Windows { if ($Source) { Install-Windows } else { Install-InBrowser } }

# "run", "setup" or "setup-x86" of launch/entry.sh
function Start-Container([string]$What, [string[]]$Options = @()) {
    Docker-Quietly rm -f $name | Out-Null
    & docker run -d --init --name $name @limits -p "127.0.0.1:${Port}:8080" @Options -v "${volume}:/data" $image $What | Out-Null
    if ($LASTEXITCODE) { Stop-With "dockerNT did not start. Is port $Port in use? Try: dockernt start -Port 8090" "dockerNT 没有启动。端口 $Port 可能被占用，可以试试：dockernt start -Port 8090" }
    $url = "http://127.0.0.1:$Port/"
    for ($i = 0; ; ++$i) {
        try { Invoke-WebRequest -UseBasicParsing $url | Out-Null; break }
        catch { if ($i -ge 60) { & docker logs --tail 30 $name; Stop-With 'The page does not answer.' '网页没有响应。' } }
        Start-Sleep -Milliseconds 500
    }
    $password = & docker exec $name cat /data/password
    Say "Address: $url  password: $password" "地址：$url  密码：$password"
    if (-not $NoBrowser) { Start-Process $url }
}

function Add-Edge {
    $edge = Join-Path ${env:ProgramFiles(x86)} 'Microsoft\Edge\Application'
    if (-not (Test-Path "$edge\msedge.exe")) { Stop-With 'This Windows has no Edge.' '本机没有安装 Edge。' }
    if (-not (Test-Windows)) { Stop-With 'Install Windows first: dockernt start' '请先安装 Windows：dockernt start' }
    Docker-Quietly rm -f $name | Out-Null
    Say 'Copying Edge.' '正在复制 Edge。'
    & docker run --rm @limits --network none -v "${volume}:/data" --mount "type=bind,source=$edge,target=/host/Program Files (x86)/Microsoft/Edge/Application,readonly" $image edge
    if ($LASTEXITCODE) { Stop-With 'Edge could not be added.' '添加 Edge 失败。' }
}

function Add-X86 {
    if (-not (Test-Windows)) { Stop-With 'Install Windows first: dockernt start' '请先安装 Windows：dockernt start' }
    Docker-Quietly rm -f $name | Out-Null
    Say 'Adding what 32-bit programs need.' '正在补装 32 位程序需要的文件。'
    if (-not $Source -or $Source -eq 'local') {
        & docker run --rm @limits --network none -v "${volume}:/data" --mount "type=bind,source=$($env:SystemRoot),target=/host/Windows,readonly" $image x86 local
    }
    elseif ($Source -eq 'download') { & docker run --rm @limits -v "${volume}:/data" $image x86 download }
    else {
        if (-not (Test-Path -PathType Leaf $Source)) { Stop-With "There is no file $Source." "找不到文件：$Source" }
        & docker run --rm @limits --network none -v "${volume}:/data" --mount "type=bind,source=$((Resolve-Path $Source).Path),target=/image,readonly" $image x86 image
    }
    if ($LASTEXITCODE) { Stop-With 'It could not be added. With another -Source it may work: it has to be the Windows that is installed.' '补装失败。可以换一个 -Source 再试：必须和已安装的 Windows 是同一版本。' }
}

function Start-Desktop {
    # As large and with the same time as this Windows.
    $dpi = (Get-ItemProperty 'HKCU:\Control Panel\Desktop\WindowMetrics' -ErrorAction SilentlyContinue).AppliedDPI
    if (-not $dpi) { $dpi = 96 }
    Start-Container 'run' (@('-e', "POCKETNT_DPI=$dpi", '-e', "POCKETNT_ZONE=$([TimeZoneInfo]::Local.Id)") + @($settings | ForEach-Object { '-e'; $_ }))
    Say 'The first start takes a minute longer. To end it: dockernt stop' '第一次启动会多花一分钟左右。结束运行：dockernt stop'
}

function Confirm-Loss {
    $answer = Read-Host $(if ($zh) { 'dockerNT 里的 Windows 和其中的所有文件会被删除（不影响本机）。输入 yes 继续' }
                          else { 'The Windows of dockerNT and all files in it will be deleted; this computer keeps its own. Type yes to go on' })
    if ($answer -ne 'yes') { exit 0 }
}

# Everything happens in dockernt.sh, in WSL. This only starts it, and the browser.
function Start-Direct {
    if (-not (Get-Command wsl.exe -ErrorAction SilentlyContinue)) {
        Stop-With 'This needs WSL 2 or Docker. As an administrator run: wsl --install -d Ubuntu-24.04' '需要 WSL 2 或 Docker。请用管理员身份运行：wsl --install -d Ubuntu-24.04'
    }
    $in = @(); if ($Distro) { $in = '-d', $Distro }
    $options = '--direct', '--port', "$Port", '--language', (Get-UICulture).Name
    if ($Source) {
        if ($Source -notin 'local', 'download') { $Source = & wsl.exe @in --exec wslpath -a ((Resolve-Path $Source).Path -replace '\\', '/') }
        $options += '--source', $Source
    }
    $starting = $Command -in 'start', 'edge', 'x86', 'reinstall'
    if ($starting -and -not $NoBrowser) {
        # When the page is there. It may ask where Windows comes from, for which dockernt.sh waits.
        $wait = "for (`$i = 0; `$i -lt 600; ++`$i) { try { Invoke-WebRequest -UseBasicParsing 'http://127.0.0.1:$Port/' | Out-Null; Start-Process 'http://127.0.0.1:$Port/'; break } catch { Start-Sleep 1 } }"
        $opening = Start-Process powershell.exe -WindowStyle Hidden -PassThru -ArgumentList '-NoProfile', '-EncodedCommand', ([Convert]::ToBase64String([Text.Encoding]::Unicode.GetBytes($wait)))
    }
    $env:WSLENV = (@($env:WSLENV) + $settings | Where-Object { $_ }) -join ':'  # WSL only hands on what is named there
    & wsl.exe @in --cd $PSScriptRoot --exec bash ./dockernt.sh $Command @options
    if ($LASTEXITCODE) {
        if ($opening -and -not $opening.HasExited) { Stop-Process -Id $opening.Id }
        exit $LASTEXITCODE
    }
    # WSL ends when nothing of Windows uses it: this does, for as long as the desktop runs.
    if ($starting) { Start-Process wsl.exe -WindowStyle Hidden -ArgumentList ($in + ('--cd', "`"$PSScriptRoot`"", '--exec', 'bash', './dockernt.sh', 'wait', '--direct')) }
}

if ($Command -in 'start', 'stop', 'edge', 'x86', 'reinstall', 'uninstall' -and
    ($Direct -or (-not $Docker -and -not (Get-Command docker -ErrorAction SilentlyContinue)))) {
    Start-Direct
    exit 0
}

if ($Command -in 'start', 'edge', 'x86', 'reinstall') { Say 'Runs in Docker.' '运行方式：Docker' }
switch ($Command) {
    'start' {
        Test-Docker
        Install-Image
        Get-WhatIsMissing
        Start-Desktop
    }
    'edge' {
        Test-Docker
        Install-Image
        Add-Edge
        Get-WhatIsMissing
        Start-Desktop
    }
    'x86' {
        Test-Docker
        Install-Image
        Add-X86
        Start-Desktop
    }
    'reinstall' {
        Test-Docker
        Confirm-Loss
        Install-Image
        Get-Windows
        Start-Desktop
    }
    'hives' { Save-Hives $Folder }
    'stop' { Test-Docker; Docker-Quietly rm -f $name | Out-Null }
    'uninstall' {
        Test-Docker
        Confirm-Loss
        Docker-Quietly rm -f $name | Out-Null
        Docker-Quietly volume rm $volume | Out-Null
        Docker-Quietly image rm $image | Out-Null
    }
    default {
        Say 'dockernt [start|stop|edge|x86|reinstall|uninstall] [-Docker|-Direct] [-Source local|download|FILE] [-Port 8080] [-NoBrowser]' 'dockernt [start 启动|stop 停止|edge 补装本机的 Edge|x86 补装 32 位程序支持|reinstall 重新安装|uninstall 删除] [-Docker|-Direct 不用 Docker] [-Source local|download|文件] [-Port 8080] [-NoBrowser]'
    }
}
