# Pictures of the taskbar and Start of the Windows 11 that this runs in, and where each of their elements is.
param([string]$Out = 'out')
New-Item -ItemType Directory -Force $Out | Out-Null
$Out = (Resolve-Path $Out).Path
Add-Type -AssemblyName System.Drawing, System.Windows.Forms, UIAutomationClient, UIAutomationTypes
Add-Type @'
using System; using System.Runtime.InteropServices;
public static class Win {
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint flags, int x, int y, int data, IntPtr extra);
  [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte scan, uint flags, IntPtr extra);
  [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern bool SystemParametersInfo(uint what, uint n, string s, uint flags);
  [DllImport("user32.dll")] public static extern uint GetDpiForSystem();
  [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern bool EnumDisplaySettings(string name, int n, byte[] mode);
  [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int ChangeDisplaySettings(byte[] mode, uint flags);
  public static string Size(int width, int height) {
    var m = new byte[220]; m[68] = 220; string all = "";
    for (int i = 0; EnumDisplaySettings(null, i, m); ++i) {
      int w = BitConverter.ToInt32(m, 172), h = BitConverter.ToInt32(m, 176);
      if (all.IndexOf(w + "x" + h) < 0) all += w + "x" + h + " ";
      if (w == width && h == height) return "changed: " + ChangeDisplaySettings(m, 0);
    }
    return all;
  }
}
'@
[void][Win]::SetProcessDPIAware()
$A = [System.Windows.Automation.AutomationElement]

function Shot($name) {
  $b = [System.Windows.Forms.SystemInformation]::VirtualScreen
  $p = New-Object System.Drawing.Bitmap $b.Width, $b.Height
  $g = [System.Drawing.Graphics]::FromImage($p)
  $g.CopyFromScreen($b.X, $b.Y, 0, 0, $p.Size)
  $p.Save("$Out\$name.png"); $g.Dispose(); $p.Dispose()
}
function Walk($e, $depth, $lines) {
  try {
    $c = $e.Current; $r = $c.BoundingRectangle
    $lines.Add(('{0}{1} | {2} | {3} | {4},{5} {6}x{7}' -f ('  ' * $depth), $c.ClassName, $c.AutomationId, ($c.Name -replace '\s+', ' '), $r.X, $r.Y, $r.Width, $r.Height))
    if ($depth -gt 14) { return }
    $w = [System.Windows.Automation.TreeWalker]::RawViewWalker
    for ($k = $w.GetFirstChild($e); $k; $k = $w.GetNextSibling($k)) { Walk $k ($depth + 1) $lines }
  } catch { $lines.Add("$_") }
}
function Tree($name, $filter) {
  $lines = New-Object System.Collections.Generic.List[string]
  $all = $A::RootElement.FindAll([System.Windows.Automation.TreeScope]::Children, [System.Windows.Automation.Condition]::TrueCondition)
  foreach ($e in $all) {
    $c = $e.Current
    if ("$($c.ClassName) $($c.Name)" -match $filter) { Walk $e 0 $lines } else { $lines.Add("- $($c.ClassName) | $($c.Name) | $($c.BoundingRectangle)") }
  }
  $lines | Set-Content -Encoding utf8 "$Out\$name.txt"
}
function Key([byte[]]$keys) {
  foreach ($k in $keys) { [Win]::keybd_event($k, 0, 0, [IntPtr]::Zero) }
  [array]::Reverse($keys)
  foreach ($k in $keys) { [Win]::keybd_event($k, 0, 2, [IntPtr]::Zero) }
}
function To($e) {
  $r = $e.Current.BoundingRectangle
  for ($i = 40; $i -ge 0; $i -= 4) {
    [void][Win]::SetCursorPos([int]($r.X + $r.Width / 2), [int]($r.Y + $r.Height / 2) - $i)
    [Win]::mouse_event(1, 1, 0, 0, [IntPtr]::Zero); [Win]::mouse_event(1, -1, 0, 0, [IntPtr]::Zero); Start-Sleep -Milliseconds 30
  }
}
function Click([bool]$right) {
  if ($right) { [Win]::mouse_event(8, 0, 0, 0, [IntPtr]::Zero); [Win]::mouse_event(16, 0, 0, 0, [IntPtr]::Zero) }
  else { [Win]::mouse_event(2, 0, 0, 0, [IntPtr]::Zero); [Win]::mouse_event(4, 0, 0, 0, [IntPtr]::Zero) }
}
function Find($pattern) {
  $bar = $A::RootElement.FindFirst([System.Windows.Automation.TreeScope]::Children, (New-Object System.Windows.Automation.PropertyCondition($A::ClassNameProperty, 'Shell_TrayWnd')))
  $bar.FindAll([System.Windows.Automation.TreeScope]::Descendants, [System.Windows.Automation.Condition]::TrueCondition) |
    Where-Object { "$($_.Current.AutomationId) $($_.Current.Name)" -match $pattern } | Select-Object -First 1
}

Get-CimInstance Win32_OperatingSystem | Format-List Caption, Version, BuildNumber | Out-File "$Out\about.txt"
[Win]::Size(1920, 1080) | Add-Content "$Out\about.txt"; Start-Sleep 3

# A desktop with colours that show the acrylic, the same as in tests/x64/desktop/taskbar_stand_in.py.
$b = [System.Windows.Forms.SystemInformation]::VirtualScreen
$p = New-Object System.Drawing.Bitmap $b.Width, $b.Height
$g = [System.Drawing.Graphics]::FromImage($p)
$colours = 0x1040A0, 0xB03070, 0xE09020, 0x208070
for ($i = 0; $i -lt ($b.Width + $b.Height) / 90 + 1; $i++) {
  $brush = New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb([int](0xFF000000 -bor $colours[$i % 4])))
  $at = $i * 90; $h = $b.Height
  $g.FillPolygon($brush, [System.Drawing.Point[]]@((New-Object System.Drawing.Point $at, 0), (New-Object System.Drawing.Point ($at + 90), 0), (New-Object System.Drawing.Point ($at + 90 - $h), $h), (New-Object System.Drawing.Point ($at - $h), $h)))
}
$p.Save("$Out\wallpaper.bmp", [System.Drawing.Imaging.ImageFormat]::Bmp)
[void][Win]::SystemParametersInfo(20, 0, "$Out\wallpaper.bmp", 3)
$k = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Themes\Personalize'
New-Item -Force -ErrorAction SilentlyContinue $k | Out-Null
foreach ($n in 'AppsUseLightTheme', 'SystemUsesLightTheme') { Set-ItemProperty $k $n 0 -Type DWord }
Set-ItemProperty $k EnableTransparency 1 -Type DWord
# Nobody has signed in here before: Windows would ask about privacy first, and has no taskbar until that is answered.
$k = 'HKLM:\SOFTWARE\Policies\Microsoft\Windows\OOBE'
New-Item -Force $k | Out-Null
Set-ItemProperty $k DisablePrivacyExperience 1 -Type DWord
Get-Process | Select-Object -ExpandProperty ProcessName | Sort-Object -Unique | Set-Content "$Out\processes.txt"
Stop-Process -Name WWAHost, UserOOBEBroker, CloudExperienceHostBroker, ShellHost, StartMenuExperienceHost -Force -ErrorAction SilentlyContinue
Start-Sleep 2
Stop-Process -Name explorer -Force; Start-Sleep 10
if (-not (Get-Process explorer -ErrorAction SilentlyContinue)) { Start-Process explorer; Start-Sleep 6 }
(New-Object -ComObject Shell.Application).MinimizeAll(); Start-Sleep 1
foreach ($f in 'C:\Windows', 'C:\Users') { Start-Process explorer $f; Start-Sleep 3 }
Start-Process notepad; Start-Sleep 4
"dpi $([Win]::GetDpiForSystem()) screen $b" | Add-Content "$Out\about.txt"
Get-Process | Where-Object MainWindowTitle | Format-Table ProcessName, MainWindowTitle | Out-File -Append "$Out\about.txt"
[void][Win]::SetCursorPos(300, 300); Start-Sleep 1
Shot 'desktop'; Tree 'taskbar' 'Shell_TrayWnd'

$e = Find '(?i)explorer.*window|Appid.*Explorer'
if ($e) { Click $false; To $e; Start-Sleep 4; Shot 'previews'; Tree 'previews' 'Xaml|Thumb|TaskList|Preview' ; Click $true; Start-Sleep 3; Shot 'menu'; Key 0x1B; Start-Sleep 1 }
[void][Win]::SetCursorPos(300, 300)
function Whole($name) {  # all of what has the keyboard
  $w = [System.Windows.Automation.TreeWalker]::RawViewWalker; $e = $A::FocusedElement; $lines = New-Object System.Collections.Generic.List[string]
  for ($up = $w.GetParent($e); $up -and $up -ne $A::RootElement; $up = $w.GetParent($e)) { $e = $up }
  Walk $e 0 $lines; $lines | Set-Content -Encoding utf8 "$Out\$name.txt"
}
Key 0x5B; Start-Sleep 6; Shot 'start'; Whole 'start'
$power = $A::FocusedElement; $w = [System.Windows.Automation.TreeWalker]::RawViewWalker
for ($up = $w.GetParent($power); $up -and $up -ne $A::RootElement; $up = $w.GetParent($power)) { $power = $up }
$power = $power.FindFirst([System.Windows.Automation.TreeScope]::Descendants, (New-Object System.Windows.Automation.PropertyCondition($A::AutomationIdProperty, 'PowerButton')))
if ($power) { To $power; Click $false; Start-Sleep 2; Shot 'power'; Key 0x1B; Start-Sleep 1 }
Key 0x1B; Start-Sleep 1
$b = [System.Windows.Forms.SystemInformation]::VirtualScreen
[void][Win]::SetCursorPos(400, $b.Height - 20); [Win]::mouse_event(1, 1, 0, 0, [IntPtr]::Zero); Start-Sleep 1
Click $true; Start-Sleep 3; Shot 'menu-bar'; Key 0x1B; Start-Sleep 1
$e = Find '^StartButton'
if ($e) { To $e; Start-Sleep 2; Shot 'hover-start' }
$e = Find '(?i)^SystemTrayIcon Clock'
if ($e) { To $e; Start-Sleep 2; Shot 'hover-clock' }
Remove-Item "$Out\wallpaper.bmp"
