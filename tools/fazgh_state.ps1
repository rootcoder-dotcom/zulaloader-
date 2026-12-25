# fazgh_state.ps1 - FAZ G/H kanit toplama (oyun acikken)
#   powershell -File tools\fazgh_state.ps1 [-Toggle] [-Shot C:\zula\gh.png]
# -Toggle: ZF_REQ_MENU ile menuyi acar/kapatir (ctl_menu.ps1).
# -Shot   : ekran goruntusu kaydeder.
# Kural: overlay dikdortgeni = GetClientRect(zula)+ClientToScreen(zula).
# GetWindowRect(zula) kullanilmaz (kenarlik tasar).
param([switch]$Toggle, [string]$Shot = '')
$ErrorActionPreference = 'Continue'
Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class GH {
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
  [StructLayout(LayoutKind.Sequential)] public struct CURSORINFO {
    public int cbSize; public int flags; public IntPtr hCursor; public POINT ptScreenPos;
  }
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool GetClipCursor(out RECT r);
  [DllImport("user32.dll")] public static extern bool GetCursorInfo(ref CURSORINFO ci);
  [DllImport("user32.dll", EntryPoint="GetWindowLongPtrW")] public static extern IntPtr GetWindowLongPtrW(IntPtr h, int idx);
  [DllImport("user32.dll", EntryPoint="GetClassLongPtrW")] public static extern IntPtr GetClassLongPtrW(IntPtr h, int idx);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern bool IsIconic(IntPtr h);
}
"@

$script:found = [IntPtr]::Zero
function Find-Wnd([string]$cls, [string]$proc) {
  $script:found = [IntPtr]::Zero
  $cb = [GH+EnumProc]{ param($h, $l)
    $sb = New-Object System.Text.StringBuilder 128
    [GH]::GetClassNameW($h, $sb, 128) | Out-Null
    if ($sb.ToString() -eq $cls) {
      $wpid = 0
      [GH]::GetWindowThreadProcessId($h, [ref]$wpid) | Out-Null
      $p = Get-Process -Id $wpid -ErrorAction SilentlyContinue
      if ($p -and $p.ProcessName -like $proc) { $script:found = $h; return $false }
    }
    return $true
  }
  $null = [GH]::EnumWindows($cb, [IntPtr]::Zero)
  return $script:found
}

if ($Toggle) {
  & (Join-Path $PSScriptRoot 'ctl_menu.ps1') | Out-Null
  Start-Sleep -Milliseconds 700
}

$g = Find-Wnd 'acknex_mainwin' 'zula*'
$o = Find-Wnd 'ZulaHelper' 'ZulaHelper*'
if ($g -eq [IntPtr]::Zero -or $o -eq [IntPtr]::Zero) {
  "YOK: oyun=$g overlay=$o (oyun acik mi?)"; exit 2
}

$cr = New-Object GH+RECT
$org = New-Object GH+POINT
$null = [GH]::GetClientRect($g, [ref]$cr)
$org.X = $cr.Left; $org.Y = $cr.Top
$null = [GH]::ClientToScreen($g, [ref]$org)
$want = [GH+RECT]::new()
$want.Left = $org.X; $want.Top = $org.Y
$want.Right = $org.X + $cr.Right; $want.Bottom = $org.Y + $cr.Bottom

$got = New-Object GH+RECT
$null = [GH]::GetWindowRect($o, [ref]$got)
$clip = New-Object GH+RECT
$hasClip = [GH]::GetClipCursor([ref]$clip)
$ci = New-Object GH+CURSORINFO
$ci.cbSize = [Runtime.InteropServices.Marshal]::SizeOf([type]'GH+CURSORINFO')
$null = [GH]::GetCursorInfo([ref]$ci)
$ex = [GH]::GetWindowLongPtrW($o, -20).ToInt64()
$st = [GH]::GetWindowLongPtrW($o, -16).ToInt64()
$cs = [GH]::GetClassLongPtrW($o, -18).ToInt64()
$menuOpen = (($ex -band 0x20) -eq 0) -and [GH]::IsWindowVisible($o)

"oyun hwnd=$g client=$($cr.Right)x$($cr.Bottom) org=$($org.X),$($org.Y)"
"beklenen overlay = $($want.Left),$($want.Top),$($want.Right),$($want.Bottom)"
"overlay hwnd=$o gercek  = $($got.Left),$($got.Top),$($got.Right),$($got.Bottom)"
"GEOMETRI = $(if ($want.Left -eq $got.Left -and $want.Top -eq $got.Top -and $want.Right -eq $got.Right -and $want.Bottom -eq $got.Bottom) {'GECERLI'} else {'TASMA'})"
"EXSTYLE = 0x$('{0:X}' -f $ex) TRANSPARENT=$((($ex -band 0x20) -ne 0)) TOPMOST=$((($ex -band 0x8) -ne 0))"
"STYLE caption=$((($st -band 0xC00000) -ne 0)) thickframe=$((($st -band 0x40000) -ne 0)) dropshadow=$((($cs -band 0x20000) -ne 0))"
"menu_acik=$menuOpen visible=$([GH]::IsWindowVisible($o)) iconic=$([GH]::IsIconic($g))"
"clip_aktif=$hasClip clip=$($clip.Left),$($clip.Top),$($clip.Right),$($clip.Bottom)"
"CLIP = $(if (-not $menuOpen) {'kapali (NULL beklenir)'} elseif ($hasClip -and $clip.Left -eq $want.Left -and $clip.Top -eq $want.Top -and $clip.Right -eq $want.Right -and $clip.Bottom -eq $want.Bottom) {'GECERLI'} else {'HATALI'})"
"cursor flags=$($ci.flags) h=$($ci.hCursor) pos=$($ci.ptScreenPos.X),$($ci.ptScreenPos.Y)"
"--- overlay.log son ---"
Get-Content C:\zula\overlay.log -Tail 8 -ErrorAction SilentlyContinue
"--- shinput.log son ---"
Get-Content C:\zula\shinput.log -Tail 6 -ErrorAction SilentlyContinue

if ($Shot) {
  Add-Type -AssemblyName System.Drawing
  Add-Type -AssemblyName System.Windows.Forms
  $b = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
  $bmp = New-Object System.Drawing.Bitmap $b.Width, $b.Height
  $gg = [System.Drawing.Graphics]::FromImage($bmp)
  $gg.CopyFromScreen($b.Location, [System.Drawing.Point]::Empty, $b.Size)
  $bmp.Save($Shot, [System.Drawing.Imaging.ImageFormat]::Png)
  $gg.Dispose(); $bmp.Dispose()
  "shot=$Shot ($($b.Width)x$($b.Height))"
}
