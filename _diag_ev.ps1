# _diag_ev.ps1 - ENGINE_VARS alanlari + matrisler + anchor (salt okuma, FAZ 0.1/0.3)
param([int]$TargetPid = 29904)

$src = @'
using System;
using System.Runtime.InteropServices;
public static class DRV5 {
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

$h = [DRV5]::Open()
if ($h -eq [IntPtr](-1) -or $h -eq [IntPtr]::Zero) { "CIHAZ ACILAMADI hata=" + [Runtime.InteropServices.Marshal]::GetLastWin32Error(); exit 1 }
$sz = [uint64]0
$base = [DRV5]::Module($h, [uint32]$TargetPid, 'acknex.dll', [ref]$sz)
"base=0x$($base.ToString('X8'))"

function R32($rva) { $b = [DRV5]::Read($h, [uint32]$TargetPid, [uint64]($base + $rva), 4); if ($b) { [BitConverter]::ToUInt32($b,0) } else { 0 } }

"=== ENGINE_VARS alanlari (EV = base+0x251770) ==="
$ev = $base + 0x251770
$ev918 = R32 0x252088
$ev928 = R32 0x252098
$ev9B4 = R32 0x252124
$matV  = R32 0x252174
$matP  = R32 0x25217C
$matVP = R32 0x252184
"{0,-14} RVA {1:X8} = 0x{2:X8}" -f 'camera EV+918', 0x252088, $ev918
"{0,-14} RVA {1:X8} = 0x{2:X8}" -f 'me     EV+928', 0x252098, $ev928
"{0,-14} RVA {1:X8} = 0x{2:X8}" -f 'player EV+9B4', 0x252124, $ev9B4
"{0,-14} RVA {1:X8} = 0x{2:X8}" -f 'matView      ', 0x252174, $matV
"{0,-14} RVA {1:X8} = 0x{2:X8}" -f 'matProj      ', 0x25217C, $matP
"{0,-14} RVA {1:X8} = 0x{2:X8}" -f 'matViewProj  ', 0x252184, $matVP

"=== aktif view / anchor ==="
$av  = R32 0x27FFB8
$rv  = R32 0x252090
$cam = R32 0x252088
"{0,-18} = 0x{1:X8}" -f 'ActiveView 27FFB8', $av
"{0,-18} = 0x{1:X8}" -f 'render_view 252090', $rv
"{0,-18} = 0x{1:X8}" -f 'camera 252088', $cam
$camNext = if ($cam -ge 0x10000) { $b=[DRV5]::Read($h,[uint32]$TargetPid,[uint64]($cam+4),4); if($b){[BitConverter]::ToUInt32($b,0)}else{0} } else { 0 }
"{0,-18} = 0x{1:X8}" -f 'camera+4 next', $camNext

"=== kamera poziyonu (27FC6C float x3) ==="
$cp = [DRV5]::Read($h, [uint32]$TargetPid, [uint64]($base + 0x27FC6C), 12)
if ($cp) { "  camPos = ({0:N1}, {1:N1}, {2:N1})" -f ([BitConverter]::ToSingle($cp,0)), ([BitConverter]::ToSingle($cp,4)), ([BitConverter]::ToSingle($cp,8)) }

"=== matViewProj matrisi (16 float) ==="
if ($matVP -ge 0x10000) {
  $m = [DRV5]::Read($h, [uint32]$TargetPid, [uint64]$matVP, 64)
  if ($m) {
    for ($r = 0; $r -lt 4; $r++) {
      "  [ {0,10:N4} {1,10:N4} {2,10:N4} {3,10:N4} ]" -f ([BitConverter]::ToSingle($m,$r*16)),([BitConverter]::ToSingle($m,$r*16+4)),([BitConverter]::ToSingle($m,$r*16+8)),([BitConverter]::ToSingle($m,$r*16+12))
    }
  } else { "  matViewProj okunamadi (slot bos)" }
} else { "  matViewProj slot = 0 (bos)" }

# matView ve matProj ayri slotlar ise ikisini de oku (birlestirme kontrolu)
"=== matView / matProj slotlari ==="
foreach ($p in @(@('matView',$matV), @('matProj',$matP))) {
  if ($p[1] -ge 0x10000) {
    $m = [DRV5]::Read($h, [uint32]$TargetPid, [uint64]$p[1], 64)
    "  {0} ptr=0x{1:X8} ok={2}" -f $p[0], $p[1], (($m -ne $null) -and $m.Length -eq 64)
  } else { "  {0} ptr=0 (bos)" -f $p[0] }
}

[DRV5]::CloseHandle($h) | Out-Null
