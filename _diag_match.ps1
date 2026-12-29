# _diag_match.ps1 - tam halka tarama + oyuncu adaylari + alan dumpu (salt okuma)
param([int]$TargetPid = 29904, [int]$Dump = 1)

$src = @'
using System;
using System.Runtime.InteropServices;
using System.Text;
public static class DRV7 {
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

$h = [DRV7]::Open()
if ($h -eq [IntPtr](-1) -or $h -eq [IntPtr]::Zero) { "CIHAZ ACILAMADI"; exit 1 }
$sz = [uint64]0
$base = [DRV7]::Module($h, [uint32]$TargetPid, 'acknex.dll', [ref]$sz)
"base=0x$($base.ToString('X8')) size=0x$($sz.ToString('X8'))"

function R32($addr) { $b = [DRV7]::Read($h, [uint32]$TargetPid, [uint64]$addr, 4); if ($b) { [BitConverter]::ToUInt32($b,0) } else { 0 } }

$head = $base + 0x273E80
$cur = R32 $head
$seen = New-Object 'System.Collections.Generic.HashSet[uint32]'
$hist = @{}
$names = @{}
$players = New-Object System.Collections.ArrayList
$n = 0
for ($i = 0; $i -lt 4000 -and $cur -ge 0x10000; $i++) {
  if (-not $seen.Add($cur)) { break }
  $eb = [DRV7]::Read($h, [uint32]$TargetPid, [uint64]$cur, 0x90)
  if (-not $eb) { break }
  $hdr = [BitConverter]::ToUInt32($eb, 0x00)
  $nx  = [BitConverter]::ToUInt32($eb, 0x04)
  $mdl = [BitConverter]::ToUInt32($eb, 0x0C)
  $c = ($hdr -shr 24) -band 0xFF
  if ($hist.ContainsKey($c)) { $hist[$c]++ } else { $hist[$c] = 1 }
  $mn = [DRV7]::Str($h, [uint32]$TargetPid, $mdl, 48)
  if ($mn) {
    if ($names.ContainsKey($mn)) { $names[$mn]++ } else { $names[$mn] = 1 }
    if (($mn -match 'CHAR_|FPS_') -and ($mn -match 'MESH') -and ($mn -notmatch 'ANIM') -and ($mn -notmatch 'SIL_') -and ($mn -notmatch '_HED|_HEAD|_KOL')) {
      [void]$players.Add([pscustomobject]@{ ptr=$cur; mdl=$mn })
    }
  }
  $cur = $nx
  $n++
}
"toplam dugum=$n"
"sinif histogrami:"
$hist.GetEnumerator() | Sort-Object {[int]$_.Name} | ForEach-Object { "  cls 0x{0:X2} : {1}" -f [int]$_.Name, $_.Value }
"--- benzersiz model adlari (adet) ---"
$names.GetEnumerator() | Sort-Object Value -Descending | Select-Object -First 40 | ForEach-Object { "  {0,5}  {1}" -f $_.Value, $_.Name }
"--- oyuncu adaylari (CHAR_/FPS_ + MESH) ---"
if ($players.Count -eq 0) { "  YOK" }
foreach ($p in $players) { "  ptr=0x{0:X8}  {1}" -f $p.ptr, $p.mdl }

if ($Dump -and $players.Count -gt 0) {
  "--- aday dumpu (+0x00..+0x8C) ---"
  foreach ($p in ($players | Select-Object -First 12)) {
    $b = [DRV7]::Read($h, [uint32]$TargetPid, [uint64]$p.ptr, 0x90)
    "  ptr=0x{0:X8} {1}" -f $p.ptr, $p.mdl
    for ($o = 0; $o -lt 0x90; $o += 16) {
      "    +{0:X2}: {1:X8} {2:X8} {3:X8} {4:X8}" -f $o, [BitConverter]::ToUInt32($b,$o), [BitConverter]::ToUInt32($b,$o+4), [BitConverter]::ToUInt32($b,$o+8), [BitConverter]::ToUInt32($b,$o+12)
    }
  }
}

[DRV7]::CloseHandle($h) | Out-Null
