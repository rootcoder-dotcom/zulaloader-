# _diag_measure.ps1 - oyuncu alan olcumu: team/hp/pos aday tespiti (salt okuma)
param([int]$TargetPid = 29904, [int]$Frames = 3, [int]$DelayMs = 500)

$src = @'
using System;
using System.Runtime.InteropServices;
using System.Text;
public static class DRV8 {
  [DllImport("kernel32.dll", CharSet=CharSet.Ansi, SetLastError=true)]
  public static extern IntPtr CreateFileA(string name, uint access, uint share, IntPtr sec, uint disp, uint flags, IntPtr tmpl);
  [DllImport("kernel32.dll", SetLastError=true)]
  public static extern bool DeviceIoControl(IntPtr h, uint ioctl, IntPtr inBuf, uint inLen, IntPtr outBuf, uint outLen, out uint bytes, IntPtr overlapped);
  [DllImport("kernel32.dll")] public static extern bool CloseHandle(IntPtr h);
  public static uint Ctl(uint fn) { return (0x22u << 16) | (fn << 2); }
  [StructLayout(LayoutKind.Sequential, Pack=8, CharSet=CharSet.Unicode)]
  public struct GETMOD { public uint Pid, Pad; [MarshalAs(UnmanagedType.ByValTStr, SizeConst=64)] public string Name; public ulong Base, Size; }
  public static IntPtr Open() { return CreateFileA("\\\\.\\GLOBALROOT\\Device\\zuladrv2", 3221225472u, 0, IntPtr.Zero, 3, 0, IntPtr.Zero); }
  public static byte[] Read(IntPtr h, uint pid, ulong addr, uint size) {
    int n = Math.Max(512, (int)size + 24);
    IntPtr buf = Marshal.AllocHGlobal(n);
    try {
      Marshal.Copy(new byte[n], 0, buf, n);
      Marshal.WriteInt32(buf, 0, unchecked((int)pid));
      Marshal.WriteInt64(buf, 8, unchecked((long)addr));
      Marshal.WriteInt64(buf, 16, unchecked((long)size));
      uint ret = 0;
      bool ok = DeviceIoControl(h, Ctl(0x801), buf, (uint)n, buf, (uint)n, out ret, IntPtr.Zero);
      if (!ok) return null;
      byte[] r = new byte[size];
      Marshal.Copy(IntPtr.Add(buf, 24), r, 0, (int)size);
      return r;
    } finally { Marshal.FreeHGlobal(buf); }
  }
  public static string Str(IntPtr h, uint pid, uint p, int max) {
    if (p < 0x10000) return "";
    byte[] b = Read(h, pid, p, (uint)max);
    if (b == null) return "";
    string s = Encoding.ASCII.GetString(b);
    int z = s.IndexOf('\0');
    if (z >= 0) s = s.Substring(0, z);
    return s;
  }
  public static ulong Module(IntPtr h, uint pid, string name, out ulong size) {
    var gm = new GETMOD(); gm.Pid = pid; gm.Name = name;
    IntPtr p = Marshal.AllocHGlobal(256);
    try {
      Marshal.StructureToPtr(gm, p, false);
      uint ret = 0;
      DeviceIoControl(h, Ctl(0x803), p, 256, p, 256, out ret, IntPtr.Zero);
      var g = (GETMOD)Marshal.PtrToStructure(p, typeof(GETMOD));
      size = g.Size; return g.Base;
    } finally { Marshal.FreeHGlobal(p); }
  }
}
'@
Add-Type -TypeDefinition $src -ErrorAction Stop

$h = [DRV8]::Open()
if ($h -eq [IntPtr](-1) -or $h -eq [IntPtr]::Zero) { "CIHAZ ACILAMADI"; exit 1 }
$sz = [uint64]0
$base = [DRV8]::Module($h, [uint32]$TargetPid, 'acknex.dll', [ref]$sz)
"base=0x$($base.ToString('X8'))"

function R32($addr) { $b = [DRV8]::Read($h, [uint32]$TargetPid, [uint64]$addr, 4); if ($b) { [BitConverter]::ToUInt32($b,0) } else { 0 } }

# oyuncu adaylarini bul
$head = $base + 0x273E80
$cur = R32 $head
$seen = New-Object 'System.Collections.Generic.HashSet[uint32]'
$players = New-Object System.Collections.ArrayList
for ($i = 0; $i -lt 4000 -and $cur -ge 0x10000; $i++) {
  if (-not $seen.Add($cur)) { break }
  $eb = [DRV8]::Read($h, [uint32]$TargetPid, [uint64]$cur, 0x10)
  if (-not $eb) { break }
  $nx  = [BitConverter]::ToUInt32($eb, 0x04)
  $mdl = [BitConverter]::ToUInt32($eb, 0x0C)
  $mn = [DRV8]::Str($h, [uint32]$TargetPid, $mdl, 48)
  if ($mn -and ($mn -match 'CHAR_|FPS_') -and ($mn -match 'MESH') -and ($mn -notmatch 'ANIM') -and ($mn -notmatch 'SIL_') -and ($mn -notmatch '_HED|_HEAD|_KOL')) {
    [void]$players.Add([pscustomobject]@{ ptr=$cur; mdl=$mn })
  }
  $cur = $nx
}
"oyuncu sayisi = $($players.Count)"
$players | ForEach-Object { "  ptr=0x{0:X8}  {1}" -f $_.ptr, $_.mdl }

# kare kare dump
$len = 0x100
$frames = @()
for ($f = 0; $f -lt $Frames; $f++) {
  $fr = @{}
  foreach ($p in $players) {
    $b = [DRV8]::Read($h, [uint32]$TargetPid, [uint64]$p.ptr, $len)
    $fr[$p.ptr] = $b
  }
  $frames += ,$fr
  if ($f -lt $Frames-1) { Start-Sleep -Milliseconds $DelayMs }
}

"=== ALAN ANALIZI (offset bazli, 4 bayt) ==="
"Not: 200hp = 0xC8 ; 200hp*256 = 0xC800 ; 200hp*1024 = 0x32000"
$report = New-Object System.Collections.ArrayList
for ($o = 0; $o -lt $len; $o += 4) {
  if ($o -lt 0x10) { continue }   # hdr/next/model atla
  $vals = @()
  foreach ($p in $players) { $vals += [BitConverter]::ToUInt32($frames[0][$p.ptr], $o) }
  $uniq = $vals | Select-Object -Unique
  # kare-ici degisim (hareket/animasyon -> pos aday)
  $moved = $false
  for ($f = 1; $f -lt $Frames; $f++) {
    foreach ($p in $players) {
      if ([BitConverter]::ToUInt32($frames[$f][$p.ptr], $o) -ne [BitConverter]::ToUInt32($frames[0][$p.ptr], $o)) { $moved = $true; break }
    }
    if ($moved) { break }
  }
  $note = ''
  if ($vals -contains 0xC8) { $note += ' HIT=0xC8' }
  if ($vals -contains 0xC800) { $note += ' HIT=0xC800' }
  if ($vals -contains 0x32000) { $note += ' HIT=0x32000' }
  # tam 2 farkli deger -> takim adayi
  $tag = ''
  if ($uniq.Count -eq 2) { $tag = ' IKI-DEGER(team?)' }
  elseif ($uniq.Count -eq 1) { $tag = ' SABIT' }
  $mv = if ($moved) { ' HAREKETLI' } else { ' sabit-kare' }
  [void]$report.Add(("+{0:X3} ({1,10})  uniq={2}  [{3}]" -f $o, ($vals[0..([Math]::Min(3,$vals.Count-1))] -join ','), $uniq.Count, (($uniq | Select-Object -First 6) -join ' ')) + $note + $tag + $mv)
}
$report | ForEach-Object { $_ }

[DRV8]::CloseHandle($h) | Out-Null
