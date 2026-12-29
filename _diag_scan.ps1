# _diag_scan.ps1 - 11 oyuncu tek kare alan taramasi: team/hp aday tespiti (salt okuma)
param([int]$TargetPid = 29904, [int]$Range = 0x400)

$src = @'
using System;
using System.Runtime.InteropServices;
using System.Text;
using System.Collections.Generic;
public static class DRV9 {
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
    int z = s.IndexOf('\0'); if (z >= 0) s = s.Substring(0, z);
    return s;
  }
  public static ulong Module(IntPtr h, uint pid, string name, out ulong size) {
    var gm = new GETMOD(); gm.Pid = pid; gm.Name = name;
    IntPtr p = Marshal.AllocHGlobal(256);
    try { Marshal.StructureToPtr(gm, p, false); uint r = 0;
      DeviceIoControl(h, Ctl(0x803), p, 256, p, 256, out r, IntPtr.Zero);
      var g = (GETMOD)Marshal.PtrToStructure(p, typeof(GETMOD)); size = g.Size; return g.Base;
    } finally { Marshal.FreeHGlobal(p); }
  }
  public static List<ulong> FindPlayers(IntPtr h, uint pid, ulong baseAddr, int maxNodes) {
    var res = new List<ulong>();
    var seen = new HashSet<uint>();
    uint cur = BitConverter.ToUInt32(Read(h, pid, baseAddr + 0x273E80, 4), 0);
    for (int i = 0; i < maxNodes && cur >= 0x10000; i++) {
      if (!seen.Add(cur)) break;
      byte[] eb = Read(h, pid, cur, 0x10);
      if (eb == null) break;
      uint nx = BitConverter.ToUInt32(eb, 4);
      uint mdl = BitConverter.ToUInt32(eb, 0x0C);
      string mn = Str(h, pid, mdl, 48);
      if (mn.Length > 0 && (mn.Contains("CHAR_") || mn.Contains("FPS_")) && mn.Contains("MESH")
          && !mn.Contains("ANIM") && !mn.Contains("SIL_") && !mn.Contains("_HED") && !mn.Contains("_HEAD") && !mn.Contains("_KOL"))
        res.Add(cur);
      cur = nx;
    }
    return res;
  }
}
'@
Add-Type -TypeDefinition $src -ErrorAction Stop

$h = [DRV9]::Open()
if ($h -eq [IntPtr](-1) -or $h -eq [IntPtr]::Zero) { "CIHAZ ACILAMADI"; exit 1 }
$sz = [uint64]0
$base = [DRV9]::Module($h, [uint32]$TargetPid, 'acknex.dll', [ref]$sz)
"base=0x$($base.ToString('X8'))"

$pl = [DRV9]::FindPlayers($h, [uint32]$TargetPid, $base, 4000)
"oyuncu sayisi = $($pl.Count)"
$dump = @()
foreach ($p in $pl) {
  $mn = [DRV9]::Str($h, [uint32]$TargetPid, [BitConverter]::ToUInt32([DRV9]::Read($h,[uint32]$TargetPid,$p,0x10),0x0C), 48)
  "  0x{0:X8}  {1}" -f $p, $mn
  $b = [DRV9]::Read($h, [uint32]$TargetPid, $p, [uint32]$Range)
  $dump += ,@($p, $b)
}

"=== alan taramasi (0x10..0x$($Range.ToString('X'))) ==="
for ($o = 0x10; $o -lt $Range; $o += 4) {
  $vals = @()
  $nullc = 0
  foreach ($d in $dump) {
    if ($d[1] -eq $null) { $nullc++; continue }
    $vals += [BitConverter]::ToUInt32($d[1], $o)
  }
  if ($vals.Count -lt 4) { continue }
  $u = @($vals | Select-Object -Unique)
  if ($u.Count -eq 2) {
    $mx = ($u | Measure-Object -Maximum).Maximum
    if ($mx -lt 0x10000) {
      "  0x{0:X3}: IKI-DEGER {1}  (team aday)" -f $o, ($u -join ' / ')
    }
  }
  if ($u.Count -ge 1 -and $u.Count -le 2 -and ($vals -contains 0xC800 -or $vals -contains 0xC8 -or $vals -contains 0x32000 -or $vals -contains 0x19000)) {
    "  0x{0:X3}: HP-ADAY uniq={1} : {2}" -f $o, $u.Count, (($u | Select-Object -First 6) -join ' ')
  }
}

"=== ornek oyuncu TAM dump (0x00..0x$($Range.ToString('X'))) ==="
if ($dump.Count -gt 0 -and $dump[0][1] -ne $null) {
  $b = $dump[0][1]
  for ($o = 0; $o -lt $Range; $o += 16) {
    "  +{0:X3}: {1:X8} {2:X8} {3:X8} {4:X8}" -f $o, [BitConverter]::ToUInt32($b,$o), [BitConverter]::ToUInt32($b,$o+4), [BitConverter]::ToUInt32($b,$o+8), [BitConverter]::ToUInt32($b,$o+12)
  }
}

[DRV9]::CloseHandle($h) | Out-Null
