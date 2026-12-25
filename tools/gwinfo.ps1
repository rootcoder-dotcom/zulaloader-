Add-Type -AssemblyName System.Windows.Forms
Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class W {
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern int GetWindowLong(IntPtr h, int i);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool IsZoomed(IntPtr h);
  [DllImport("user32.dll")] public static extern bool IsIconic(IntPtr h);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll")] public static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern int GetWindowTextW(IntPtr h, StringBuilder s, int n);
  public struct RECT { public int L, T, R, B; }
}
"@
$p = Get-Process zula -ErrorAction SilentlyContinue | Select-Object -First 1
if (-not $p) { 'zula yok'; exit }
$h = $p.MainWindowHandle
"pid=$($p.Id) hwnd=$h baslik='$($p.MainWindowTitle)' responding=$($p.Responding)"
$style = [W]::GetWindowLong($h, -16)
$ex = [W]::GetWindowLong($h, -20)
"style=0x{0:X8} ex=0x{1:X8}" -f $style, $ex
"popup=$([bool]($style -band 0x80000000)) visible=$([bool]($style -band 0x10000000)) caption=$([bool]($style -band 0x00C00000)) thickframe=$([bool]($style -band 0x00040000))"
"exTopmost=$([bool]($ex -band 0x8)) exLayered=$([bool]($ex -band 0x80000)) exAppWindow=$([bool]($ex -band 0x40000)) exNoRedir=$([bool]($ex -band 0x200000))"
$r = New-Object W+RECT; [W]::GetWindowRect($h, [ref]$r) | Out-Null
$c = New-Object W+RECT; [W]::GetClientRect($h, [ref]$c) | Out-Null
"windowRect=$($r.L),$($r.T)-$($r.R),$($r.B) client=$($c.R)x$($c.B) zoomed=$([W]::IsZoomed($h)) iconic=$([W]::IsIconic($h))"
$fg = [W]::GetForegroundWindow(); $fpid = 0; [W]::GetWindowThreadProcessId($fg, [ref]$fpid) | Out-Null
$sb = New-Object System.Text.StringBuilder 256; [W]::GetClassNameW($fg, $sb, 256) | Out-Null
$sb2 = New-Object System.Text.StringBuilder 256; [W]::GetWindowTextW($fg, $sb2, 256) | Out-Null
"foreground=$fg pid=$fpid cls=$($sb.ToString()) title='$($sb2.ToString())'"
"screen=$([System.Windows.Forms.Screen]::PrimaryScreen.Bounds)"
