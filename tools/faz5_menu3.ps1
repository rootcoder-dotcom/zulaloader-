# FAZ 5 menu testi v3
# v2 farklari: ForceFg uc katmanli (SwitchToThisWindow + ALT trick +
# AttachThreadInput), INSERT 150ms basili tutulur, simge icin once
# ShowWindow sonra WM_SYSCOMMAND SC_MINIMIZE, her adimda fg dogrulanir.
$ErrorActionPreference = 'SilentlyContinue'
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class MT3 {
  [DllImport("user32.dll")] public static extern IntPtr GetWindowLongPtr(IntPtr h, int i);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern void SwitchToThisWindow(IntPtr h, bool f);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int c);
  [DllImport("user32.dll")] public static extern IntPtr SendMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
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
  public static void MouseD(int dx, int dy) { mouse_event(0x0001, dx, dy, 0, UIntPtr.Zero); }
}
"@

$LOG = 'C:\zula\overlay.log'

function FgInfo() {
    $h = [MT3]::GetForegroundWindow(); $p = 0
    [MT3]::GetWindowThreadProcessId($h, [ref]$p) | Out-Null
    $n = '?'
    if ($p) { $pr = Get-Process -Id $p -ErrorAction SilentlyContinue; if ($pr) { $n = $pr.Name } }
    return ('{0}({1})' -f $p, $n)
}
function FgPid() {
    $h = [MT3]::GetForegroundWindow(); $p = 0
    [MT3]::GetWindowThreadProcessId($h, [ref]$p) | Out-Null
    return $p
}
function ForceFg([IntPtr]$h) {
    for ($i = 0; $i -lt 3; $i++) {
        if ((FgPid) -eq $script:GamePid) { return $true }
        [MT3]::SwitchToThisWindow($h, $true)
        Start-Sleep -Milliseconds 300
        if ((FgPid) -eq $script:GamePid) { return $true }
        [MT3]::keybd_event(0x12, 0, 0, [UIntPtr]::Zero)      # ALT asagi
        [MT3]::SetForegroundWindow($h) | Out-Null
        [MT3]::keybd_event(0x12, 0, 2, [UIntPtr]::Zero)      # ALT yukari
        Start-Sleep -Milliseconds 300
        if ((FgPid) -eq $script:GamePid) { return $true }
        $p = 0
        $fg = [MT3]::GetForegroundWindow()
        $t1 = [MT3]::GetWindowThreadProcessId($fg, [ref]$p)
        $t2 = [MT3]::GetCurrentThreadId()
        [MT3]::AttachThreadInput($t2, $t1, $true) | Out-Null
        [MT3]::SetForegroundWindow($h) | Out-Null
        [MT3]::AttachThreadInput($t2, $t1, $false) | Out-Null
        Start-Sleep -Milliseconds 300
    }
    return ((FgPid) -eq $script:GamePid)
}
function EnsureFg() {
    $ok = ((FgPid) -eq $script:GamePid)
    if (-not $ok) { $ok = ForceFg $script:GameHwnd }
    return $ok
}
function KeyHold([byte]$vk, [int]$ms) {
    [MT3]::keybd_event($vk, 0, 0, [UIntPtr]::Zero)
    Start-Sleep -Milliseconds $ms
    [MT3]::keybd_event($vk, 0, 2, [UIntPtr]::Zero)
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
        [MT3]::MouseD($dx, $dy)
        Start-Sleep -Milliseconds 80
    }
}

# ---------- pencere bul ----------
$z = Get-Process zula -ErrorAction SilentlyContinue | Select-Object -First 1
if (-not $z) { Write-Output 'HATA oyun processi yok'; exit 1 }
$script:GamePid = $z.Id
$script:GameHwnd = $z.MainWindowHandle

[MT3]::list.Clear()
[MT3]::EnumWindows([MT3+EnumProc]{ param($h,$l) [MT3]::CB($h,$l) }, [IntPtr]::Zero) | Out-Null
$ovs = @(); $owner = $null
foreach ($h in [MT3]::list) {
    $p = 0; [MT3]::GetWindowThreadProcessId($h, [ref]$p) | Out-Null
    $pr = Get-Process -Id $p -ErrorAction SilentlyContinue
    if ($pr -and $pr.Name -eq 'ZulaHelper') {
        $r = New-Object MT3+RECT
        [MT3]::GetWindowRect($h, [ref]$r) | Out-Null
        if ($r.R - $r.L -gt 100) { $ovs += $h } else { $owner = $h }
    }
}
if (-not $ovs) { Write-Output 'HATA overlay penceresi yok'; exit 1 }
$ov = $ovs[0]

# ---------- 0) konsolu gizle + oyunu one al ----------
$c = [MT3]::GetConsoleWindow()
if ($c -ne [IntPtr]::Zero) { [MT3]::ShowWindow($c, 0) | Out-Null }
$okFg = ForceFg $script:GameHwnd
Write-Output ('BILGI fg=' + (FgInfo) + ' beklenen=' + $script:GamePid + ' forceFg=' + $okFg)

# ---------- 1) stiller + sahip + hizalama ----------
$ex = [MT3]::GetWindowLongPtr($ov, -20).ToInt64()
$st = [MT3]::GetWindowLongPtr($ov, -16).ToInt64()
$own = [MT3]::GetWindow($ov, 4)
$ownVis = $false
if ($own -ne [IntPtr]::Zero) { $ownVis = [MT3]::IsWindowVisible($own) }
Write-Output ('OK stil EX=0x{0:X8} TOOL={1} NOACT={2} LAYER={3} TOPMOST={4} APPWND={5} TRANSP={6} POPUP={7}' -f $ex,
    (($ex -band 0x20) -ne 0), (($ex -band 0x8000000) -ne 0), (($ex -band 0x80000) -ne 0),
    (($ex -band 0x8) -ne 0), (($ex -band 0x40000) -ne 0), (($ex -band 0x20) -ne 0),
    (($st -band 0x80000000) -ne 0))
Write-Output ('OK sahip sahipPencere={0} sahipGorunur={1} (TOOL + APPWND yok + sahip gizli -> gorev cubugu/Alt+Tab disi)' -f $own, $ownVis)

$gr = New-Object MT3+RECT; [MT3]::GetWindowRect($script:GameHwnd, [ref]$gr) | Out-Null
$or = New-Object MT3+RECT; [MT3]::GetWindowRect($ov, [ref]$or) | Out-Null
$align = ($gr.L -eq $or.L -and $gr.T -eq $or.T -and $gr.R -eq $or.R -and $gr.B -eq $or.B)
Write-Output ('{0} hizalama oyun={1},{2}-{3},{4} overlay={5},{6}-{7},{8}' -f $(if ($align) {'OK'} else {'HATA'}),
    $gr.L, $gr.T, $gr.R, $gr.B, $or.L, $or.T, $or.R, $or.B)

# ---------- 2) fps: menu KAPALI (10 sn bekle + 10 sn olcum) ----------
[void](EnsureFg)
$b = LastLine '\[fps\].*menu=0'
Write-Output ('BILGI fg=' + (FgInfo))
$l = WaitNew '\[fps\].*menu=0' $b 14
if ($l) { Write-Output ('OK fps menu kapali: ' + $l) }
else    { Write-Output ('HATA fps menu=0 satiri gelmedi, fg=' + (FgInfo)) }
$perf = LastLine '\[perf\]'
if ($perf) { Write-Output ('OK perf: ' + $perf) }

# ---------- 3) kamera: menu KAPALIYKEN fare hareketi ----------
[void](EnsureFg)
$b = LastLine '\[fps\].*menu=0'
$pvB = GetField $b 'pv'; $tvB = GetField $b 'tv'
MouseBurst 15 45 10
$l = WaitNew '\[fps\].*menu=0' $b 14
if ($l) {
    $pvA = GetField $l 'pv'; $tvA = GetField $l 'tv'
    if ($pvA -ne $pvB -or $tvA -ne $tvB) {
        Write-Output ('OK kamera HAREKETTI (girdi oyuna ulasti): pv ' + $pvB + '->' + $pvA + ' tv ' + $tvB + '->' + $tvA)
    } else {
        Write-Output ('HATA kamera HAREKETMEDI: pv=' + $pvA + ' tv=' + $tvA)
    }
} else {
    Write-Output ('HATA kamera testi: yeni fps satiri gelmedi, fg=' + (FgInfo))
}

# ---------- 4) INSERT: menu ac (150ms basili tut) ----------
[void](EnsureFg)
KeyHold 0x2D 150
Start-Sleep -Milliseconds 700
$m = LastLine '\[menu\] acildi'
if ($m) { Write-Output ('OK menu acildi: ' + $m) } else { Write-Output ('HATA [menu] acildi YOK, fg=' + (FgInfo)) }
$ex2 = [MT3]::GetWindowLongPtr($ov, -20).ToInt64()
$tr2 = (($ex2 -band 0x20) -ne 0)
Write-Output ('{0} menu acikken TRANSP={1} (False beklenir)' -f $(if (-not $tr2) {'OK'} else {'HATA'}), $tr2)
Write-Output ('{0} menu acikken fg={1} (oyun kalmali - NOACTIVATE)' -f $(if ((FgPid) -eq $script:GamePid) {'OK'} else {'HATA'}), (FgInfo))

# ---------- 5) kamera: menu ACIKKEN + imlec ----------
$bF = LastLine '\[fps\].*menu=1'
$bI = LastLine '\[inp\]'
MouseBurst 15 45 10
$l = WaitNew '\[fps\].*menu=1' $bF 14
if ($l) {
    $pvA = GetField $l 'pv'; $tvA = GetField $l 'tv'
    if (-not $bF) {
        Write-Output ('BILGI ilk menu=1 satiri: ' + $l)
    } else {
        $pvB = GetField $bF 'pv'; $tvB = GetField $bF 'tv'
        if ($pvA -eq $pvB -and $tvA -eq $tvB) {
            Write-Output ('OK kamera DURDU (menu acik): pv=' + $pvA + ' tv=' + $tvA)
        } else {
            Write-Output ('UYARI kamera DEGISTI (menu acik - animasyon olabilir): pv ' + $pvB + '->' + $pvA + ' tv ' + $tvB + '->' + $tvA)
        }
    }
} else {
    Write-Output ('HATA fps menu=1 satiri gelmedi, fg=' + (FgInfo))
}
$lI = WaitNew '\[inp\]' $bI 8
if ($lI) { Write-Output ('OK imlec akisi: ' + $lI) } else { Write-Output 'HATA [inp] satiri gelmedi' }

# ---------- 6) menuyu kapat ----------
KeyHold 0x2D 150
Start-Sleep -Milliseconds 700
$m = LastLine '\[menu\] kapandi'
if ($m) { Write-Output ('OK menu kapandi: ' + $m) } else { Write-Output 'HATA [menu] kapandi YOK' }
$ex3 = [MT3]::GetWindowLongPtr($ov, -20).ToInt64()
$tr3 = (($ex3 -band 0x20) -ne 0)
Write-Output ('{0} menu kapaliyken TRANSP={1} (True beklenir)' -f $(if ($tr3) {'OK'} else {'HATA'}), $tr3)

# ---------- 7) simge durumu ----------
[void](EnsureFg)
[MT3]::ShowWindow($script:GameHwnd, 6) | Out-Null            # SW_MINIMIZE
Start-Sleep -Seconds 2
$ic1 = [MT3]::IsIconic($script:GameHwnd)
if (-not $ic1) {
    [MT3]::SendMessage($script:GameHwnd, 0x0112, [IntPtr]0xF020, [IntPtr]::Zero) | Out-Null   # SC_MINIMIZE
    Start-Sleep -Seconds 2
    $ic1 = [MT3]::IsIconic($script:GameHwnd)
}
$v1 = [MT3]::IsWindowVisible($ov)
Write-Output ('{0} simge: ikonDurumu={1} overlayGorunur={2} (ikon=True iken overlay False beklenir)' -f `
    $(if ($ic1 -and -not $v1) {'OK'} else {'HATA'}), $ic1, $v1)
[MT3]::ShowWindow($script:GameHwnd, 9) | Out-Null             # SW_RESTORE
Start-Sleep -Seconds 1
[void](ForceFg $script:GameHwnd)
Start-Sleep -Seconds 1
$v2 = [MT3]::IsWindowVisible($ov)
Write-Output ('{0} geri alinca: fg={1} overlayGorunur={2} (True beklenir)' -f `
    $(if ($v2) {'OK'} else {'HATA'}), (FgInfo), $v2)

# ---------- ozet log ----------
Write-Output '--- son log satirlari ---'
Get-Content $LOG -Tail 16 | ForEach-Object { Write-Output ('  ' + $_) }
