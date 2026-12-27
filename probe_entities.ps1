$src = @'
using System;
using System.Runtime.InteropServices;
using System.Text;
public static class DRV3 {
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
  public static uint R32(IntPtr h, uint pid, ulong addr) {
    byte[] b = Read(h, pid, addr, 4);
    return (b != null) ? BitConverter.ToUInt32(b, 0) : 0;
  }
  public static string Model(IntPtr h, uint pid, uint m) {
    if (m < 0x10000) return "";
    byte[] b = Read(h, pid, m, 64);
    if (b == null) return "";
    string s = Encoding.ASCII.GetString(b);
    int z = s.IndexOf('\0');
    return (z >= 0) ? s.Substring(0, z) : s;
  }
}
'@
Add-Type -TypeDefinition $src -ErrorAction Stop
$targetPid = 27392
$h = [DRV3]::CreateFileA('\\.\GLOBALROOT\Device\zuladrv2', [uint32]3221225472, 0, [IntPtr]::Zero, 3, 0, [IntPtr]::Zero)
$gm = New-Object DRV3+GETMOD
$gm.Pid = [uint32]$targetPid
$gm.Name = 'acknex.dll'
$gmp = [Runtime.InteropServices.Marshal]::AllocHGlobal(256)
[Runtime.InteropServices.Marshal]::StructureToPtr($gm, $gmp, $false)
$ret = 0
[void][DRV3]::DeviceIoControl($h, [DRV3]::Ctl(0x803), $gmp, 256, $gmp, 256, [ref]$ret, [IntPtr]::Zero)
$base = [Runtime.InteropServices.Marshal]::PtrToStructure($gmp, [type][DRV3+GETMOD]).Base
[Runtime.InteropServices.Marshal]::FreeHGlobal($gmp)
$headSlot = $base + 0x273E80
$cur = [DRV3]::R32($h, [uint32]$targetPid, $headSlot)
$cam = [DRV3]::Read($h, [uint32]$targetPid, $base + 0x27FC6C, 12)
$camPos = if ($cam) { @([BitConverter]::ToSingle($cam,0), [BitConverter]::ToSingle($cam,4), [BitConverter]::ToSingle($cam,8)) } else { @(0,0,0) }
Write-Output ("base=0x{0:X8} first=0x{1:X8} camPos=({2:N1},{3:N1},{4:N1})" -f $base,$cur,$camPos[0],$camPos[1],$camPos[2])
$chars = New-Object System.Collections.ArrayList
$bbox = New-Object System.Collections.ArrayList
$seen = New-Object 'System.Collections.Generic.HashSet[uint32]'
for ($i = 0; $i -lt 1400 -and $cur -ge 0x10000; $i++) {
  if (-not $seen.Add($cur)) { break }
  $eb = [DRV3]::Read($h, [uint32]$targetPid, [uint64]$cur, 64)
  if (-not $eb) { break }
  $model = [BitConverter]::ToUInt32($eb, 0x0C)
  $flags = [BitConverter]::ToUInt32($eb, 0x34)
  $nx = [BitConverter]::ToUInt32($eb, 0x04)
  $mn = [DRV3]::Model($h, [uint32]$targetPid, $model)
  if ($i -lt 12) { Write-Output ("[{0}] ptr=0x{1:X8} model=0x{2:X8} flags=0x{3:X8} nx=0x{4:X8} name={5}" -f $i,$cur,$model,$flags,$nx,$mn) }
  $p = @(([BitConverter]::ToInt32($eb,0x10) / 1024.0), ([BitConverter]::ToInt32($eb,0x18) / 1024.0), ([BitConverter]::ToInt32($eb,0x14) / 1024.0))
  $dc = [Math]::Sqrt([Math]::Pow($p[0]-$camPos[0],2) + [Math]::Pow($p[1]-$camPos[1],2) + [Math]::Pow($p[2]-$camPos[2],2))
  if ($mn -like '*MESH*.MDL*' -and $mn -notlike '*ANIM*') {
    [void]$chars.Add([pscustomobject]@{ Ptr=$cur; Flags=$flags; Dist=$dc; P=$p; Name=$mn })
  } elseif ($mn -like 'PLAYER_BBOX.MDL*') {
    [void]$bbox.Add([pscustomobject]@{ Ptr=$cur; Flags=$flags; Dist=$dc; P=$p })
  }
  $cur = $nx
}
Write-Output ("walked={0} chars={1} bbox={2}" -f $seen.Count, $chars.Count, $bbox.Count)
$bbox | Sort-Object Dist | Select-Object -First 4 | ForEach-Object {
  Write-Output ("BBOX 0x{0:X8} flags=0x{1:X8} d={2:N1} pos=({3:N0},{4:N0},{5:N0})" -f $_.Ptr,$_.Flags,$_.Dist,$_.P[0],$_.P[1],$_.P[2])
}
$lb = $bbox | Sort-Object Dist | Select-Object -First 1
if ($lb) {
  $near = $chars | ForEach-Object {
    $d = [Math]::Sqrt([Math]::Pow($_.P[0]-$lb.P[0],2) + [Math]::Pow($_.P[1]-$lb.P[1],2) + [Math]::Pow($_.P[2]-$lb.P[2],2))
    $_ | Add-Member -NotePropertyName LocalDist -NotePropertyValue $d -PassThru
  } | Sort-Object LocalDist
  Write-Output '--- CHAR nearest local BBOX ---'
  $near | Select-Object -First 10 | ForEach-Object {
    Write-Output ("CHAR 0x{0:X8} flags=0x{1:X8} dLocal={2:N1} dCam={3:N1} pos=({4:N0},{5:N0},{6:N0}) {7}" -f $_.Ptr,$_.Flags,$_.LocalDist,$_.Dist,$_.P[0],$_.P[1],$_.P[2],$_.Name)
  }
}
[DRV3]::CloseHandle($h) | Out-Null
