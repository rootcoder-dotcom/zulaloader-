# gh_windowed.ps1 - Alt+Enter ile oyunun KENDI pencere modunu tetikler,
# overlay'in istemci alanina oturup oturmadigini olcer (askiya alma YOK).
#   powershell -File tools\gh_windowed.ps1
$ErrorActionPreference='Continue'
Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class WD {
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte sc, uint fl, UIntPtr ex);
  [DllImport("user32.dll", EntryPoint="GetWindowLongPtrW")] public static extern IntPtr GetWindowLongPtrW(IntPtr h, int i);
}
"@
$script:g=[IntPtr]::Zero; $script:c=@()
$cb=[WD+EnumProc]{param($h,$l)
  $sb=New-Object System.Text.StringBuilder 128
  [WD]::GetClassNameW($h,$sb,128)|Out-Null
  if($sb.ToString() -eq 'acknex_mainwin' -and $script:g -eq [IntPtr]::Zero){ $script:g=$h }
  if($sb.ToString() -eq 'ZulaHelper'){ $script:c += $h }
  $true}
$null=[WD]::EnumWindows($cb,[IntPtr]::Zero)
if($script:g -eq [IntPtr]::Zero){ 'YOK: oyun yok'; exit 2 }
$ov=[IntPtr]::Zero
foreach($h in $script:c){ if([WD]::IsWindowVisible($h)){ $ov=$h; break } }
if($ov -eq [IntPtr]::Zero){ 'YOK: menu acik degil'; exit 2 }

function Sn([string]$t){
  $cr=New-Object WD+RECT; $org=New-Object WD+POINT; $orr=New-Object WD+RECT; $wr=New-Object WD+RECT
  $null=[WD]::GetClientRect($script:g,[ref]$cr)
  $org.X=$cr.Left; $org.Y=$cr.Top; $null=[WD]::ClientToScreen($script:g,[ref]$org)
  $null=[WD]::GetWindowRect($script:g,[ref]$wr)
  $null=[WD]::GetWindowRect($ov,[ref]$orr)
  $st=[WD]::GetWindowLongPtrW($script:g,-16).ToInt64()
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
$null=[WD]::SetForegroundWindow($script:g)
Start-Sleep -Milliseconds 500
'--- Alt+Enter (pencere modu) ---'
[WD]::keybd_event(0x12,0,0,[UIntPtr]::Zero)
[WD]::keybd_event(0x0D,0,0,[UIntPtr]::Zero)
Start-Sleep -Milliseconds 60
[WD]::keybd_event(0x0D,0,2,[UIntPtr]::Zero)
[WD]::keybd_event(0x12,0,2,[UIntPtr]::Zero)
Start-Sleep -Milliseconds 1600
Sn 'pencere'
Shot 'gh_windowed.png'
'--- Alt+Enter (geri) ---'
[WD]::keybd_event(0x12,0,0,[UIntPtr]::Zero)
[WD]::keybd_event(0x0D,0,0,[UIntPtr]::Zero)
Start-Sleep -Milliseconds 60
[WD]::keybd_event(0x0D,0,2,[UIntPtr]::Zero)
[WD]::keybd_event(0x12,0,2,[UIntPtr]::Zero)
Start-Sleep -Milliseconds 1600
Sn 'tam_ekran'
