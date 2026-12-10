# TANI Adım 2: LWA_ALPHA ile saydamlığı kapat + INSERT zinciri + ekran görüntüsü
# Sıra: chrome/discord minimize -> oyunu öne al -> [vis] -> 1 -> 3 sn -> INSERT
#       -> ekran görüntüsü + siyah oranı analizi -> DUR
$ErrorActionPreference = 'SilentlyContinue'
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class A2 {
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int c);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern IntPtr GetWindowLongPtr(IntPtr h, int i);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern void SwitchToThisWindow(IntPtr h, bool f);
  [DllImport("user32.dll")] public static extern int GetWindowThreadProcessId(IntPtr h, out int p);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll")] public static extern bool AttachThreadInput(uint a, uint b, bool c);
  [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte sc, uint f, UIntPtr e);
  [DllImport("kernel32.dll")] public static extern uint GetCurrentThreadId();
  [DllImport("kernel32.dll")] public static extern IntPtr GetConsoleWindow();
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L,T,R,B; }
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  public static System.Collections.Generic.List<IntPtr> list = new System.Collections.Generic.List<IntPtr>();
  public static bool CB(IntPtr h, IntPtr l) { list.Add(h); return true; }
}
"@
Add-Type -AssemblyName System.Drawing

$LOG = 'C:\zula\overlay.log'
function LastLine([string]$pat) {
    $m = Select-String -Path $LOG -Pattern $pat | Select-Object -Last 1
    if ($m) { return $m.Line } else { return '' }
}
function WaitNew([string]$pat, [string]$before, [int]$sec) {
    $t = 0
    while ($t -lt $sec) {
        Start-Sleep -Seconds 1
        $t++
        $c = LastLine $pat
        if ($c -and $c -ne $before) { return $c }
    }
    return ''
}
function FgInfo() {
    $h = [A2]::GetForegroundWindow(); $p = 0
    [A2]::GetWindowThreadProcessId($h, [ref]$p) | Out-Null
    $n = '?'
    if ($p) { $pr = Get-Process -Id $p -ErrorAction SilentlyContinue; if ($pr) { $n = $pr.Name } }
    return ('{0}({1})' -f $p, $n)
}
function ForceFg([IntPtr]$h, [int]$pidG) {
    for ($i = 0; $i -lt 3; $i++) {
        $p = 0; $fg = [A2]::GetForegroundWindow()
        [A2]::GetWindowThreadProcessId($fg, [ref]$p) | Out-Null
        if ($p -eq $pidG) { return $true }
        [A2]::SwitchToThisWindow($h, $true)
        Start-Sleep -Milliseconds 300
        [A2]::keybd_event(0x12, 0, 0, [UIntPtr]::Zero)
        [A2]::SetForegroundWindow($h) | Out-Null
        [A2]::keybd_event(0x12, 0, 2, [UIntPtr]::Zero)
        Start-Sleep -Milliseconds 300
    }
    return $false
}
function KeyHold([byte]$vk, [int]$ms) {
    [A2]::keybd_event($vk, 0, 0, [UIntPtr]::Zero)
    Start-Sleep -Milliseconds $ms
    [A2]::keybd_event($vk, 0, 2, [UIntPtr]::Zero)
}

# ---------- 0) konsolu gizle ----------
$c = [A2]::GetConsoleWindow()
if ($c -ne [IntPtr]::Zero) { [A2]::ShowWindow($c, 0) | Out-Null }

# ---------- 1) chrome + discord'u simge durumuna al ----------
foreach ($n in @('chrome', 'Discord')) {
    $ps = @(Get-Process $n -ErrorAction SilentlyContinue)
    $cnt = 0
    foreach ($p in $ps) {
        if ($p.MainWindowHandle -ne [IntPtr]::Zero) {
            [A2]::ShowWindow($p.MainWindowHandle, 6) | Out-Null   # SW_MINIMIZE
            $cnt++
        }
    }
    Write-Output ('ADIM2 ' + $n + ' minimize edilen pencere=' + $cnt)
}

# ---------- 2) oyunu one al + [vis] -> 1 ----------
$z = Get-Process zula -ErrorAction SilentlyContinue | Select-Object -First 1
if (-not $z) { Write-Output 'DUR-2: oyun processi yok'; exit 1 }
[void](ForceFg $z.MainWindowHandle $z.Id)

# overlay penceresini bul
[A2]::list.Clear()
[A2]::EnumWindows([A2+EnumProc]{ param($h,$l) [A2]::CB($h,$l) }, [IntPtr]::Zero) | Out-Null
$ov = [IntPtr]::Zero
foreach ($h in [A2]::list) {
    $p = 0; [A2]::GetWindowThreadProcessId($h, [ref]$p) | Out-Null
    $pr = Get-Process -Id $p -ErrorAction SilentlyContinue
    if ($pr -and $pr.Name -eq 'ZulaHelper') {
        $r = New-Object A2+RECT; [A2]::GetWindowRect($h, [ref]$r) | Out-Null
        if ($r.R - $r.L -gt 100) { $ov = $h }
    }
}
if ($ov -eq [IntPtr]::Zero) { Write-Output 'DUR-2: overlay penceresi yok'; exit 1 }

$b = LastLine '\[vis\] -> 1'
Write-Output ('ADIM2 onceki [vis]->1: ' + $(if ($b) {$b} else {'(yok)'}))
Write-Output ('ADIM2 fg=' + (FgInfo) + ' overlayGorunur=' + [A2]::IsWindowVisible($ov))
$l = WaitNew '\[vis\] -> 1' $b 8
if ($l) { Write-Output ('ADIM2 [vis] logu: ' + $l) }
else    { Write-Output ('ADIM2 [vis]->1 LOGU YOK - overlayGorunur=' + [A2]::IsWindowVisible($ov) + ' fg=' + (FgInfo)) }

# ---------- 3) 3 sn bekle + INSERT ----------
Start-Sleep -Seconds 3
Write-Output ('ADIM2 INSERT oncesi fg=' + (FgInfo))
KeyHold 0x2D 150
Start-Sleep -Seconds 1
$m = LastLine '\[menu\] acildi'
if ($m) { Write-Output ('ADIM2 INSERT: ' + $m) } else { Write-Output 'ADIM2 INSERT: [menu] acildi YOK' }
$vis = [A2]::IsWindowVisible($ov)
Write-Output ('ADIM2 menu acildi mi visible=' + $vis + ' fg=' + (FgInfo))

# ---------- 4) ekran görüntüsü + siyah oranı ----------
$b2 = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
$bmp = New-Object System.Drawing.Bitmap($b2.Width, $b2.Height)
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.CopyFromScreen($b2.Location, [System.Drawing.Point]::Empty, $b2.Size)
$g.Dispose()
$png = 'C:\zula\tani_adim2.png'
$bmp.Save($png, [System.Drawing.Imaging.ImageFormat]::Png)

$black = 0; $total = 0
$sx = [Math]::Max(1, [int]($bmp.Width / 40))
$sy = [Math]::Max(1, [int]($bmp.Height / 24))
for ($x = 5; $x -lt $bmp.Width; $x += $sx) {
    for ($y = 5; $y -lt $bmp.Height; $y += $sy) {
        $col = $bmp.GetPixel($x, $y)
        $total++
        if ($col.R -lt 10 -and $col.G -lt 10 -and $col.B -lt 10) { $black++ }
    }
}
$bmp.Dispose()
$ratio = [Math]::Round(100.0 * $black / $total, 1)
Write-Output ('ADIM2 ekran: ' + $b2.Width + 'x' + $b2.Height + ' ornek=' + $total + ' siyah=' + $black + ' siyahOran=' + $ratio + '%')
Write-Output ('ADIM2 png: ' + $png)

# ---------- 5) DUR raporu ----------
$dur = if ($ratio -ge 95) { 'SIYAH DIKDORTGEN GORUNDU (render + konum + opaklik SAGLAM)' }
       elseif ($ratio -ge 40) { 'KISMEN SIYAH - bolge kontrolu gerekli' }
       else { 'SIYAH YOK - render hattinda ariza' }
Write-Output ('DUR-2: ' + $dur + ' | siyahOran=' + $ratio + '% | overlayVisible=' + $vis + ' | fg=' + (FgInfo))
Write-Output '--- son log ---'
Get-Content $LOG -Tail 12 | ForEach-Object { Write-Output ('  ' + $_) }
