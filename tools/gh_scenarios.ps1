# gh_scenarios.ps1 - FAZ G/H kalan kabul senaryolari (YONETICI, menu ACIK olmali)
#   powershell -File tools\gh_scenarios.ps1
# Sira: 20 ac/kapa -> simge/geri -> (en sonda) askili kenarlik testi.
# Kenarlik testi DX9'i kisa sure askiya alir; oyun reset verirse sonraki
# acilista kalan maddeler zaten toplanmis olur.
param([string]$ShotDir = 'C:\zula')
$ErrorActionPreference='Continue'
Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class SC {
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
  [StructLayout(LayoutKind.Sequential)] public struct CURSORINFO { public int cbSize; public int flags; public IntPtr hCursor; public POINT pt; }
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int cx, int cy, uint f);
  [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int c);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern bool IsIconic(IntPtr h);
  [DllImport("user32.dll")] public static extern bool GetClipCursor(out RECT r);
  [DllImport("user32.dll")] public static extern bool GetCursorInfo(ref CURSORINFO ci);
  [DllImport("user32.dll", EntryPoint="GetWindowLongPtrW")] public static extern IntPtr GetWindowLongPtrW(IntPtr h, int i);
  [DllImport("user32.dll", EntryPoint="SetWindowLongPtrW")] public static extern IntPtr SetWindowLongPtrW(IntPtr h, int i, IntPtr v);
  [DllImport("kernel32.dll", SetLastError=true)] public static extern IntPtr OpenProcess(uint a, bool i, uint pid);
  [DllImport("kernel32.dll")] public static extern bool CloseHandle(IntPtr h);
  [DllImport("ntdll.dll")] public static extern int NtSuspendProcess(IntPtr h);
  [DllImport("ntdll.dll")] public static extern int NtResumeProcess(IntPtr h);
}
"@
$script:g=[IntPtr]::Zero; $script:ov=[IntPtr]::Zero; $script:cands=@()
$cb=[SC+EnumProc]{param($h,$l)
  $sb=New-Object System.Text.StringBuilder 128
  [SC]::GetClassNameW($h,$sb,128)|Out-Null
  $c=$sb.ToString()
  if($c -eq 'acknex_mainwin' -and $script:g -eq [IntPtr]::Zero){ $script:g=$h }
  if($c -eq 'ZulaHelper'){ $script:cands += $h }
  $true}
function ReFind {
  $script:g=[IntPtr]::Zero; $script:ov=[IntPtr]::Zero; $script:cands=@()
  $null=[SC]::EnumWindows($cb,[IntPtr]::Zero)
  foreach($h in $script:cands){ if([SC]::IsWindowVisible($h)){ $script:ov=$h; break } }
}
ReFind
if($script:g -eq [IntPtr]::Zero){ 'YOK: acknex_mainwin yok'; exit 2 }
function EnsureOpen {
  ReFind
  if($script:ov -ne [IntPtr]::Zero -and [SC]::IsWindowVisible($script:ov)){ return $true }
  & (Join-Path $PSScriptRoot 'ctl_menu.ps1') | Out-Null
  Start-Sleep -Milliseconds 1200
  ReFind
  return ($script:ov -ne [IntPtr]::Zero -and [SC]::IsWindowVisible($script:ov))
}
if(-not (EnsureOpen)){ 'YOK: menu acilamadi'; exit 2 }

function Want {
  $cr=New-Object SC+RECT; $org=New-Object SC+POINT
  $null=[SC]::GetClientRect($script:g,[ref]$cr)
  $org.X=$cr.Left; $org.Y=$cr.Top; $null=[SC]::ClientToScreen($script:g,[ref]$org)
  @{L=$org.X;T=$org.Y;R=($org.X+$cr.Right);B=($org.Y+$cr.Bottom);W=$cr.Right;H=$cr.Bottom}
}
function OvRect {
  if($script:ov -eq [IntPtr]::Zero -or -not [SC]::IsWindowVisible($script:ov)){ return $null }
  $r=New-Object SC+RECT; $null=[SC]::GetWindowRect($script:ov,[ref]$r)
  @{L=$r.Left;T=$r.Top;R=$r.Right;B=$r.Bottom}
}
function Hizali {
  $w=Want; $o=OvRect
  if($null -eq $o){ return $false }
  ($o.L -eq $w.L -and $o.T -eq $w.T -and $o.R -eq $w.R -and $o.B -eq $w.B)
}
function Yaz([string]$t){
  $w=Want; $o=OvRect
  if($null -eq $o){ "$t : GIZLI beklenen=$($w.L),$($w.T),$($w.R),$($w.B)"; return }
  "$t : $(if(Hizali){'GECERLI'}else{'TASMA'}) beklenen=$($w.L),$($w.T),$($w.R),$($w.B) gercek=$($o.L),$($o.T),$($o.R),$($o.B)"
}
function Shot([string]$n){
  Add-Type -AssemblyName System.Drawing; Add-Type -AssemblyName System.Windows.Forms
  $b=[System.Windows.Forms.Screen]::PrimaryScreen.Bounds
  $bmp=New-Object System.Drawing.Bitmap $b.Width,$b.Height
  $gg=[System.Drawing.Graphics]::FromImage($bmp)
  $gg.CopyFromScreen($b.Location,[System.Drawing.Point]::Empty,$b.Size)
  $p=Join-Path $ShotDir $n; $bmp.Save($p,[System.Drawing.Imaging.ImageFormat]::Png)
  $gg.Dispose(); $bmp.Dispose(); "shot=$p"
}
$sapma=0

'== 1: 20 ac/kapa =='
$script:hs=@()
for($i=1;$i -le 20;$i++){
  & (Join-Path $PSScriptRoot 'ctl_menu.ps1') | Out-Null
  Start-Sleep -Milliseconds 380
  $vis=[SC]::IsWindowVisible($script:ov)
  if($vis){
    $ex=[SC]::GetWindowLongPtrW($script:ov,-20).ToInt64()
    $tr=(($ex -band 0x20) -ne 0)
    $h=Hizali
    if(-not $h -or $tr){ $sapma++; "dongu$i : SAPMA hizali=$h transparent=$tr" }
  } else {
    if($script:ov -ne [IntPtr]::Zero){
      $ex=[SC]::GetWindowLongPtrW($script:ov,-20).ToInt64()
      $tr=(($ex -band 0x20) -ne 0)
      if(-not $tr){ $sapma++; "dongu$i : SAPMA kapali ama TRANSPARENT=False (kalinti)" }
    }
  }
}
"dongu : sapma=$sapma/20"
if(-not (EnsureOpen)){ 'HATA: dongu sonu acilamadi' } else { Yaz '20_dongu_son' }
$clip=New-Object SC+RECT; $hc=[SC]::GetClipCursor([ref]$clip)
$w=Want; $ci=New-Object SC+CURSORINFO
$ci.cbSize=[Runtime.InteropServices.Marshal]::SizeOf([type]'SC+CURSORINFO'); $null=[SC]::GetCursorInfo([ref]$ci)
"clip_aktif=$hc $($clip.Left),$($clip.Top),$($clip.Right),$($clip.Bottom) beklenen=$($w.L),$($w.T),$($w.R),$($w.B)"
"cursor_flags=$($ci.flags) h=$($ci.hCursor)"
Shot 'gh_final.png'

'== 2: simge / geri =='
$null=[SC]::PostMessageW($script:g,0x0112,[IntPtr]0xF020,[IntPtr]::Zero)
Start-Sleep -Milliseconds 1200
$gizli = -not [SC]::IsWindowVisible($script:ov)
"simge : overlay_gizli=$gizli iconic=$([SC]::IsIconic($script:g))"
$null=[SC]::ShowWindow($script:g,9)
$t=0
while($t -lt 8000 -and [SC]::IsIconic($script:g)){ Start-Sleep -Milliseconds 400; $t+=400 }
Start-Sleep -Milliseconds 700
ReFind
"geri : iconic=$([SC]::IsIconic($script:g)) sure=${t}ms"
Yaz 'simge_geri'

'== 3: askili kenarlik (menu ACIK) =='
$z=Get-Process zula
$ph=[SC]::OpenProcess(0x0800,$false,[uint32]$z.Id)
"openprocess=$ph err=$([Runtime.InteropServices.Marshal]::GetLastWin32Error())"
if($ph -ne [IntPtr]::Zero){
  $base=[SC]::GetWindowLongPtrW($script:g,-16).ToInt64()
  "suspend=$([SC]::NtSuspendProcess($ph))"
  try{
    $null=[SC]::SetWindowLongPtrW($script:g,-16,[IntPtr]($base -bor 0xC00000 -bor 0x40000))
    $null=[SC]::SetWindowPos($script:g,[IntPtr]::Zero,120,90,0,0,0x0020 -bor 0x0001 -bor 0x0004 -bor 0x0010)
    Start-Sleep -Milliseconds 900
    Yaz 'kenarlik_askida'
    Shot 'gh_border_live.png'
  } finally {
    $null=[SC]::SetWindowLongPtrW($script:g,-16,[IntPtr]$base)
    $null=[SC]::SetWindowPos($script:g,[IntPtr]::Zero,0,0,0,0,0x0020 -bor 0x0001 -bor 0x0004 -bor 0x0010)
    Start-Sleep -Milliseconds 500
    "resume=$([SC]::NtResumeProcess($ph))"; [SC]::CloseHandle($ph)|Out-Null
  }
  Start-Sleep -Milliseconds 1400
  Yaz 'kenarlik_sonrasi'
}
"SONUC_SAPMA=$sapma"
