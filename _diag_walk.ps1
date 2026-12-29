# _diag_walk.ps1 - ent_next body + entity ring gezinme (salt okuma, model adi ile)
param([int]$TargetPid = 29904)

$src = @'
using System;
using System.Runtime.InteropServices;
using System.Text;
public static class DRV4 {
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
  public static string Str(IntPtr h, uint pid, uint p) {
    if (p < 0x10000) return "";
    byte[] b = Read(h, pid, p, 48);
    if (b == null) return "";
    string s = Encoding.ASCII.GetString(b);
    int z = s.IndexOf('\0');
    return (z >= 0) ? s.Substring(0, z) : s;
  }
}
'@
Add-Type -TypeDefinition $src -ErrorAction Stop

$h = [DRV4]::Open()
if ($h -eq [IntPtr](-1) -or $h -eq [IntPtr]::Zero) { "CIHAZ ACILAMADI hata=" + [Runtime.InteropServices.Marshal]::GetLastWin32Error(); exit 1 }
$sz = [uint64]0
$base = [DRV4]::Module($h, [uint32]$TargetPid, 'acknex.dll', [ref]$sz)
"base=0x$($base.ToString('X8'))"

function Hex($b) { if (-not $b) { return "<null>" }; ($b | ForEach-Object { $_.ToString('X2') }) -join ' ' }

"=== ent_next body @ RVA 0x108A90 (48 bayt) ==="
$b = [DRV4]::Read($h, [uint32]$TargetPid, [uint64]($base + 0x108A90), 48)
"  " + (Hex $b)

"=== arena min/max (0x273E84/88) ==="
$min = [DRV4]::Read($h, [uint32]$TargetPid, [uint64]($base + 0x273E84), 4)
$max = [DRV4]::Read($h, [uint32]$TargetPid, [uint64]($base + 0x273E88), 4)
$amin = if ($min) { [BitConverter]::ToUInt32($min,0) } else { 0 }
$amax = if ($max) { [BitConverter]::ToUInt32($max,0) } else { 0 }
"  min=0x{0:X8} max=0x{1:X8}" -f $amin, $amax

"=== 0x273E80 ring gezinme (+0x04, arena sinirli) ==="
$b0 = [DRV4]::Read($h, [uint32]$TargetPid, [uint64]($base + 0x273E80), 4)
$cur = [BitConverter]::ToUInt32($b0, 0)
$seen = @{}
$n = 0; $ok = 0; $other = 0; $outOfArena = 0
while ($cur -ge 0x10000 -and $n -lt 512) {
  if ($seen.ContainsKey($cur)) { "  dongu (tekrar) n=$n"; break }
  $seen[$cur] = $true
  if ($amin -gt 0 -and ($cur -lt $amin -or $cur -ge $amax)) { $outOfArena++; "  arena DISI ptr=0x{0:X8} n={1}" -f $cur, $n; break }
  $eb = [DRV4]::Read($h, [uint32]$TargetPid, [uint64]$cur, 0x40)
  if (-not $eb) { "  okuma yok n=$n"; break }
  $hdr = [BitConverter]::ToUInt32($eb, 0)
  $cls = $hdr -shr 24
  $model = [BitConverter]::ToUInt32($eb, 0x0C)
  $flags = [BitConverter]::ToUInt32($eb, 0x34)
  $nx = [BitConverter]::ToUInt32($eb, 0x04)
  if ($cls -eq 4 -or $cls -eq 5) { $ok++ } else { $other++ }
  if ($n -lt 40) {
    $mn = [DRV4]::Str($h, [uint32]$TargetPid, $model)
    "  [{0,3}] ptr=0x{1:X8} cls=0x{2:X2} model=0x{3:X8} fl=0x{4:X8} nx=0x{5:X8} {6}" -f $n, $cur, $cls, $model, $flags, $nx, $mn
  }
  $cur = $nx
  $n++
}
"  toplam=$n cls04/05=$ok diger=$other arenaDisi=$outOfArena"

[DRV4]::CloseHandle($h) | Out-Null
