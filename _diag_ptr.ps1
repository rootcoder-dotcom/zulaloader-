# _diag_ptr.ps1 - camera/me pointer dogrulama + ring sinif histogrami (salt okuma)
param([int]$TargetPid = 29904, [switch]$Walk)

$src = @'
using System;
using System.Runtime.InteropServices;
public static class DRV6 {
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
}
'@
Add-Type -TypeDefinition $src -ErrorAction Stop

$h = [DRV6]::Open()
if ($h -eq [IntPtr](-1) -or $h -eq [IntPtr]::Zero) { "CIHAZ ACILAMADI hata=" + [Runtime.InteropServices.Marshal]::GetLastWin32Error(); exit 1 }
$sz = [uint64]0
$base = [DRV6]::Module($h, [uint32]$TargetPid, 'acknex.dll', [ref]$sz)
"base=0x$($base.ToString('X8')) size=0x$($sz.ToString('X8'))"

function R32($addr) { $b = [DRV6]::Read($h, [uint32]$TargetPid, [uint64]$addr, 4); if ($b) { [BitConverter]::ToUInt32($b,0) } else { 0 } }
function DumpAt($name, $addr, $len) {
  if ($addr -lt 0x10000) { "  $name = 0 (bos)"; return }
  $b = [DRV6]::Read($h, [uint32]$TargetPid, [uint64]$addr, $len)
  if (-not $b) { "  $name @0x$($addr.ToString('X8')) OKUNAMADI (gecersiz pointer)"; return }
  "  $name @0x$($addr.ToString('X8')) dwords:"
  $line = "    "
  for ($i = 0; $i -lt [Math]::Min($len,64); $i += 4) {
    $line += ("{0:X8} " -f [BitConverter]::ToUInt32($b,$i))
    if ((($i/4)+1) % 4 -eq 0) { $line; $line = "    " }
  }
  if ((($len/4)) % 4 -ne 0) { $line }
}

"=== EV slotlari (tekrar oku) ==="
$camPtr = R32 ($base + 0x252088)
$mePtr  = R32 ($base + 0x252098)
$ev9B4  = R32 ($base + 0x252124)
"{0,-12} = 0x{1:X8}" -f 'camera 918', $camPtr
"{0,-12} = 0x{1:X8}" -f 'me 928', $mePtr
"{0,-12} = 0x{1:X8}" -f 'player 9B4', $ev9B4

"=== camera pointer icerigi ==="
DumpAt 'camera' $camPtr 64
"=== me pointer icerigi ==="
DumpAt 'me' $mePtr 64

"=== me +0x0C model ptr adi ==="
if ($mePtr -ge 0x10000) {
  $mp = R32 ($mePtr + 0x0C)
  "{0,-12} me+0x0C = 0x{1:X8}" -f 'model', $mp
  if ($mp -ge 0x10000) {
    $mb = [DRV6]::Read($h, [uint32]$TargetPid, [uint64]$mp, 40)
    if ($mb) { $s = [Text.Encoding]::ASCII.GetString($mb); $z = $s.IndexOf([char]0); if ($z -ge 0) { $s = $s.Substring(0,$z) }; "  model adi = '$s'" }
  }
}

if ($Walk) {
  "=== ring yurume + sinif histogrami ==="
  $head = $base + 0x273E80
  $cur = R32 $head
  $seen = New-Object 'System.Collections.Generic.HashSet[uint32]'
  $hist = @{}
  $n = 0
  for ($i = 0; $i -lt 2000 -and $cur -ge 0x10000; $i++) {
    if (-not $seen.Add($cur)) { break }
    $eb = [DRV6]::Read($h, [uint32]$TargetPid, [uint64]$cur, 0x80)
    if (-not $eb) { break }
    $cls = [BitConverter]::ToUInt32($eb, 0x00)
    $nx  = [BitConverter]::ToUInt32($eb, 0x04)
    $mdl = [BitConverter]::ToUInt32($eb, 0x0C)
    $c = ($cls -shr 24) -band 0xFF
    if ($hist.ContainsKey($c)) { $hist[$c]++ } else { $hist[$c] = 1 }
    if ($n -lt 10) {
      $mn = ''
      if ($mdl -ge 0x10000) { $mb = [DRV6]::Read($h, [uint32]$TargetPid, [uint64]$mdl, 40); if ($mb) { $s=[Text.Encoding]::ASCII.GetString($mb); $z=$s.IndexOf([char]0); if($z -ge 0){$s=$s.Substring(0,$z)}; $mn=$s } }
      "[{0}] ptr=0x{1:X8} hdr=0x{2:X8} cls=0x{3:X2} next=0x{4:X8} model=0x{5:X8} '{6}'" -f $i,$cur,$cls,$c,$nx,$mdl,$mn
    }
    $cur = $nx
    $n++
  }
  "toplam dugum=$n  (arena min=0x$((R32 ($base+0x273E84)).ToString('X8')) max=0x$((R32 ($base+0x273E88)).ToString('X8')))"
  "sinif histogrami:"
  $hist.GetEnumerator() | Sort-Object Name | ForEach-Object { "  cls 0x{0:X2} : {1}" -f $_.Name, $_.Value }
}

[DRV6]::CloseHandle($h) | Out-Null
