# TAM auto testi: oyunu kapat -> overlay.exe --auto -> launcher baslatilir ->
# zula.exe hazir olunca baglanir -> INSERT -> menu. Konsol GIZLI olmali.
$root = "C:\Users\Baran\Desktop\zula"
$out  = "$root\build"
Remove-Item "C:\zula\overlay.log" -ErrorAction SilentlyContinue

Get-Process overlay -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
Start-Sleep -Seconds 1

# 1) oyunu kapat (taskkill BE engelleniyor -> WM_CLOSE/SC_CLOSE)
Write-Output "=== 1) oyun kapatiliyor"
powershell -NoProfile -ExecutionPolicy Bypass -File "$root\close_game.ps1"
for ($i = 0; $i -lt 30; $i++) {
    Start-Sleep -Seconds 1
    if (-not (Get-Process zula -ErrorAction SilentlyContinue)) { break }
}
$left = (Get-Process zula -ErrorAction SilentlyContinue | Measure-Object).Count
Write-Output "kapanis sonrasi zula sayisi: $left"
if ($left -gt 0) { Write-Output "OYUN KAPANMADI - test durduruldu"; exit 1 }

# 2) overlay --auto (konsolsuz; launcher + bekleme akisi)
Write-Output "=== 2) overlay --auto baslatildi"
Start-Process -FilePath "$root\build\overlay.exe" -ArgumentList "--auto"

# 3) hazir olana kadar bekle (en fazla 10 dk)
$ok = $false
for ($i = 0; $i -lt 60; $i++) {
    Start-Sleep -Seconds 10
    $lg = Get-Content "C:\zula\overlay.log" -ErrorAction SilentlyContinue
    if ($lg -match "menu: INSERT") { $ok = $true; break }
    if ($lg -match "bulunamadi") { break }
    if ($lg -match "surucu yok") { break }
    if (($i % 3) -eq 0) {
        $gp = (Get-Process zula -ErrorAction SilentlyContinue | Select-Object -First 1).Id
        Write-Output ("  t={0}s zula={1}" -f ($i*10), $gp)
    }
}

Write-Output "===== overlay.log ====="
Get-Content "C:\zula\overlay.log" -ErrorAction SilentlyContinue

$ov = Get-Process overlay -ErrorAction SilentlyContinue | Select-Object -First 1
if (-not $ok -or -not $ov) { Write-Output "AUTO TESTI BASARISIZ"; exit 1 }
Write-Output "overlay pid=$($ov.Id) responding=$($ov.Responding)"

# 4) konsol gizli mi
Add-Type @"
using System;
using System.Text;
using System.Collections.Generic;
using System.Runtime.InteropServices;
public class WF {
    public delegate bool EnumProc(IntPtr h, IntPtr l);
    [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint p);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] public static extern int GetClassNameA(IntPtr h, StringBuilder s, int n);
    public static List<string> Wins(uint pid) {
        var r = new List<string>();
        EnumWindows(delegate(IntPtr h, IntPtr l) {
            uint p = 0; GetWindowThreadProcessId(h, out p);
            if (p == pid && IsWindowVisible(h)) {
                var sb = new StringBuilder(256); GetClassNameA(h, sb, 256);
                r.Add(sb.ToString());
            }
            return true;
        }, IntPtr.Zero);
        return r;
    }
}
"@
$wins = [WF]::Wins([uint32]$ov.Id)
Write-Output "gorunur pencereler: $(if($wins.Count){$wins -join ', '}else{'YOK'})"
Write-Output "konsol penceresi var mi: $([bool]($wins -contains 'ConsoleWindowClass'))"

# 5) INSERT -> menu + goruntu
Start-Sleep -Seconds 3
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class KF {
    [DllImport("user32.dll")] public static extern void keybd_event(byte bVk, byte bScan, uint dwFlags, UIntPtr dwExtraInfo);
}
"@
[KF]::keybd_event(0x2D, 0, 0, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 150
[KF]::keybd_event(0x2D, 0, 2, [UIntPtr]::Zero)
Start-Sleep -Seconds 2

Add-Type -AssemblyName System.Windows.Forms,System.Drawing
Add-Type -MemberDefinition '[DllImport("user32.dll")] public static extern bool SetCursorPos(int x,int y);' -Name P -Namespace Z | Out-Null
$b2 = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
$cx = [int]($b2.Width / 2); $cy = [int]($b2.Height / 2)
foreach ($d in @(60,-45,80,-35,45,-70,35)) { [Z.P]::SetCursorPos($cx + $d, $cy + $d); Start-Sleep -Milliseconds 110 }
Start-Sleep -Milliseconds 700

$b = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
$bmp = New-Object System.Drawing.Bitmap $b.Width, $b.Height
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.CopyFromScreen($b.Location, [System.Drawing.Point]::Empty, $b.Size)
$bmp.Save("$out\menu_auto.png")
$g.Dispose(); $bmp.Dispose()

Write-Output "===== overlay.log (son) ====="
Get-Content "C:\zula\overlay.log" -ErrorAction SilentlyContinue
Write-Output "goruntu: menu_auto.png"
Write-Output "AUTO TESTI OK"
