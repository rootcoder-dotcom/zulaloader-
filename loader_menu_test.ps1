# LOADER REPL -> inject -> INSERT -> menü ekran goruntusu (tek akis)
$root = "C:\Users\Baran\Desktop\zula"
$out  = "$root\build"

# once her seyi temizle
Get-Process overlay -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
Get-Process loader  -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
Start-Sleep -Seconds 1
Remove-Item "C:\zula\overlay.log" -ErrorAction SilentlyContinue

$gp = (Get-Process zula -ErrorAction SilentlyContinue | Select-Object -First 1).Id
if (-not $gp) { Write-Output "ZULA YOK"; exit 1 }
Write-Output "zula pid=$gp"

# --- loader REPL (stdout okunur, tamponlanmayi gecmek icin tek okuma) ---
$psi = New-Object System.Diagnostics.ProcessStartInfo
$psi.FileName = "$root\build\loader.exe"
$psi.WorkingDirectory = $root
$psi.RedirectStandardInput = $true
$psi.RedirectStandardOutput = $true
$psi.UseShellExecute = $false
$p = [System.Diagnostics.Process]::Start($psi)

$p.StandardInput.WriteLine("inject")
$p.StandardInput.Flush()
Start-Sleep -Seconds 3

$p.StandardInput.WriteLine("status")
$p.StandardInput.Flush()
Start-Sleep -Seconds 1

# tum ciktisiyi tek seferde oku (tamponu bosalt)
$outText = $p.StandardOutput.ReadToEnd()
Write-Output "===== REPL ciktisi ====="
Write-Output $outText

# --- overlay basladi mi ---
Start-Sleep -Seconds 4
Write-Output "===== overlay.log ====="
Get-Content "C:\zula\overlay.log" -ErrorAction SilentlyContinue
Write-Output "overlay sureci: $((Get-Process overlay -ErrorAction SilentlyContinue | Measure-Object).Count)"

# --- INSERT ---
Add-Type -AssemblyName System.Windows.Forms,System.Drawing
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class K3 {
    [DllImport("user32.dll")] public static extern void keybd_event(byte bVk, byte bScan, uint dwFlags, UIntPtr dwExtraInfo);
    [DllImport("user32.dll")] public static extern short GetAsyncKeyState(int vKey);
}
"@
[K3]::keybd_event(0x2D, 0, 0, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 150
$bit = [K3]::GetAsyncKeyState(45)
[K3]::keybd_event(0x2D, 0, 2, [UIntPtr]::Zero)
Write-Output "INSERT basiliyken GetAsyncKeyState bit15=$([bool]($bit -band 0x8000))"
Start-Sleep -Seconds 2

Write-Output "===== overlay.log (INSERT sonrasi) ====="
Get-Content "C:\zula\overlay.log" -ErrorAction SilentlyContinue

# --- sanal imlec icin fare hareketi ---
Add-Type -MemberDefinition '[DllImport("user32.dll")] public static extern bool SetCursorPos(int x,int y);' -Name P2 -Namespace Z2 | Out-Null
$b2 = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
$cx = [int]($b2.Width / 2); $cy = [int]($b2.Height / 2)
foreach ($d in @(60,-45,80,-35,45,-70,35)) { [Z2.P2]::SetCursorPos($cx + $d, $cy + $d); Start-Sleep -Milliseconds 110 }
Start-Sleep -Milliseconds 700

# --- ekran goruntusu ---
$b = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
$bmp = New-Object System.Drawing.Bitmap $b.Width, $b.Height
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.CopyFromScreen($b.Location, [System.Drawing.Point]::Empty, $b.Size)
$bmp.Save("$out\menu_loader.png")
$g.Dispose(); $bmp.Dispose()
Write-Output "goruntu: menu_loader.png"

# --- quit (loader hala acik) ---
$p.StandardInput.WriteLine("quit")
$p.StandardInput.Flush()
Start-Sleep -Seconds 2
Write-Output "loader kaldi: $((Get-Process loader -ErrorAction SilentlyContinue | Measure-Object).Count)"
