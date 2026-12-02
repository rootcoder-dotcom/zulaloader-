# zula.exe penceresini bulup WM_CLOSE gonder (taskkill BE tarafindan engelleniyor)
Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class W {
    [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
    public delegate bool EnumProc(IntPtr h, IntPtr l);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint p);
    [DllImport("user32.dll")] public static extern int GetWindowTextA(IntPtr h, StringBuilder s, int n);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] public static extern bool PostMessageA(IntPtr h, uint m, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] public static extern IntPtr SendMessageTimeoutA(IntPtr h, uint m, IntPtr w, IntPtr l, uint fl, uint to, out IntPtr r);
}
"@

$pid2 = 0
Get-Process zula -ErrorAction SilentlyContinue | ForEach-Object { $pid2 = $_.Id }
if ($pid2 -eq 0) { Write-Output "zula yok"; exit 0 }

$found = @()
$cb = [W+EnumProc]{
    param($h, $l)
    $p = 0
    [W]::GetWindowThreadProcessId($h, [ref]$p) | Out-Null
    if ($p -eq $pid2) {
        $sb = New-Object System.Text.StringBuilder 256
        [W]::GetWindowTextA($h, $sb, 256) | Out-Null
        $script:found += ,@($h, $sb.ToString())
    }
    return $true
}
[W]::EnumWindows($cb, [IntPtr]::Zero) | Out-Null

foreach ($e in $found) {
    $h = $e[0]; $title = $e[1]
    if ($title) { Write-Output "pencere: '$title'" }
    if ([W]::IsWindowVisible($h)) {
        # once WM_CLOSE, cevap vermezse WM_SYSCOMMAND SC_CLOSE
        [W]::PostMessageA($h, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null
        $r = [IntPtr]::Zero
        [W]::SendMessageTimeoutA($h, 0x0112, [IntPtr]0xF060, [IntPtr]::Zero, 2, 3000, [ref]$r) | Out-Null
        Write-Output "WM_CLOSE + SC_CLOSE gonderildi"
    }
}
