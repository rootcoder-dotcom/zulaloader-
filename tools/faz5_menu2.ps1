# FAZ 5 menu testi v2
# Fark v1: konsol gizlenir, her adimda oyun ONE ALINIR (ForceFg),
# foreground pid her adimda raporlanir (odak calan bulunur).
$ErrorActionPreference = 'SilentlyContinue'
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class MT2 {
  [DllImport("user32.dll")] public static extern IntPtr GetWindowLongPtr(IntPtr h, int i);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int c);
  [DllImport("user32.dll")] public static extern bool IsIconic(IntPtr h);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr GetWindow(IntPtr h, int c);
  [DllImport("user32.dll")] public static extern int GetWindowThreadProcessId(IntPtr h, out int p);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll")] public static extern bool AttachThreadInput(uint a, uint b, bool c);
  [DllImport("user32.dll")] public static extern void keybd_event(byte vk, byte sc, uint f, UIntPtr e);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, uint d, UIntPtr e);
  [DllImport("kernel32.dll")] public static extern uint GetCurrentThreadId();
  [DllImport("kernel32.dll")] public static extern IntPtr GetConsoleWindow();
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L,T,R,B; }
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  public static System.Collections.Generic.List<IntPtr> list = new System.Collections.Generic.List<IntPtr>();
  public static bool CB(IntPtr h, IntPtr l) { list.Add(h); return true; }
  public static void KeyTap(byte vk) {
    keybd_event(vk, 0, 0, UIntPtr.Zero);
    keybd_event(vk, 0, 2, UIntPtr.Zero);
  }
  public static void MouseD(int dx, int dy) { mouse_event(0x0001, dx, dy, 0, UIntPtr.Zero); }
}
"@

$LOG = 'C:\zula\overlay.log'

function FgPid() {
    $h = [MT2]::GetForegroundWindow(); $p = 0
    [MT2]::GetWindowThreadProcessId($h, [ref]$p) | Out-Null
    return $p
}
function ForceFg([IntPtr]$h) {
    $p = 0
    $fg = [MT2]::GetForegroundWindow()
    $t1 = [MT2]::GetWindowThreadProcessId($fg, [ref]$p)
    $t2 = [MT2]::GetCurrentThreadId()
    [MT2]::AttachThreadInput($t2, $t1, $true) | Out-Null
    [MT2]::SetForegroundWindow($h) | Out-Null
    [MT2]::AttachThreadInput($t2, $t1, $false) | Out-Null
    Start-Sleep -Milliseconds 400
}
function LastLine([string]$pat) {
    $m = Select-String -Path $LOG -Pattern $pat | Select-Object -Last 1
    if ($m) { return $m.Line } else { return '' }
}
function WaitNew([string]$pat, [string]$before, [int]$sec) {
    $t = 0
    while ($t -lt $sec) {
        Start-Sleep -Seconds 1
        $t++
        $c = LastLine $pat
        if ($c -and $c -ne $before) { return $c }
    }
    return ''
}
function GetField([string]$line, [string]$key) {
    if ($line -match ([regex]::Escape($key) + '=([^\s]+)')) { return $Matches[1] }
    return ''
}
function MouseBurst([int]$n, [int]$dx, [int]$dy) {
    for ($i = 0; $i -lt $n; $i++) {
        [MT2]::MouseD($dx, $dy)
        Start-Sleep -Milliseconds 80
    }
}

# ---------- pencere bul ----------
$z = Get-Process zula -ErrorAction SilentlyContinue | Select-Object -First 1
if (-not $z) { Write-Output 'HATA oyun processi yok'; exit 1 }

[MT2]::list.Clear()
[MT2]::EnumWindows([MT2+EnumProc]{ param($h,$l) [MT2]::CB($h,$l) }, [IntPtr]::Zero) | Out-Null
$ovs = @(); $owner = $null
foreach ($h in [MT2]::list) {
    $p = 0; [MT2]::GetWindowThreadProcessId($h, [ref]$p) | Out-Null
    $pr = Get-Process -Id $p -ErrorAction SilentlyContinue
    if ($pr -and $pr.Name -eq 'ZulaHelper') {
        $r = New-Object MT2+RECT
        [MT2]::GetWindowRect($h, [ref]$r) | Out-Null
        if ($r.R - $r.L -gt 100) { $ovs += $h } else { $owner = $h }
    }
}
if (-not $ovs) { Write-Output 'HATA overlay penceresi yok'; exit 1 }
$ov = $ovs[0]

# ---------- 0) konsolu gizle + oyunu one al ----------
$c = [MT2]::GetConsoleWindow()
if ($c -ne [IntPtr]::Zero) { [MT2]::ShowWindow($c, 0) | Out-Null }
ForceFg $z.MainWindowHandle
ForceFg $z.MainWindowHandle
$fg0 = FgPid
Write-Output ('BILGI fg=' + $fg0 + ' beklenen=' + $z.Id + ' eslesme=' + ($fg0 -eq $z.Id))

# ---------- 1) stiller + sahip + hizalama (gorev cubugu / Alt+Tab kaniti) ----------
$ex = [MT2]::GetWindowLongPtr($ov, -20).ToInt64()
$st = [MT2]::GetWindowLongPtr($ov, -16).ToInt64()
$own = [MT2]::GetWindow($ov, 4)                 # GW_OWNER
$ownVis = $false
if ($own -ne [IntPtr]::Zero) { $ownVis = [MT2]::IsWindowVisible($own) }
Write-Output ('OK stil EX=0x{0:X8} TOOL={1} NOACT={2} LAYER={3} TOPMOST={4} APPWND={5} TRANSP={6} POPUP={7}' -f $ex,
    (($ex -band 0x20) -ne 0), (($ex -band 0x8000000) -ne 0), (($ex -band 0x80000) -ne 0),
    (($ex -band 0x8) -ne 0), (($ex -band 0x40000) -ne 0), (($ex -band 0x20) -ne 0),
    (($st -band 0x80000000) -ne 0))
Write-Output ('OK sahip sahipPencere={0} sahipGorunur={1} (sahip gizli + TOOL + APPWND yok -> gorev cubugu/Alt+Tab disi)' -f $own, $ownVis)
Write-Output ('OK sahip gizli={0} (0x0 sahip pencere)' -f (-not [MT2]::IsWindowVisible($owner)))

$gr = New-Object MT2+RECT; [MT2]::GetWindowRect($z.MainWindowHandle, [ref]$gr) | Out-Null
$or = New-Object MT2+RECT; [MT2]::GetWindowRect($ov, [ref]$or) | Out-Null
$align = ($gr.L -eq $or.L -and $gr.T -eq $or.T -and $gr.R -eq $or.R -and $gr.B -eq $or.B)
Write-Output ('{0} hizalama oyun={1},{2}-{3},{4} overlay={5},{6}-{7},{8}' -f $(if ($align) {'OK'} else {'HATA'}),
    $gr.L, $gr.T, $gr.R, $gr.B, $or.L, $or.T, $or.R, $or.B)

# ---------- 2) fps: menu KAPALI (10 sn bekle + 10 sn olcum) ----------
ForceFg $z.MainWindowHandle
$b = LastLine '\[fps\].*menu=0'
Write-Output ('BILGI fps menu kapali once: ' + $(if ($b) {$b} else {'(yok)'}))
$l = WaitNew '\[fps\].*menu=0' $b 14
if ($l) { Write-Output ('OK fps menu kapali: ' + $l) }
else    { Write-Output 'HATA fps menu=0 satiri 14 sn icinde gelmedi' }
$perf = LastLine '\[perf\]'
if ($perf) { Write-Output ('OK perf: ' + $perf) }

# ---------- 3) kamera: menu KAPALIYKEN fare hareketi girdiye gecmeli ----------
$b = LastLine '\[fps\].*menu=0'
$pvB = GetField $b 'pv'; $tvB = GetField $b 'tv'
MouseBurst 15 45 10
$l = WaitNew '\[fps\].*menu=0' $b 14
if ($l) {
    $pvA = GetField $l 'pv'; $tvA = GetField $l 'tv'
    if ($pvA -ne $pvB -or $tvA -ne $tvB) {
        Write-Output ('OK kamera HAREKETTI (girdi oyuna ulasti): pv ' + $pvB + '->' + $pvA + ' tv ' + $tvB + '->' + $tvA)
    } else {
        Write-Output ('HATA kamera HAREKETMEDI: pv=' + $pvA + ' tv=' + $tvA + ' (menu kamerasi sabit olabilir)')
    }
    Write-Output ('BILGI fps satiri: ' + $l)
} else {
    Write-Output 'HATA kamera testi icin yeni fps satiri gelmedi'
}

# ---------- 4) INSERT: menu ac ----------
$exB = $ex
[MT2]::KeyTap(0x2D)
Start-Sleep -Milliseconds 800
$m = LastLine '\[menu\] acildi'
if ($m) { Write-Output ('OK menu acildi: ' + $m) } else { Write-Output 'HATA [menu] acildi YOK' }
$ex2 = [MT2]::GetWindowLongPtr($ov, -20).ToInt64()
$tr2 = (($ex2 -band 0x20) -ne 0)
Write-Output ('{0} menu acikken TRANSP={1} (False beklenir)' -f $(if (-not $tr2) {'OK'} else {'HATA'}), $tr2)
$fg1 = FgPid
Write-Output ('{0} menu acikken fg={1} (oyun kalmali - NOACTIVATE)' -f $(if ($fg1 -eq $z.Id) {'OK'} else {'HATA'}), $fg1)

# ---------- 5) kamera: menu ACIKKEN donmemeli + imlec akmali ----------
$bF = LastLine '\[fps\].*menu=1'
$bI = LastLine '\[inp\]'
MouseBurst 15 45 10
$l = WaitNew '\[fps\].*menu=1' $bF 14
if ($l) {
    $pvA = GetField $l 'pv'; $tvA = GetField $l 'tv'
    $pvB = GetField $bF 'pv'; $tvB = GetField $bF 'tv'
    if (-not $bF) {
        Write-Output ('BILGI ilk menu=1 satiri: ' + $l)
    } elseif ($pvA -eq $pvB -and $tvA -eq $tvB) {
        Write-Output ('OK kamera DURDU (menu acik): pv=' + $pvA + ' tv=' + $tvA)
    } else {
        Write-Output ('HATA kamera OYNADI (menu acikken bile): pv ' + $pvB + '->' + $pvA + ' tv ' + $tvB + '->' + $tvA)
    }
} else {
    Write-Output 'HATA fps menu=1 satiri 14 sn icinde gelmedi'
}
$lI = WaitNew '\[inp\]' $bI 8
if ($lI) { Write-Output ('OK imleç akisi: ' + $lI) } else { Write-Output 'HATA [inp] satiri gelmedi' }

# ---------- 6) menuyu kapat ----------
[MT2]::KeyTap(0x2D)
Start-Sleep -Milliseconds 800
$m = LastLine '\[menu\] kapandi'
if ($m) { Write-Output ('OK menu kapandi: ' + $m) } else { Write-Output 'HATA [menu] kapandi YOK' }
$ex3 = [MT2]::GetWindowLongPtr($ov, -20).ToInt64()
$tr3 = (($ex3 -band 0x20) -ne 0)
Write-Output ('{0} menu kapaliyken TRANSP={1} (True beklenir)' -f $(if ($tr3) {'OK'} else {'HATA'}), $tr3)

# ---------- 7) simge durumu ----------
ForceFg $z.MainWindowHandle
[MT2]::ShowWindow($z.MainWindowHandle, 6) | Out-Null      # SW_MINIMIZE
Start-Sleep -Seconds 2
$v1 = [MT2]::IsWindowVisible($ov)
$ic1 = [MT2]::IsIconic($z.MainWindowHandle)
[MT2]::ShowWindow($z.MainWindowHandle, 9) | Out-Null      # SW_RESTORE
Start-Sleep -Seconds 1
ForceFg $z.MainWindowHandle
Start-Sleep -Seconds 1
$v2 = [MT2]::IsWindowVisible($ov)
Write-Output ('{0} simge: ikon={1} overlayGorunur={2} (False beklenir)' -f $(if (-not $v1) {'OK'} else {'HATA'}), $ic1, $v1)
Write-Output ('{0} geri alinca: fg={1} overlayGorunur={2} (True beklenir)' -f $(if ($v2) {'OK'} else {'HATA'}), (FgPid), $v2)

# ---------- ozet log ----------
Write-Output '--- son log satirlari ---'
Get-Content $LOG -Tail 14 | ForEach-Object { Write-Output ('  ' + $_) }
