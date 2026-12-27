$src = @'
using System;
using System.Runtime.InteropServices;
using System.Text;
public static class DRV2 {
  [DllImport("kernel32.dll", CharSet=CharSet.Ansi, SetLastError=true)]
  public static extern IntPtr CreateFileA(string name, uint access, uint share,
      IntPtr sec, uint disp, uint flags, IntPtr tmpl);
  [DllImport("kernel32.dll", SetLastError=true)]
  public static extern bool DeviceIoControl(IntPtr h, uint ioctl, IntPtr inBuf, uint inLen,
      IntPtr outBuf, uint outLen, out uint bytes, IntPtr overlapped);
  [DllImport("kernel32.dll")] public static extern bool CloseHandle(IntPtr h);
  public static uint Ctl(uint fn) { return (0x22u << 16) | (fn << 2); }
  [StructLayout(LayoutKind.Sequential, Pack=8, CharSet=CharSet.Unicode)]
  public struct GETMOD { public uint Pid, Pad; [MarshalAs(UnmanagedType.ByValTStr, SizeConst=64)] public string Name; public ulong Base, Size; }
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
}
'@
Add-Type -TypeDefinition $src -ErrorAction Stop
$targetPid = 27392
$h = [DRV2]::CreateFileA('\\.\GLOBALROOT\Device\zuladrv2', [uint32]3221225472, 0, [IntPtr]::Zero, 3, 0, [IntPtr]::Zero)
if ($h -eq [IntPtr](-1) -or $h -eq [IntPtr]::Zero) { Write-Output 'DRV OPEN ERR'; exit 1 }
$gm = New-Object DRV2+GETMOD
$gm.Pid = [uint32]$targetPid
$gm.Name = 'acknex.dll'
$gmp = [Runtime.InteropServices.Marshal]::AllocHGlobal(256)
[Runtime.InteropServices.Marshal]::StructureToPtr($gm, $gmp, $false)
$ret = 0
[void][DRV2]::DeviceIoControl($h, [DRV2]::Ctl(0x803), $gmp, 256, $gmp, 256, [ref]$ret, [IntPtr]::Zero)
$gm2 = [Runtime.InteropServices.Marshal]::PtrToStructure($gmp, [type][DRV2+GETMOD])
[Runtime.InteropServices.Marshal]::FreeHGlobal($gmp)
$ev = $gm2.Base + 0x251770
Write-Output ("acknex=0x{0:X8} EV=0x{1:X8}" -f $gm2.Base, $ev)
$evb = [DRV2]::Read($h, [uint32]$targetPid, $ev, 0xAF4)
for ($off = 0x900; $off -lt 0xA00; $off += 4) {
  $v = [BitConverter]::ToUInt32($evb, $off)
  if ($v -lt 0x10000 -or $v -gt 0x7FFFFFFF) { continue }
  $eb = [DRV2]::Read($h, [uint32]$targetPid, [uint64]$v, 64)
  if (-not $eb) { continue }
  $model = [BitConverter]::ToUInt32($eb, 0x0C)
  $flags = [BitConverter]::ToUInt32($eb, 0x34)
  if ($model -lt 0x10000) { continue }
  $mb = [DRV2]::Read($h, [uint32]$targetPid, [uint64]$model, 64)
  $mname = if ($mb) { [Text.Encoding]::ASCII.GetString($mb) -replace '[^\x20-\x7E].*$','' } else { '?' }
  if ($mname -like '*MDL*') {
    $p28 = @(0,1,2) | ForEach-Object { [BitConverter]::ToInt32($eb, 0x28 + 4*$_) / 1024.0 }
    Write-Output ("EV+0x{0:X3} = 0x{1:X8} flags=0x{2:X8} model=0x{3:X8} pos=({4:N0},{5:N0},{6:N0}) {7}" -f $off,$v,$flags,$model,$p28[0],$p28[1],$p28[2],$mname)
  }
}
[DRV2]::CloseHandle($h) | Out-Null
