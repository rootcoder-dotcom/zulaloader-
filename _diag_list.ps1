# _diag_list.ps1 - entity liste basi / arena / sinif histogrami (salt okuma)
param([int]$TargetPid = 29904)

$src = @'
using System;
using System.Runtime.InteropServices;
using System.Text;
public static class DRV2 {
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
      size = ((GETMOD)Marshal.PtrToStructure(p, typeof(GETMOD))).Size;
      return ((GETMOD)Marshal.PtrToStructure(p, typeof(GETMOD))).Base;
    } finally { Marshal.FreeHGlobal(p); }
  }
}
'@
Add-Type -TypeDefinition $src -ErrorAction Stop

$h = [DRV2]::Open()
if ($h -eq [IntPtr](-1) -or $h -eq [IntPtr]::Zero) { "CIHAZ ACILAMADI hata=" + [Runtime.InteropServices.Marshal]::GetLastWin32Error(); exit 1 }
$sz = [uint64]0
$base = [DRV2]::Module($h, [uint32]$TargetPid, 'acknex.dll', [ref]$sz)
"base=0x$($base.ToString('X8'))"

function DumpDwords($rva, $count) {
  $b = [DRV2]::Read($h, [uint32]$TargetPid, [uint64]($base + $rva), [uint32]($count * 4))
  if (-not $b) { "  0x{0:X6}: okunamadi" -f $rva; return }
  for ($i = 0; $i -lt $count; $i++) {
    "  +0x{0:X6} = 0x{1:X8}  ({2})" -f ($rva + $i * 4), ([BitConverter]::ToUInt32($b, $i * 4)), ([BitConverter]::ToInt32($b, $i * 4))
  }
}

"=== 0x273E80 civari (FirstEntity slot + arena) ==="
DumpDwords 0x273E80 8
"=== 0x265E60 civari ==="
DumpDwords 0x265E60 12

"=== 0x273E80 kararlilik (5 okuma) ==="
for ($i = 0; $i -lt 5; $i++) {
  $b = [DRV2]::Read($h, [uint32]$TargetPid, [uint64]($base + 0x273E80), 4)
  if ($b) { "  okuma[$i] = 0x{0:X8}" -f ([BitConverter]::ToUInt32($b,0)) }
}
$min = [DRV2]::Read($h, [uint32]$TargetPid, [uint64]($base + 0x273E84), 4)
$max = [DRV2]::Read($h, [uint32]$TargetPid, [uint64]($base + 0x273E88), 4)
if ($min -and $max) { "  arena min=0x{0:X8} max=0x{1:X8}" -f ([BitConverter]::ToUInt32($min,0)), ([BitConverter]::ToUInt32($max,0)) }

"=== ent_next thunk hedefi 0xB8A90 prolog (24 bayt) ==="
$b = [DRV2]::Read($h, [uint32]$TargetPid, [uint64]($base + 0xB8A90), 24)
if ($b) { "  " + (($b | ForEach-Object { $_.ToString('X2') }) -join ' ') }

"=== ilk dugumun ana listesi: sinif histogrami (ilk 128) ==="
$b0 = [DRV2]::Read($h, [uint32]$TargetPid, [uint64]($base + 0x273E80), 4)
$cur = [BitConverter]::ToUInt32($b0, 0)
$hist = @{}
$seen = @{}
$n = 0
while ($cur -ge 0x10000 -and $n -lt 128) {
  if ($seen.ContainsKey($cur)) { break }
  $seen[$cur] = $true
  $eb = [DRV2]::Read($h, [uint32]$TargetPid, [uint64]$cur, 8)
  if (-not $eb) { break }
  $cls = [BitConverter]::ToUInt32($eb, 0) -shr 24
  if ($hist.ContainsKey($cls)) { $hist[$cls]++ } else { $hist[$cls] = 1 }
  $cur = [BitConverter]::ToUInt32($eb, 4)
  $n++
}
"  okunan=$n"
$hist.GetEnumerator() | Sort-Object Name | ForEach-Object { "  cls 0x{0:X2} : {1}" -f [int]$_.Name, $_.Value }

[DRV2]::CloseHandle($h) | Out-Null
