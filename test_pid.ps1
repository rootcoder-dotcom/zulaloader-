# overlay.exe --pid testi: INSERT -> menu ekran goruntusu
$root = "C:\Users\Baran\Desktop\zula"
$out  = "$root\build"
Remove-Item "C:\zula\overlay.log" -ErrorAction SilentlyContinue

Get-Process overlay -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
Start-Sleep -Seconds 1

$gp = (Get-Process zula -ErrorAction SilentlyContinue | Select-Object -First 1).Id
if (-not $gp) { Write-Output "ZULA YOK"; exit 1 }
Write-Output "zula pid=$gp"

Start-Process -FilePath "$root\build\overlay.exe" -ArgumentList "--pid","$gp"
Start-Sleep -Seconds 5

# overlay'in actigi pencere(ler)i say (konsol gizli olmali)
$ov = (Get-Process overlay -ErrorAction SilentlyContinue | Select-Object -First 1).Id
Write-Output "overlay pid=$ov"
Add-Type @"
using System;
using System.Text;
using System.Collections.Generic;
using System.Runtime.InteropServices;
public class WE {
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
$wins = [WE]::Wins([uint32]$ov)
Write-Output "overlay gorunur pencereleri: $(if($wins.Count){$wins -join ', '}else{'YOK (konsol gizli)'})"

Write-Output "===== overlay.log ====="
Get-Content "C:\zula\overlay.log" -ErrorAction SilentlyContinue

# INSERT
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class KI {
    [DllImport("user32.dll")] public static extern void keybd_event(byte bVk, byte bScan, uint dwFlags, UIntPtr dwExtraInfo);
    [DllImport("user32.dll")] public static extern short GetAsyncKeyState(int vKey);
}
"@
[KI]::keybd_event(0x2D, 0, 0, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 150
$bit = [KI]::GetAsyncKeyState(45)
[KI]::keybd_event(0x2D, 0, 2, [UIntPtr]::Zero)
Write-Output "INSERT bit15=$([bool]($bit -band 0x8000))"
Start-Sleep -Seconds 2

# sanal imlec icin hareket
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
$bmp.Save("$out\menu_pid.png")
$g.Dispose(); $bmp.Dispose()

Write-Output "===== overlay.log (son) ====="
Get-Content "C:\zula\overlay.log" -ErrorAction SilentlyContinue
Write-Output "goruntu: menu_pid.png"
