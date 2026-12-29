# _diag_rva_base.ps1 - FAZ 0.7 RVA tabani dogrulama (salt okuma, dis surec)
# Driver IOCTL 0x801 (read) + 0x803 (get module). Bellege YAZMA yok.
param([int]$TargetPid = 29904)

$src = @'
using System;
using System.Runtime.InteropServices;
using System.Text;
public static class DRV {
  [DllImport("kernel32.dll", CharSet=CharSet.Ansi, SetLastError=true)]
  public static extern IntPtr CreateFileA(string name, uint access, uint share, IntPtr sec, uint disp, uint flags, IntPtr tmpl);
  [DllImport("kernel32.dll", SetLastError=true)]
  public static extern bool DeviceIoControl(IntPtr h, uint ioctl, IntPtr inBuf, uint inLen, IntPtr outBuf, uint outLen, out uint bytes, IntPtr overlapped);
  [DllImport("kernel32.dll")] public static extern bool CloseHandle(IntPtr h);
  public static uint Ctl(uint fn) { return (0x22u << 16) | (fn << 2); }
  [StructLayout(LayoutKind.Sequential, Pack=8, CharSet=CharSet.Unicode)]
  public struct GETMOD { public uint Pid, Pad; [MarshalAs(UnmanagedType.ByValTStr, SizeConst=64)] public string Name; public ulong Base, Size; }
  public static IntPtr Open() {
    return CreateFileA("\\\\.\\GLOBALROOT\\Device\\zuladrv2", 3221225472u, 0, IntPtr.Zero, 3, 0, IntPtr.Zero);
  }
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
    var gm = new GETMOD(); gm.Pid = pid; gm.Name = name; gm.Base = 0; gm.Size = 0;
    IntPtr p = Marshal.AllocHGlobal(256);
    try {
      Marshal.StructureToPtr(gm, p, false);
      uint ret = 0;
      DeviceIoControl(h, Ctl(0x803), p, 256, p, 256, out ret, IntPtr.Zero);
      var g2 = (GETMOD)Marshal.PtrToStructure(p, typeof(GETMOD));
      size = g2.Size;
      return g2.Base;
    } finally { Marshal.FreeHGlobal(p); }
  }
}
'@
Add-Type -TypeDefinition $src -ErrorAction Stop

function HexStr($b) { if (-not $b) { return "<null>" }; ($b | ForEach-Object { $_.ToString("X2") }) -join ' ' }

$h = [DRV]::Open()
if ($h -eq [IntPtr](-1) -or $h -eq [IntPtr]::Zero) {
  "CIHAZ ACILAMADI hata=" + [Runtime.InteropServices.Marshal]::GetLastWin32Error()
  exit 1
}

$sz = [uint64]0
$base = [DRV]::Module($h, [uint32]$TargetPid, 'acknex.dll', [ref]$sz)
"pid=$TargetPid acknex base=0x$($base.ToString('X8')) size=0x$($sz.ToString('X'))"
if ($base -lt 0x10000) { "acknex.dll bulunamadi (oyun daha tam yuklenmedi mi?)"; [DRV]::CloseHandle($h) | Out-Null; exit 1 }

"=== 0.7a ent_next prolog adaylari (16 bayt) ==="
foreach ($rva in 0xAE230, 0xE5E0, 0x695B0, 0xAE6C0, 0xAF3C0, 0xAF430, 0xAA750, 0xAA7D0, 0xAEB00, 0xACB60, 0xAA6B0) {
  $b = [DRV]::Read($h, [uint32]$TargetPid, [uint64]($base + $rva), 16)
  "rva 0x{0:X6}: {1}" -f $rva, (HexStr $b)
}

"=== 0.7b liste basi slotlari ==="
foreach ($rva in 0x273E80, 0x265E6C) {
  $b = [DRV]::Read($h, [uint32]$TargetPid, [uint64]($base + $rva), 4)
  if ($b) { "slot 0x{0:X6} = 0x{1:X8}" -f $rva, ([BitConverter]::ToUInt32($b,0)) } else { "slot 0x{0:X6} okunamadi" -f $rva }
}

"=== 0.7c liste yurume testi (sinif 0x04/0x05, +0x04 ilerleme) ==="
function WalkList($slotRva) {
  $b = [DRV]::Read($h, [uint32]$TargetPid, [uint64]($base + $slotRva), 4)
  if (-not $b) { "  slot 0x{0:X6}: okunamadi" -f $slotRva; return }
  $cur = [BitConverter]::ToUInt32($b, 0)
  "  slot 0x{0:X6} head=0x{1:X8}" -f $slotRva, $cur
  $seen = @{}
  $n = 0; $ok = 0; $other = 0
  while ($cur -ge 0x10000 -and $n -lt 2000) {
    if ($seen.ContainsKey($cur)) { "    dongu (tekrar) n=$n"; break }
    $seen[$cur] = $true
    $eb = [DRV]::Read($h, [uint32]$TargetPid, [uint64]$cur, 8)
    if (-not $eb) { "    okuma yok n=$n"; break }
    $hdr = [BitConverter]::ToUInt32($eb, 0)
    $cls = $hdr -shr 24
    if ($cls -eq 4 -or $cls -eq 5) { $ok++ } else { $other++ }
    if ($n -lt 8) { "    [{0}] ptr=0x{1:X8} hdr=0x{2:X8} cls=0x{3:X} next=0x{4:X8}" -f $n, $cur, $hdr, $cls, ([BitConverter]::ToUInt32($eb,4)) }
    $cur = [BitConverter]::ToUInt32($eb, 4)
    $n++
  }
  "    toplam=$n cls04/05=$ok diger=$other"
}
WalkList 0x273E80
WalkList 0x265E6C

[DRV]::CloseHandle($h) | Out-Null
