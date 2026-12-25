# gh_border_elev.ps1 - YONETICI: oyun calisirken kenarlik ekle, overlay hizasini olc.
$ErrorActionPreference='Continue'
Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class BE {
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int cx, int cy, uint f);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll", EntryPoint="GetWindowLongPtrW")] public static extern IntPtr GetWindowLongPtrW(IntPtr h, int i);
  [DllImport("user32.dll", EntryPoint="SetWindowLongPtrW")] public static extern IntPtr SetWindowLongPtrW(IntPtr h, int i, IntPtr v);
}
"@
$script:g=[IntPtr]::Zero; $script:c=@()
$cb=[BE+EnumProc]{param($h,$l)
  $sb=New-Object System.Text.StringBuilder 128
  [BE]::GetClassNameW($h,$sb,128)|Out-Null
  if($sb.ToString() -eq 'acknex_mainwin'){ $script:g=$h }
  if($sb.ToString() -eq 'ZulaHelper'){ $script:c += $h }
  $true}
$null=[BE]::EnumWindows($cb,[IntPtr]::Zero)
$ov=[IntPtr]::Zero
foreach($h in $script:c){ if([BE]::IsWindowVisible($h)){ $ov=$h; break } }
"dbg g=$($script:g) cand=$($script:c.Count) ov=$ov"
if($script:g -eq [IntPtr]::Zero){ 'YOK oyun'; exit 2 }
if($ov -eq [IntPtr]::Zero){ 'YOK menu'; exit 2 }

function Sn([string]$t){
  $cr=New-Object BE+RECT; $org=New-Object BE+POINT; $orr=New-Object BE+RECT
  $null=[BE]::GetClientRect($script:g,[ref]$cr)
  $org.X=$cr.Left; $org.Y=$cr.Top; $null=[BE]::ClientToScreen($script:g,[ref]$org)
  $null=[BE]::GetWindowRect($ov,[ref]$orr)
  $st=[BE]::GetWindowLongPtrW($script:g,-16).ToInt64()
  $w="$($org.X),$($org.Y),$($org.X+$cr.Right),$($org.Y+$cr.Bottom)"
  $o="$($orr.Left),$($orr.Top),$($orr.Right),$($orr.Bottom)"
  "$t : $(if($w -eq $o){'GECERLI'}else{'TASMA'}) caption=$((($st -band 0xC00000) -ne 0)) client=$($cr.Right)x$($cr.Bottom) beklenen=$w overlay=$o"
}
function Shot([string]$n){
  Add-Type -AssemblyName System.Drawing; Add-Type -AssemblyName System.Windows.Forms
  $b=[System.Windows.Forms.Screen]::PrimaryScreen.Bounds
  $bmp=New-Object System.Drawing.Bitmap $b.Width,$b.Height
  $gg=[System.Drawing.Graphics]::FromImage($bmp)
  $gg.CopyFromScreen($b.Location,[System.Drawing.Point]::Empty,$b.Size)
  $bmp.Save((Join-Path 'C:\zula' $n),[System.Drawing.Imaging.ImageFormat]::Png)
  $gg.Dispose(); $bmp.Dispose(); "shot=$n"
}
$base=[BE]::GetWindowLongPtrW($script:g,-16).ToInt64()
"base=0x{0:X}" -f $base
$null=[BE]::SetWindowLongPtrW($script:g,-16,[IntPtr]($base -bor 0xC00000 -bor 0x40000))
$null=[BE]::SetWindowPos($script:g,[IntPtr]::Zero,120,90,0,0,0x0020 -bor 0x0001 -bor 0x0004 -bor 0x0010)
Start-Sleep -Milliseconds 1000
Sn 'kenarlik'
Shot 'gh_border_elev.png'
$null=[BE]::SetWindowLongPtrW($script:g,-16,[IntPtr]$base)
$null=[BE]::SetWindowPos($script:g,[IntPtr]::Zero,0,0,0,0,0x0020 -bor 0x0001 -bor 0x0004 -bor 0x0010)
Start-Sleep -Milliseconds 900
Sn 'geri'
