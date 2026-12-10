# FAZ 5 cozunurluk testi: ChangeDisplaySettings -> overlay yeniden hizalanir + D3d Reset
# Sonunda ORIGINALE donulur (reboot'da da resetlenen gecici mod, CDS_YOK = 0).
$ErrorActionPreference = 'SilentlyContinue'
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class RT {
  [DllImport("user32.dll", CharSet=CharSet.Unicode)]
  public static extern bool EnumDisplaySettings(string dev, int mode, ref DEVMODE dm);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)]
  public static extern int ChangeDisplaySettings(ref DEVMODE dm, int flags);
  [DllImport("user32.dll")] public static extern IntPtr GetWindowLongPtr(IntPtr h, int i);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern void SwitchToThisWindow(IntPtr h, bool f);
  [DllImport("user32.dll")] public static extern int GetWindowThreadProcessId(IntPtr h, out int p);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr l);
  [DllImport("user32.dll")] public static extern bool AttachThreadInput(uint a, uint b, bool c);
  [DllImport("kernel32.dll")] public static extern uint GetCurrentThreadId();
  [StructLayout(LayoutKind.Sequential, CharSet=CharSet.Unicode)]
  public struct DEVMODE {
    [MarshalAs(UnmanagedType.ByValTStr, SizeConst=32)] public string dmDeviceName;
    public short dmSpecVersion, dmDriverVersion, dmSize, dmDriverExtra;
    public uint dmFields;
    public int dmPositionX, dmPositionY, dmDisplayOrientation, dmDisplayFixedOutput;
    public short dmColor, dmDuplex, dmYResolution, dmTTOption, dmCollate;
    [MarshalAs(UnmanagedType.ByValTStr, SizeConst=32)] public string dmFormName;
    public short dmLogPixels;
    public uint dmBitsPerPel, dmPelsWidth, dmPelsHeight, dmDisplayFlags, dmDisplayFrequency;
    public uint dmICMMethod, dmICMIntent, dmMediaType, dmDitherType, dmReserved1, dmReserved2;
    public uint dmPanningWidth, dmPanningHeight;
  }
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  public static System.Collections.Generic.List<IntPtr> list = new System.Collections.Generic.List<IntPtr>();
  public static bool CB(IntPtr h, IntPtr l) { list.Add(h); return true; }
}
"@

$LOG = 'C:\zula\overlay.log'
function LastLine([string]$pat) {
    $m = Select-String -Path $LOG -Pattern $pat | Select-Object -Last 1
    if ($m) { return $m.Line } else { return '' }
}
function GetRects() {
    $z = Get-Process zula | Select-Object -First 1
    $gr = New-Object RT+RECT
    [RT]::GetWindowRect($z.MainWindowHandle, [ref]$gr) | Out-Null
    [RT]::list.Clear()
    [RT]::EnumWindows([RT+EnumProc]{ param($h,$l) [RT]::CB($h,$l) }, [IntPtr]::Zero) | Out-Null
    $ov = [IntPtr]::Zero
    foreach ($h in [RT]::list) {
        $p = 0; [RT]::GetWindowThreadProcessId($h, [ref]$p) | Out-Null
        $pr = Get-Process -Id $p -ErrorAction SilentlyContinue
        if ($pr -and $pr.Name -eq 'ZulaHelper') {
            $r = New-Object RT+RECT; [RT]::GetWindowRect($h, [ref]$r) | Out-Null
            if ($r.R - $r.L -gt 100) { $ov = $h }
        }
    }
    $or = New-Object RT+RECT
    if ($ov -ne [IntPtr]::Zero) { [RT]::GetWindowRect($ov, [ref]$or) | Out-Null }
    return @($gr, $or, $ov)
}

$z = Get-Process zula -ErrorAction SilentlyContinue | Select-Object -First 1
if (-not $z) { Write-Output 'HATA oyun yok'; exit 1 }

# oyunu one al (overlay gorunur kalsin)
[RT]::SwitchToThisWindow($z.MainWindowHandle, $true)
Start-Sleep -Milliseconds 500

# mevcut modu kaydet
$cur = New-Object RT+DEVMODE
$cur.dmSize = [Runtime.InteropServices.Marshal]::SizeOf($cur)
if (-not [RT]::EnumDisplaySettings($null, -1, [ref]$cur)) {   # ENUM_CURRENT_SETTINGS = -1
    Write-Output 'HATA mevcut mod okunamadi'; exit 1
}
$w0 = $cur.dmPelsWidth; $h0 = $cur.dmPelsHeight; $f0 = $cur.dmDisplayFrequency
Write-Output ('BILGI mevcut: {0}x{1}@{2}hz' -f $w0, $h0, $f0)

# hedef: 1920x1080 (ayni frekans)
$t = New-Object RT+DEVMODE
$t.dmSize = $cur.dmSize
$t.dmPelsWidth = 1920
$t.dmPelsHeight = 1080
$t.dmDisplayFrequency = $f0
$t.dmBitsPerPel = $cur.dmBitsPerPel
$t.dmFields = 0x80000 -bor 0x100000 -bor 0x400000 -bor 0x800000   # WIDTH|HEIGHT|FREQUENCY|BITSPERPEL
if ($w0 -eq 1920 -and $h0 -eq 1080) {
    Write-Output 'BILGI zaten 1920x1080 - 2560x1440''ye cevrilip geri donulecek'
    $t.dmPelsWidth = 2560; $t.dmPelsHeight = 1440
}
$r = [RT]::ChangeDisplaySettings([ref]$t, 0)
Write-Output ('BILGI ChangeDisplaySettings -> {0} (0 = SUCCESSFUL)' -f $r)
Start-Sleep -Seconds 4

$rx = GetRects
$gr = $rx[0]; $or = $rx[1]
$align = ($gr.L -eq $or.L -and $gr.T -eq $or.T -and $gr.R -eq $or.R -and $gr.B -eq $or.B)
Write-Output ('{0} degisiklik sonrasi hizalama oyun={1},{2}-{3},{4} overlay={5},{6}-{7},{8}' -f `
    $(if ($align) {'OK'} else {'HATA'}), $gr.L, $gr.T, $gr.R, $gr.B, $or.L, $or.T, $or.R, $or.B)
$d3 = LastLine '\[d3d\]'
Write-Output ('BILGI son [d3d] satiri: ' + $d3)
$perf = LastLine '\[perf\]'
if ($perf) { Write-Output ('BILGI perf: ' + $perf) }

# ORIGINE DON
$r2 = [RT]::ChangeDisplaySettings([ref]$cur, 0)
Write-Output ('BILGI geri donus -> {0} (0 = SUCCESSFUL)' -f $r2)
Start-Sleep -Seconds 4

$rx2 = GetRects
$gr2 = $rx2[0]; $or2 = $rx2[1]
$align2 = ($gr2.L -eq $or2.L -and $gr2.T -eq $or2.T -and $gr2.R -eq $or2.R -and $gr2.B -eq $or2.B)
Write-Output ('{0} geri donus sonrasi hizalama oyun={1},{2}-{3},{4} overlay={5},{6}-{7},{8}' -f `
    $(if ($align2) {'OK'} else {'HATA'}), $gr2.L, $gr2.T, $gr2.R, $gr2.B, $or2.L, $or2.T, $or2.R, $or2.B)
$d3b = LastLine '\[d3d\]'
Write-Output ('BILGI geri donus [d3d]: ' + $d3b)

Write-Output '--- son log ---'
Get-Content $LOG -Tail 12 | ForEach-Object { Write-Output ('  ' + $_) }
