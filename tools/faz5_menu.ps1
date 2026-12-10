# FAZ 5 menü testi: görünürlük stilleri + simge durumu + fps (menü açık/kapalı)
$ErrorActionPreference='SilentlyContinue'
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class MT {
  [DllImport("user32.dll")] public static extern IntPtr GetWindowLongPtr(IntPtr h, int i);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow2();
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int c);
  [DllImport("user32.dll")] public static extern bool IsIconic(IntPtr h);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern int GetWindowThreadProcessId(IntPtr h, out int p);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll")] public static extern uint SendInput(uint n, INPUT[] inp, int sz);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L,T,R,B; }
  [StructLayout(LayoutKind.Sequential)] public struct INPUT { public uint type; public INPUTUNION u; }
  [StructLayout(LayoutKind.Explicit)] public struct INPUTUNION {
    [FieldOffset(0)] public KEYBD ki; [FieldOffset(0)] public MOUSE mi;
  }
  [StructLayout(LayoutKind.Sequential)] public struct KEYBD { public ushort vk; public ushort scan; public uint flags; public uint time; public IntPtr extra; }
  [StructLayout(LayoutKind.Sequential)] public struct MOUSE { public int dx; public int dy; public uint data; public uint flags; public uint time; public IntPtr extra; }
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  public static System.Collections.Generic.List<IntPtr> list = new System.Collections.Generic.List<IntPtr>();
  public static bool CB(IntPtr h, IntPtr l) { list.Add(h); return true; }
  public static void KeyTap(ushort vk) {
    INPUT[] a = new INPUT[2];
    a[0].type = 1; a[0].u.ki.vk = vk; a[0].u.ki.flags = 0;
    a[1].type = 1; a[1].u.ki.vk = vk; a[1].u.ki.flags = 2;
    SendInput(2, a, Marshal.SizeOf(typeof(INPUT)));
  }
}
"@

$z = Get-Process zula | Select-Object -First 1
if (-not $z) { Write-Output 'HATA: zula yok'; exit 1 }

# --- ZulaHelper pencerelerini bul ---
[MT]::list.Clear()
[MT]::EnumWindows([MT+EnumProc]{ param($h,$l) [MT]::CB($h,$l) }, [IntPtr]::Zero) | Out-Null
$ovs = @(); $owner = $null
foreach ($h in [MT]::list) {
    $p = 0; [MT]::GetWindowThreadProcessId($h, [ref]$p) | Out-Null
    $pr = Get-Process -Id $p -ErrorAction SilentlyContinue
    if ($pr -and $pr.Name -eq 'ZulaHelper') {
        $r = New-Object MT+RECT; [MT]::GetWindowRect($h, [ref]$r) | Out-Null
        if ($r.R - $r.L -gt 100) { $ovs += $h } else { $owner = $h }
    }
}
if (-not $ovs) { Write-Output 'HATA: overlay penceresi yok'; exit 1 }
$ov = $ovs[0]
$ex = [MT]::GetWindowLongPtr($ov, -20).ToInt64()
$st = [MT]::GetWindowLongPtr($ov, -16).ToInt64()
Write-Output ('--- stil ---')
Write-Output ('  EX=0x{0:X8} TOOL={1} NOACT={2} LAYER={3} TOPMOST={4} APPWND={5} TRANSP={6} POPUP={7}' -f $ex,
  (($ex -band 0x20) -ne 0), (($ex -band 0x8000000) -ne 0), (($ex -band 0x80000) -ne 0),
  (($ex -band 0x8) -ne 0), (($ex -band 0x40000) -ne 0), (($ex -band 0x20) -ne 0),
  (($st -band 0x80000000) -ne 0))
Write-Output ('  sahip gizli={0} (0x0 pencere)' -f (-not [MT]::IsWindowVisible($owner)))

# --- hizalama ---
$gr = New-Object MT+RECT; [MT]::GetWindowRect($z.MainWindowHandle, [ref]$gr) | Out-Null
$or = New-Object MT+RECT; [MT]::GetWindowRect($ov, [ref]$or) | Out-Null
Write-Output ('--- hizalama ---')
Write-Output ('  oyun={0},{1}-{2},{3}  overlay={4},{5}-{6},{7}  birebir={8}' -f `
  $gr.L,$gr.T,$gr.R,$gr.B, $or.L,$or.T,$or.R,$or.B,
  ($gr.L -eq $or.L -and $gr.T -eq $or.T -and $gr.R -eq $or.R -and $gr.B -eq $or.B))

# --- 1) simge durumuna indir / geri al ---
Remove-Item 'C:\zula\overlay.log' -Force
[MT]::ShowWindow($z.MainWindowHandle, 6) | Out-Null   # SW_MINIMIZE
Start-Sleep -Seconds 2
$v1 = [MT]::IsWindowVisible($ov)
[MT]::ShowWindow($z.MainWindowHandle, 9) | Out-Null   # SW_RESTORE
Start-Sleep -Seconds 2
$v2 = [MT]::IsWindowVisible($ov)
Write-Output ('--- simge durumu ---')
Write-Output ('  minimizde overlay gorunur={0} (False beklenir), geri alinca={1} (True beklenir)' -f $v1, $v2)

# --- 2) fps: menu KAPALI 10 sn olcum ---
[MT]::SetForegroundWindow($z.MainWindowHandle) | Out-Null
Start-Sleep -Seconds 11
$f1 = Select-String -Path 'C:\zula\overlay.log' -Pattern '\[fps\].*menu=0' | Select-Object -Last 1
Write-Output ('--- fps menu kapali ---')
if ($f1) { Write-Output ('  ' + $f1.Line) } else { Write-Output '  [fps] menu=0 satiri YOK' }

# --- 3) INSERT ile menu AC, 10 sn olcum ---
[MT]::KeyTap(0x2D)   # VK_INSERT
Start-Sleep -Milliseconds 500
$m1 = Select-String -Path 'C:\zula\overlay.log' -Pattern '\[menu\] acildi' | Select-Object -Last 1
Write-Output ('--- menu acildi kaniti ---')
if ($m1) { Write-Output ('  ' + $m1.Line) } else { Write-Output '  [menu] acildi YOK' }
$ex2 = [MT]::GetWindowLongPtr($ov, -20).ToInt64()
Write-Output ('  EX (menu acik) TRANSP={0} (False beklenir)' -f (($ex2 -band 0x20) -ne 0))
Start-Sleep -Seconds 11
$f2 = Select-String -Path 'C:\zula\overlay.log' -Pattern '\[fps\].*menu=1' | Select-Object -Last 1
Write-Output ('--- fps menu acik ---')
if ($f2) { Write-Output ('  ' + $f2.Line) } else { Write-Output '  [fps] menu=1 satiri YOK' }
$inp = Select-String -Path 'C:\zula\overlay.log' -Pattern '\[inp\]' | Select-Object -Last 1
if ($inp) { Write-Output ('  imleç: ' + $inp.Line) } else { Write-Output '  [inp] satiri YOK' }

# --- 4) menuyu kapat ---
[MT]::KeyTap(0x2D)
Start-Sleep -Milliseconds 500
$m2 = Select-String -Path 'C:\zula\overlay.log' -Pattern '\[menu\] kapandi' | Select-Object -Last 1
if ($m2) { Write-Output ('  kapat: ' + $m2.Line) } else { Write-Output '  [menu] kapandi YOK' }
$ex3 = [MT]::GetWindowLongPtr($ov, -20).ToInt64()
Write-Output ('  EX (menu kapali) TRANSP={0} (True beklenir)' -f (($ex3 -band 0x20) -ne 0))

Write-Output ('--- gorunurluk loglari ---')
Select-String -Path 'C:\zula\overlay.log' -Pattern '\[vis\]|\[menu\]' | Select-Object -Last 6 | ForEach-Object { Write-Output ('  ' + $_.Line) }
