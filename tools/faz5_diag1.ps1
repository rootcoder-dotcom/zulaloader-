# TANİ Adım 1: süreç + pencere (salt okunur ölçüm)
$ErrorActionPreference = 'SilentlyContinue'
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class D1 {
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern IntPtr GetWindowLongPtr(IntPtr h, int i);
  [DllImport("user32.dll")] public static extern int GetWindowThreadProcessId(IntPtr h, out int p);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L,T,R,B; }
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  public static System.Collections.Generic.List<IntPtr> list = new System.Collections.Generic.List<IntPtr>();
  public static bool CB(IntPtr h, IntPtr l) { list.Add(h); return true; }
}
"@

$ovs = @(Get-Process ZulaHelper -ErrorAction SilentlyContinue)
if (-not $ovs) {
    Write-Output 'DUR-1: ZulaHelper sureci YOK'
    exit 1
}
foreach ($p in $ovs) { Write-Output ('DUR-1 surec: ZulaHelper pid=' + $p.Id + ' baslangic=' + $p.StartTime) }

$z = Get-Process zula -ErrorAction SilentlyContinue | Select-Object -First 1
if ($z) { Write-Output ('DUR-1 oyun: zula pid=' + $z.Id + ' hwnd=' + $z.MainWindowHandle) }

[D1]::list.Clear()
[D1]::EnumWindows([D1+EnumProc]{ param($h,$l) [D1]::CB($h,$l) }, [IntPtr]::Zero) | Out-Null
$found = $false
foreach ($h in [D1]::list) {
    $p = 0; [D1]::GetWindowThreadProcessId($h, [ref]$p) | Out-Null
    $pr = Get-Process -Id $p -ErrorAction SilentlyContinue
    if ($pr -and $pr.Name -eq 'ZulaHelper') {
        $wr = New-Object D1+RECT; [D1]::GetWindowRect($h, [ref]$wr) | Out-Null
        $cr = New-Object D1+RECT; [D1]::GetClientRect($h, [ref]$cr) | Out-Null
        $vis = [D1]::IsWindowVisible($h)
        $ex = [D1]::GetWindowLongPtr($h, -20).ToInt64()
        $w = $wr.R - $wr.L; $hgt = $wr.B - $wr.T
        $kind = if ($w -gt 100) { 'OVERLAY' } else { 'SAHIP(0x0)' }
        Write-Output ('DUR-1 ' + $kind + ' hwnd=' + $h + ' visible=' + $vis +
            ' rect=' + $wr.L + ',' + $wr.T + '-' + $wr.R + ',' + $wr.B +
            ' (' + $w + 'x' + $hgt + ') client=' + $cr.R + 'x' + $cr.B +
            ' ex=0x{0:X8}' -f $ex)
        if ($kind -eq 'OVERLAY') { $found = $true }
    }
}
if (-not $found) { Write-Output 'DUR-1: overlay penceresi BULUNAMADI' }

if ($z) {
    $gr = New-Object D1+RECT; [D1]::GetWindowRect($z.MainWindowHandle, [ref]$gr) | Out-Null
    $gc = New-Object D1+RECT; [D1]::GetClientRect($z.MainWindowHandle, [ref]$gc) | Out-Null
    Write-Output ('DUR-1 oyun pencere: rect=' + $gr.L + ',' + $gr.T + '-' + $gr.R + ',' + $gr.B +
        ' client=' + $gc.R + 'x' + $gc.B + ' iconic=' + ([D1]::GetWindowLongPtr($z.MainWindowHandle, -16).ToInt64() -band 0x20000))
}
$fg = [D1]::GetForegroundWindow(); $p = 0
[D1]::GetWindowThreadProcessId($fg, [ref]$p) | Out-Null
$fn = '?'
if ($p) { $pr = Get-Process -Id $p -ErrorAction SilentlyContinue; if ($pr) { $fn = $pr.Name } }
Write-Output ('DUR-1 foreground=' + $p + '(' + $fn + ')')
