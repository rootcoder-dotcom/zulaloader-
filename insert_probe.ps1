# INSERT dogrulamali menü acma + ekran goruntusu
$root = "C:\Users\Baran\Desktop\zula"
Add-Type -AssemblyName System.Windows.Forms,System.Drawing
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class K2 {
    [DllImport("user32.dll")] public static extern void keybd_event(byte bVk, byte bScan, uint dwFlags, UIntPtr dwExtraInfo);
    [DllImport("user32.dll")] public static extern short GetAsyncKeyState(int vKey);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint p);
}
"@

Write-Output "menuKey=45 (VK_INSERT); bas onceki durum: $([K2]::GetAsyncKeyState(45) -band 0x8000)"

# INSERT'i BASILI TUT (asagida 600 ms), arada 2 kez sorgula
[K2]::keybd_event(0x2D, 0, 0, [UIntPtr]::Zero)
for ($i = 0; $i -lt 6; $i++) {
    Start-Sleep -Milliseconds 100
    $s = [K2]::GetAsyncKeyState(45)
    Write-Output "  t+$($i*100)ms keybit=$([bool]($s -band 0x8000)) toggled=$([bool]($s -band 1))"
}
[K2]::keybd_event(0x2D, 0, 2, [UIntPtr]::Zero)
Start-Sleep -Milliseconds 1500

Write-Output "===== overlay.log ====="
Get-Content "C:\zula\overlay.log" -ErrorAction SilentlyContinue

# ekran goruntusu
$b = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
$bmp = New-Object System.Drawing.Bitmap $b.Width, $b.Height
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.CopyFromScreen($b.Location, [System.Drawing.Point]::Empty, $b.Size)
$bmp.Save("$root\build\menu_now.png")
$g.Dispose(); $bmp.Dispose()
Write-Output "goruntu: menu_now.png"
