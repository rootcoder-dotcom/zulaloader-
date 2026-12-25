# gh_res.ps1 - YONETICI: cozunurluk degistir, overlay hizasini olc, geri al.
#   powershell -File tools\gh_res.ps1
param([int]$Width=1920,[int]$Height=1080)
$ErrorActionPreference='Continue'
Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class RE {
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [StructLayout(LayoutKind.Sequential, CharSet=CharSet.Unicode)]
  public struct DEVMODE {
    [MarshalAs(UnmanagedType.ByValTStr, SizeConst=32)] public string dmDeviceName;
    public ushort dmSpecVersion, dmDriverVersion, dmSize, dmDriverExtra;
    public uint dmFields;
    public int dmPositionX, dmPositionY;
    public uint dmDisplayOrientation, dmDisplayFixedOutput;
    public short dmColor, dmDuplex, dmYResolution, dmTTOption, dmCollate;
    [MarshalAs(UnmanagedType.ByValTStr, SizeConst=32)] public string dmFormName;
    public ushort dmLogPixels;
    public uint dmBitsPerPel, dmPelsWidth, dmPelsHeight;
    public uint dmDisplayFlags, dmDisplayFrequency;
    public uint dmICMMethod, dmICMIntent, dmMediaType, dmDitherType;
    public uint dmReserved1, dmReserved2, dmPanningWidth, dmPanningHeight;
  }
  [DllImport("user32.dll", CharSet=CharSet.Unicode)]
  public static extern int ChangeDisplaySettingsExW(string dev, ref DEVMODE dm, IntPtr hwnd, uint flags, IntPtr p);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)]
  public static extern bool EnumDisplaySettingsW(string dev, int mode, ref DEVMODE dm);
}
"@
function SetRes([int]$w,[int]$h){
  $dm=New-Object RE+DEVMODE
  $dm.dmSize=[uint16][Runtime.InteropServices.Marshal]::SizeOf([type]'RE+DEVMODE')
  $ok=[RE]::EnumDisplaySettingsW($null,0xFFFFFFFF,[ref]$dm)
  if(-not $ok){ Write-Host "EnumDisplaySettings HATA"; return -99 }
  $dm.dmFields = $dm.dmFields -bor 0x00080000 -bor 0x00100000
  $dm.dmPelsWidth=[uint32]$w; $dm.dmPelsHeight=[uint32]$h
  $r=[RE]::ChangeDisplaySettingsExW($null,[ref]$dm,[IntPtr]::Zero,0x00000004,[IntPtr]::Zero)
  Write-Host "ChangeDisplaySettingsEx(${w}x${h}) = $r (0=basarili)"
  return $r
}
$script:g=[IntPtr]::Zero; $script:c=@()
$cb=[RE+EnumProc]{param($h,$l)
  $sb=New-Object System.Text.StringBuilder 128
  [RE]::GetClassNameW($h,$sb,128)|Out-Null
  if($sb.ToString() -eq 'acknex_mainwin'){ $script:g=$h }
  if($sb.ToString() -eq 'ZulaHelper'){ $script:c += $h }
  $true}
$null=[RE]::EnumWindows($cb,[IntPtr]::Zero)
$ov=[IntPtr]::Zero
foreach($h in $script:c){ if([RE]::IsWindowVisible($h)){ $ov=$h; break } }
if($script:g -eq [IntPtr]::Zero){ 'YOK oyun'; exit 2 }
if($ov -eq [IntPtr]::Zero){ 'YOK menu (once menu ac)'; exit 2 }
function Sn([string]$t){
  $cr=New-Object RE+RECT; $org=New-Object RE+POINT; $orr=New-Object RE+RECT
  $null=[RE]::GetClientRect($script:g,[ref]$cr)
  $org.X=$cr.Left; $org.Y=$cr.Top; $null=[RE]::ClientToScreen($script:g,[ref]$org)
  $null=[RE]::GetWindowRect($ov,[ref]$orr)
  $w="$($org.X),$($org.Y),$($org.X+$cr.Right),$($org.Y+$cr.Bottom)"
  $o="$($orr.Left),$($orr.Top),$($orr.Right),$($orr.Bottom)"
  "$t : $(if($w -eq $o){'GECERLI'}else{'TASMA'}) client=$($cr.Right)x$($cr.Bottom) beklenen=$w overlay=$o"
}
function Shot([string]$n){
  Add-Type -AssemblyName System.Drawing; Add-Type -AssemblyName System.Windows.Forms
  $b=[System.Windows.Forms.Screen]::PrimaryScreen.Bounds
  $bmp=New-Object System.Drawing.Bitmap $b.Width,$b.Height
  $gg=[System.Drawing.Graphics]::FromImage($bmp)
  $gg.CopyFromScreen($b.Location,[System.Drawing.Point]::Empty,$b.Size)
  $bmp.Save((Join-Path 'C:\zula' $n),[System.Drawing.Imaging.ImageFormat]::Png)
  $gg.Dispose(); $bmp.Dispose(); "shot=$n ($($b.Width)x$($b.Height))"
}
"degistir -> ${Width}x${Height}"
$r1=SetRes $Width $Height
if($r1 -eq 0){
  Start-Sleep -Seconds 4
  Sn 'yeni_cozunurluk'
  Shot ("gh_res_${Width}.png")
}
'geri -> 2560x1440'
$r2=SetRes 2560 1440
if($r2 -eq 0){
  Start-Sleep -Seconds 4
  Sn 'geri'
}
