# gh_hold2.ps1 - motorun her-kare geri almasini yenmek icin sureci ASKIYA ALIP
# tasima/kenarlik olcumunu gercek istemci alanina gore yapar.
#   powershell -File tools\gh_hold2.ps1
$ErrorActionPreference='Continue'
Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class H2 {
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
  [StructLayout(LayoutKind.Sequential)] public struct CURSORINFO { public int cbSize; public int flags; public IntPtr hCursor; public POINT pt; }
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint fl);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern bool GetClipCursor(out RECT r);
  [DllImport("user32.dll")] public static extern bool GetCursorInfo(ref CURSORINFO ci);
  [DllImport("user32.dll", EntryPoint="GetWindowLongPtrW")] public static extern IntPtr GetWindowLongPtrW(IntPtr h, int i);
  [DllImport("user32.dll", EntryPoint="SetWindowLongPtrW")] public static extern IntPtr SetWindowLongPtrW(IntPtr h, int i, IntPtr v);
  [DllImport("kernel32.dll", SetLastError=true)] public static extern IntPtr OpenProcess(uint acc, bool inh, uint pid);
  [DllImport("kernel32.dll")] public static extern bool CloseHandle(IntPtr h);
  [DllImport("ntdll.dll")] public static extern int NtSuspendProcess(IntPtr h);
  [DllImport("ntdll.dll")] public static extern int NtResumeProcess(IntPtr h);
}
"@
$script:g=[IntPtr]::Zero; $script:ov=[IntPtr]::Zero
$cb=[H2+EnumProc]{param($h,$l)
  $sb=New-Object System.Text.StringBuilder 128
  [H2]::GetClassNameW($h,$sb,128)|Out-Null
  if($sb.ToString() -eq 'acknex_mainwin'){$script:g=$h;return $false}
  if($sb.ToString() -eq 'ZulaHelper'){$script:ov=$h}
  $true}
$null=[H2]::EnumWindows($cb,[IntPtr]::Zero)
$z=Get-Process zula

function Suspend {
  $script:ph=[H2]::OpenProcess(0x0800,$false,[uint32]$z.Id)
  if($script:ph -eq [IntPtr]::Zero){ 'HATA: OpenProcess err=' + [Runtime.InteropServices.Marshal]::GetLastWin32Error(); exit 3 }
  $r=[H2]::NtSuspendProcess($script:ph)
  "askiya alindi nt=$r"
}
function Resume {
  if($script:ph -ne [IntPtr]::Zero){ [H2]::NtResumeProcess($script:ph)|Out-Null; [H2]::CloseHandle($script:ph)|Out-Null }
  $script:ph=[IntPtr]::Zero
  'devam ettirildi'
}
function Sample([string]$tag){
  $cr=New-Object H2+RECT; $org=New-Object H2+POINT; $orr=New-Object H2+RECT
  $null=[H2]::GetClientRect($script:g,[ref]$cr)
  $org.X=$cr.Left; $org.Y=$cr.Top; $null=[H2]::ClientToScreen($script:g,[ref]$org)
  $null=[H2]::GetWindowRect($script:ov,[ref]$orr)
  $st=[H2]::GetWindowLongPtrW($script:g,-16).ToInt64()
  $cap=(($st -band 0xC00000) -ne 0)
  $w="$($org.X),$($org.Y),$($org.X+$cr.Right),$($org.Y+$cr.Bottom)"
  $o="$($orr.Left),$($orr.Top),$($orr.Right),$($orr.Bottom)"
  $ok=($w -eq $o)
  "$tag : $(if($ok){'GECERLI'}else{'TASMA'}) caption=$cap client=$($cr.Right)x$($cr.Bottom) beklenen=$w overlay=$o"
}
function Shot([string]$n){
  Add-Type -AssemblyName System.Drawing; Add-Type -AssemblyName System.Windows.Forms
  $b=[System.Windows.Forms.Screen]::PrimaryScreen.Bounds
  $bmp=New-Object System.Drawing.Bitmap $b.Width,$b.Height
  $gg=[System.Drawing.Graphics]::FromImage($bmp)
  $gg.CopyFromScreen($b.Location,[System.Drawing.Point]::Empty,$b.Size)
  $p=Join-Path 'C:\zula' $n
  $bmp.Save($p,[System.Drawing.Imaging.ImageFormat]::Png)
  $gg.Dispose(); $bmp.Dispose(); "shot=$p"
}

$baseSt=[H2]::GetWindowLongPtrW($script:g,-16).ToInt64()
Suspend
try {
  '--- ASKIDA: tasi 120,90 ---'
  $null=[H2]::SetWindowPos($script:g,[IntPtr]::Zero,120,90,0,0,0x0001 -bor 0x0004 -bor 0x0010)
  Start-Sleep -Milliseconds 800
  Sample 'tasi'
  '--- ASKIDA: kenarlik ekle ---'
  $null=[H2]::SetWindowLongPtrW($script:g,-16,[IntPtr]($baseSt -bor 0xC00000 -bor 0x40000))
  $null=[H2]::SetWindowPos($script:g,[IntPtr]::Zero,0,0,0,0,0x0020 -bor 0x0002 -bor 0x0001 -bor 0x0004)
  Start-Sleep -Milliseconds 900
  Sample 'kenarlik'
  Shot 'gh_border_suspend.png'
  '--- ASKIDA: kenarlik kaldir ---'
  $null=[H2]::SetWindowLongPtrW($script:g,-16,[IntPtr]$baseSt)
  $null=[H2]::SetWindowPos($script:g,[IntPtr]::Zero,0,0,0,0,0x0020 -bor 0x0002 -bor 0x0001 -bor 0x0004)
  Start-Sleep -Milliseconds 800
  Sample 'kenar_kaldir'
} finally { Resume }

Start-Sleep -Milliseconds 800
Sample 'devam_sonrasi'
