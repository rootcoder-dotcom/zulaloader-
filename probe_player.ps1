$src = @'
using System;
using System.Runtime.InteropServices;
using System.Text;
public static class DRV {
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
  [StructLayout(LayoutKind.Sequential, Pack=8)]
  public struct RDREQ { public uint Pid, Pad; public ulong Address, Size; [MarshalAs(UnmanagedType.ByValArray, SizeConst=256)] public byte[] Data; }
  public static byte[] Read(IntPtr h, uint pid, ulong addr, uint size) {
    int n = Math.Max(256, (int)size + 24);
    IntPtr buf = Marshal.AllocHGlobal(n);
    try {
      Marshal.Copy(new byte[n], 0, buf, n);
      Marshal.WriteInt32(buf, 0, unchecked((int)pid));
      Marshal.WriteInt32(buf, 4, 0);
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
$h = [DRV]::CreateFileA('\\.\GLOBALROOT\Device\zuladrv2', [uint32]3221225472, 0, [IntPtr]::Zero, 3, 0, [IntPtr]::Zero)
if ($h -eq [IntPtr](-1) -or $h -eq [IntPtr]::Zero) { Write-Output 'DRV OPEN ERR'; exit 1 }
$gm = New-Object DRV+GETMOD
$gm.Pid = [uint32]$targetPid
$gm.Name = 'acknex.dll'
$gmp = [Runtime.InteropServices.Marshal]::AllocHGlobal(256)
[Runtime.InteropServices.Marshal]::StructureToPtr($gm, $gmp, $false)
$ret = 0
$ok = [DRV]::DeviceIoControl($h, [DRV]::Ctl(0x803), $gmp, 256, $gmp, 256, [ref]$ret, [IntPtr]::Zero)
$gm2 = [Runtime.InteropServices.Marshal]::PtrToStructure($gmp, [type][DRV+GETMOD])
[Runtime.InteropServices.Marshal]::FreeHGlobal($gmp)
$base = $gm2.Base
Write-Output ("GET_MODULE ok=" + $ok + " base=0x" + $base.ToString('X8') + " size=0x" + $gm2.Size.ToString('X8'))
$ev = $base + 0x251770
foreach ($pair in @(@('camera',0x918), @('me',0x928), @('player',0x9B4))) {
  $b = [DRV]::Read($h, [uint32]$targetPid, $ev + $pair[1], 4)
  $p = if ($b) { [BitConverter]::ToUInt32($b,0) } else { 0 }
  Write-Output ("EV+" + ('{0:X3}' -f $pair[1]) + " " + $pair[0] + " = 0x" + $p.ToString('X8'))
  if ($p -ge 0x10000) {
    $eb = [DRV]::Read($h, [uint32]$targetPid, [uint64]$p, 64)
    if ($eb) {
      $model = [BitConverter]::ToUInt32($eb, 0x0C)
      $flags = [BitConverter]::ToUInt32($eb, 0x34)
      $nx = [BitConverter]::ToUInt32($eb, 0x04)
      $pos = @(0,1,2) | ForEach-Object { [BitConverter]::ToInt32($eb, 0x28 + 4*$_) / 1024.0 }
      $pos3 = @(0,1,2) | ForEach-Object { [BitConverter]::ToSingle($eb, 0x3DC + 4*$_) }
      $mname = ''
      if ($model -ge 0x10000) {
        $mb = [DRV]::Read($h, [uint32]$targetPid, [uint64]$model, 64)
        if ($mb) { $mname = [Text.Encoding]::ASCII.GetString($mb) -replace '[^\x20-\x7E].*$','' }
      }
      Write-Output ("  model=0x{0:X8} flags=0x{1:X8} next=0x{2:X8} name={3}" -f $model, $flags, $nx, $mname)
      Write-Output ("  pos28=({0:N1},{1:N1},{2:N1}) pos3DC=({3:N1},{4:N1},{5:N1})" -f $pos[0],$pos[1],$pos[2],$pos3[0],$pos3[1],$pos3[2])
    }
  }
}
[DRV]::CloseHandle($h) | Out-Null
