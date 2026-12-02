# EXTERNAL test 2: loader REPL acik kalir -> inject -> INSERT -> goruntuler -> quit
$root = "C:\Users\Baran\Desktop\zula"
$out  = "$root\build"
Remove-Item "C:\zula\overlay.log" -ErrorAction SilentlyContinue

function Shot($name) {
    Add-Type -AssemblyName System.Windows.Forms,System.Drawing
    $b = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
    $bmp = New-Object System.Drawing.Bitmap $b.Width, $b.Height
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.CopyFromScreen($b.Location, [System.Drawing.Point]::Empty, $b.Size)
    $bmp.Save("$out\$name")
    $g.Dispose(); $bmp.Dispose()
    Write-Output "goruntu: $name"
}

$gp = (Get-Process zula -ErrorAction SilentlyContinue | Select-Object -First 1).Id
if (-not $gp) { Write-Output "ZULA YOK"; exit 1 }
Write-Output "zula pid=$gp"

# --- loader REPL'i acik tut ---
$psi = New-Object System.Diagnostics.ProcessStartInfo
$psi.FileName = "$root\build\loader.exe"
$psi.WorkingDirectory = $root
$psi.RedirectStandardInput = $true
$psi.RedirectStandardOutput = $true
$psi.RedirectStandardError = $true
$psi.UseShellExecute = $false
$p = [System.Diagnostics.Process]::Start($psi)
$psi_b = $p  # kapatma icin

function Cmd($c) {
    $p.StandardInput.WriteLine($c)
    $p.StandardInput.Flush()
    Start-Sleep -Milliseconds 900
    while ($p.StandardOutput.Peek() -ge 0) {
        $l = $p.StandardOutput.ReadLine()
        if ($l) { Write-Output "  zula> $l" }
    }
}

Write-Output "===== REPL: inject ====="
Cmd "pid"
Cmd "inject"

Start-Sleep -Seconds 5
Write-Output "===== overlay.log (inject sonrasi) ====="
Get-Content "C:\zula\overlay.log" -ErrorAction SilentlyContinue

Shot "ext2_1_watermark.png"

# --- INSERT ---
Add-Type -AssemblyName System.Windows.Forms
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class K {
    [DllImport("user32.dll")] public static extern void keybd_event(byte bVk, byte bScan, uint dwFlags, UIntPtr dwExtraInfo);
    [DllImport("user32.dll")] public static extern short GetAsyncKeyState(int vKey);
}
"@
[K]::keybd_event(0x2D, 0, 0, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 120
[K]::keybd_event(0x2D, 0, 2, [UIntPtr]::Zero)
Start-Sleep -Seconds 2

Write-Output "===== overlay.log (INSERT sonrasi) ====="
Get-Content "C:\zula\overlay.log" -ErrorAction SilentlyContinue

# --- sanal imlec icin fare hareketi (merkezden sapma) ---
Add-Type -MemberDefinition '[DllImport("user32.dll")] public static extern bool SetCursorPos(int x,int y);' -Name P -Namespace Z | Out-Null
$b2 = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
$cx = [int]($b2.Width / 2); $cy = [int]($b2.Height / 2)
foreach ($d in @(50,-40,70,-30,40,-60,30)) { [Z.P]::SetCursorPos($cx + $d, $cy + $d); Start-Sleep -Milliseconds 110 }
Start-Sleep -Milliseconds 600

Shot "ext2_2_menu.png"

Write-Output "===== overlay.log (son) ====="
Get-Content "C:\zula\overlay.log" -ErrorAction SilentlyContinue

Write-Output "===== REPL: status + quit ====="
Cmd "status"
Cmd "quit"

Start-Sleep -Seconds 2
Write-Output "===== kapanis ====="
Write-Output "overlay kaldi mi: $((Get-Process overlay -ErrorAction SilentlyContinue | Measure-Object).Count)"
Write-Output "loader kaldi mi : $((Get-Process loader -ErrorAction SilentlyContinue | Measure-Object).Count)"
try { $p.WaitForExit(4000) | Out-Null; Write-Output "loader cikti: $($p.ExitCode)" } catch {}
