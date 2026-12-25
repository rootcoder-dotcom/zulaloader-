# gh_hold.ps1 - oyun konumu/kenarligi kendi geri aliyorsa zorla tutup olcer.
#   powershell -File tools\gh_hold.ps1
$ErrorActionPreference='Continue'
Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class Hold {
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint fl);
  [DllImport("user32.dll", EntryPoint="GetWindowLongPtrW")] public static extern IntPtr GetWindowLongPtrW(IntPtr h, int i);
  [DllImport("user32.dll", EntryPoint="SetWindowLongPtrW")] public static extern IntPtr SetWindowLongPtrW(IntPtr h, int i, IntPtr v);
}
"@
$script:g=[IntPtr]::Zero; $script:ov=[IntPtr]::Zero
$cb=[Hold+EnumProc]{param($h,$l)
  $sb=New-Object System.Text.StringBuilder 128
  [Hold]::GetClassNameW($h,$sb,128)|Out-Null
  if($sb.ToString() -eq 'acknex_mainwin'){$script:g=$h;return $false}
  if($sb.ToString() -eq 'ZulaHelper'){$script:ov=$h}
  $true}
$null=[Hold]::EnumWindows($cb,[IntPtr]::Zero)

function Sample([string]$tag){
  $cr=New-Object Hold+RECT; $org=New-Object Hold+POINT; $orr=New-Object Hold+RECT
  $null=[Hold]::GetClientRect($script:g,[ref]$cr)
  $org.X=$cr.Left; $org.Y=$cr.Top; $null=[Hold]::ClientToScreen($script:g,[ref]$org)
  $null=[Hold]::GetWindowRect($script:ov,[ref]$orr)
  $st=[Hold]::GetWindowLongPtrW($script:g,-16).ToInt64()
  $cap=(($st -band 0xC00000) -ne 0)
  $w="$($org.X),$($org.Y),$($org.X+$cr.Right),$($org.Y+$cr.Bottom)"
  $o="$($orr.Left),$($orr.Top),$($orr.Right),$($orr.Bottom)"
  $ok=($w -eq $o)
  "$tag : $(if($ok){'GECERLI'}else{'TASMA'}) caption=$cap client=$($cr.Right)x$($cr.Bottom) org=$($org.X),$($org.Y) beklenen=$w overlay=$o"
}

'--- HOLD MOVE 120,90 (1.5 sn) ---'
$sw=[Diagnostics.Stopwatch]::StartNew()
while($sw.ElapsedMilliseconds -lt 1500){
  $null=[Hold]::SetWindowPos($script:g,[IntPtr]::Zero,120,90,0,0,0x0001 -bor 0x0004 -bor 0x0010)
  Start-Sleep -Milliseconds 30
}
Sample 'tutma'
Start-Sleep -Milliseconds 700
Sample 'birakma'

'--- HOLD BORDER (1.5 sn) ---'
$base=[Hold]::GetWindowLongPtrW($script:g,-16).ToInt64()
$sw.Restart()
while($sw.ElapsedMilliseconds -lt 1500){
  $null=[Hold]::SetWindowLongPtrW($script:g,-16,[IntPtr]($base -bor 0xC00000 -bor 0x40000))
  $null=[Hold]::SetWindowPos($script:g,[IntPtr]::Zero,0,0,0,0,0x0020 -bor 0x0002 -bor 0x0001 -bor 0x0004)
  Start-Sleep -Milliseconds 30
}
Sample 'kenar_tutma'
Add-Type -AssemblyName System.Drawing; Add-Type -AssemblyName System.Windows.Forms
$b=[System.Windows.Forms.Screen]::PrimaryScreen.Bounds
$bmp=New-Object System.Drawing.Bitmap $b.Width,$b.Height
$gg=[System.Drawing.Graphics]::FromImage($bmp)
$gg.CopyFromScreen($b.Location,[System.Drawing.Point]::Empty,$b.Size)
$bmp.Save('C:\zula\gh_border_hold.png',[System.Drawing.Imaging.ImageFormat]::Png)
$gg.Dispose(); $bmp.Dispose()
'shot=C:\zula\gh_border_hold.png'
Start-Sleep -Milliseconds 900
Sample 'kenar_birakma'
