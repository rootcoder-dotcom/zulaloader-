$src = @'
using System;
using System.Runtime.InteropServices;
using System.Text;
public static class DRVW {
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
    int n = Math.Max(1024, (int)size + 24);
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
  public static string Str(IntPtr h, uint pid, uint p) {
    if (p < 0x10000) return "";
    byte[] b = Read(h, pid, p, 32);
    if (b == null) return "";
    string s = Encoding.ASCII.GetString(b);
    int z = s.IndexOf('\0');
    return (z >= 0) ? s.Substring(0, z) : s;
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
$h = [DRVW]::CreateFileA('\\.\GLOBALROOT\Device\zuladrv2', [uint32]3221225472, 0, [IntPtr]::Zero, 3, 0, [IntPtr]::Zero)
$gm = New-Object DRVW+GETMOD
$gm.Pid = [uint32]$targetPid
$gm.Name = 'acknex.dll'
$gmp = [Runtime.InteropServices.Marshal]::AllocHGlobal(256)
[Runtime.InteropServices.Marshal]::StructureToPtr($gm, $gmp, $false)
$ret = 0
[void][DRVW]::DeviceIoControl($h, [DRVW]::Ctl(0x803), $gmp, 256, $gmp, 256, [ref]$ret, [IntPtr]::Zero)
$base = [Runtime.InteropServices.Marshal]::PtrToStructure($gmp, [type][DRVW+GETMOD]).Base
[Runtime.InteropServices.Marshal]::FreeHGlobal($gmp)
$first = [DRVW]::R32($h, [uint32]$targetPid, $base + 0x273E80)
$cur = $first
$seen = New-Object 'System.Collections.Generic.HashSet[uint32]'
$chars = New-Object System.Collections.ArrayList
for ($i = 0; $i -lt 1400 -and $cur -ge 0x10000; $i++) {
  if (-not $seen.Add($cur)) { break }
  $eb = [DRVW]::Read($h, [uint32]$targetPid, [uint64]$cur, 0x200)
  if (-not $eb) { break }
  $model = [BitConverter]::ToUInt32($eb, 0x0C)
  $mn = [DRVW]::Model($h, [uint32]$targetPid, $model)
  if ($mn -like '*MESH*.MDL*' -and $mn -notlike '*ANIM*') {
    $nmPtr = [BitConverter]::ToUInt32($eb, 0x08)
    [void]$chars.Add([pscustomobject]@{ Ptr=$cur; Flags=[BitConverter]::ToUInt32($eb,0x34); NamePtr=$nmPtr; NameStr=[DRVW]::Str($h,[uint32]$targetPid,$nmPtr); Model=$mn; Buf=$eb })
  }
  $cur = [BitConverter]::ToUInt32($eb, 0x04)
}
Write-Output ("base=0x{0:X8} first=0x{1:X8} walked={2} chars={3}" -f $base,$first,$seen.Count,$chars.Count)
$chars | Select-Object -First 12 | ForEach-Object {
  Write-Output ("CHAR 0x{0:X8} flags=0x{1:X8} +08=0x{2:X8} str=[{3}] {4}" -f $_.Ptr,$_.Flags,$_.NamePtr,$_.NameStr,$_.Model)
}
Write-Output '--- HP candidate offsets (all chars 0..150, >=5 filled) ---'
for ($off = 0; $off -lt 0x200; $off += 4) {
  $vals = @()
  $filled = 0
  $allOk = $true
  foreach ($c in $chars) {
    $v = [BitConverter]::ToInt32($c.Buf, $off)
    if ($v -lt 0 -or $v -gt 150) { $allOk = $false }
    if ($v -ge 1 -and $v -le 150) { $filled++ }
    $vals += $v
  }
  if ($allOk -and $filled -ge 5) {
    $s = ($vals | Select-Object -First 12) -join ','
    Write-Output ("0x{0:X3} filled={1}/{2} vals=[{3}]" -f $off,$filled,$chars.Count,$s)
  }
}
[DRVW]::CloseHandle($h) | Out-Null
