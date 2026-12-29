# tools/rva_verify.ps1 - FAZ 0 RVA/EV/surum dogrulama (SALT OKUMA)
# Driver IOCTL: 0x801 READ_MEMORY, 0x803 GET_MODULE. Bellege YAZMA YOK.
# Kullanim: powershell -File tools\rva_verify.ps1 -TargetPid 1234
param(
    [int]$TargetPid = 0,
    [string]$GameDll = 'C:\zula\Game\acknex.dll',
    [string]$OffsetsIni = 'C:\zula\offsets.ini'
)

$src = @'
using System;
using System.Runtime.InteropServices;
using System.Text;
public static class RVAV {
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
  public static uint U32(byte[] b, int o) { return (b != null && o + 4 <= b.Length) ? BitConverter.ToUInt32(b, o) : 0; }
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

function HexStr($b) { if (-not $b) { return "<null>" }; ($b | ForEach-Object { $_.ToString("X2") }) -join ' ' }
function Fail($m) { "GECEMEDIM $m" }

# 1) Surum anahtari (disk): boyut + ilk 8 bayt CRC32
$key = $null
if (Test-Path $GameDll) {
  $fi = Get-Item $GameDll
  $fs = [IO.File]::OpenRead($GameDll)
  $b8 = New-Object byte[] 8
  [void]$fs.Read($b8, 0, 8); $fs.Close()
  $crc = 0xFFFFFFFF
  foreach ($x in $b8) {
    $crc = $crc -bxor $x
    for ($k = 0; $k -lt 8; $k++) {
      if ($crc -band 1) { $crc = (($crc -shr 1) -bxor 0xEDB88320) } else { $crc = ($crc -shr 1) }
    }
  }
  $crc = (-bnot $crc) -band 0xFFFFFFFF
  $key = ('{0:X8}_{1:X8}' -f [uint64]$fi.Length, [uint32]$crc)
}
$exp = $null
if (Test-Path $OffsetsIni) {
  $mm = Select-String -Path $OffsetsIni -Pattern '^acknexVer=(.+)$' | Select-Object -First 1
  if ($mm) { $exp = $mm.Matches[0].Groups[1].Value.Trim() }
}
"acknexVer disk=$key ini=$exp"
if ($key -and $exp -and $key -eq $exp) { "VER OK" } else { "VER MISMATCH -> read-only (ESP okur, bayrak yazilmaz)" }

if ($TargetPid -le 0) {
  $p = Get-Process -Name 'Zula' -ErrorAction SilentlyContinue | Select-Object -First 1
  if ($p) { $TargetPid = $p.Id }
}
if ($TargetPid -le 0) { Fail "canli pid yok (oyun kapali) - yalniz disk surum anahtari dogrulandi"; exit 0 }

$h = [RVAV]::Open()
if ($h -eq [IntPtr](-1) -or $h -eq [IntPtr]::Zero) { Fail "zuladrv2 cihazi acilamadi (hata=" + [Runtime.InteropServices.Marshal]::GetLastWin32Error() + ")"; exit 0 }
$sz = [uint64]0
$base = [RVAV]::Module($h, [uint32]$TargetPid, 'acknex.dll', [ref]$sz)
"pid=$TargetPid base=0x$($base.ToString('X8')) size=0x$($sz.ToString('X'))"
if ($base -lt 0x10000) { Fail "acknex.dll bulunamadi"; [RVAV]::CloseHandle($h) | Out-Null; exit 0 }

# 2) ent_next A/B: RVA 0xAE230 vs 0xE5E0; 16 bayt dump + prolog sinifi
function Classify($b) {
  if (-not $b) { return 'garbage' }
  if ($b[0] -eq 0xE9) { return 'thunk-jmp' }
  if ($b[0] -eq 0xE8) { return 'thunk-call' }
  if ($b[0] -eq 0x8B -and $b[1] -eq 0x44 -and $b[2] -eq 0x24 -and $b[3] -eq 0x04) { return 'prolog-valid' }
  if ($b[0] -eq 0x8B -and $b[1] -eq 0x41 -and $b[2] -eq 0x04) { return 'prolog-scan' }
  return 'garbage'
}
foreach ($rva in 0xAE230, 0xE5E0) {
  $b = [RVAV]::Read($h, [uint32]$TargetPid, [uint64]($base + $rva), 16)
  $cl = Classify $b
  "ent_next rva=0x{0:X6} sinif={1} dump={2}" -f $rva, $cl, (HexStr $b)
  if ($b -and $b[0] -eq 0xE9) {
    $rel = [BitConverter]::ToInt32($b, 1)
    $tgt = [uint64]($base + $rva + 5 + $rel)
    $tb = [RVAV]::Read($h, [uint32]$TargetPid, $tgt, 16)
    "  jmp hedef=0x{0:X8} rva=0x{1:X6} sinif={2} dump={3}" -f $tgt, ($tgt - $base), (Classify $tb), (HexStr $tb)
  }
}

# 3) Liste yuruyusu: FirstEntity base+0x273E80, +0x04, arena siniri, max 64
$node = [RVAV]::U32([RVAV]::Read($h, [uint32]$TargetPid, [uint64]($base + 0x273E80), 4), 0)
$amin = [RVAV]::U32([RVAV]::Read($h, [uint32]$TargetPid, [uint64]($base + 0x273E84), 4), 0)
$amax = [RVAV]::U32([RVAV]::Read($h, [uint32]$TargetPid, [uint64]($base + 0x273E88), 4), 0)
"liste head=0x{0:X8} arena=0x{1:X8}..0x{2:X8}" -f $node, $amin, $amax
$last8 = New-Object System.Collections.ArrayList
$valid = 0; $walk = 0; $stop = 'max64'; $seen = @{}
while ($node -ge 0x10000 -and $walk -lt 64) {
  if ($seen.ContainsKey($node)) { $stop = 'repeat-loop'; break }
  $seen[$node] = $true
  if ($amin -gt 0 -and ($node -lt $amin -or $node -ge $amax)) { $stop = 'arena-out'; break }
  if (($node -band 3) -ne 0) { $stop = 'misaligned'; break }
  $eb = [RVAV]::Read($h, [uint32]$TargetPid, [uint64]$node, 0x38)
  if (-not $eb) { $stop = 'read-fail'; break }
  $hdr = [RVAV]::U32($eb, 0); $cls = ($hdr -shr 24); $model = [RVAV]::U32($eb, 0x0C); $flags = [RVAV]::U32($eb, 0x34); $next = [RVAV]::U32($eb, 4)
  if (($cls -eq 4 -or $cls -eq 5) -and $model -ne 0) { $valid++ }
  if ($walk -lt 5) { "  [{0}] ptr=0x{1:X8} cls=0x{2:X2} model=0x{3:X8} flags=0x{4:X8} next=0x{5:X8}" -f $walk, $node, $cls, $model, $flags, $next }
  $node = $next; $walk++
}
"liste sonuc: walked=$walk valid=$valid stop=$stop (kabul >=5 valid, loop yok)"
if ($valid -lt 5) { "WARN: valid<5 (oyun menusu/bos liste olabilir)" }

# 4) EV camera/me/matViewProj + .data 0xAF4 aday aramasi (max 3)
$ev = $base + 0x251770
$cam = [RVAV]::U32([RVAV]::Read($h, [uint32]$TargetPid, [uint64]($ev + 0x918), 4), 0)
$me  = [RVAV]::U32([RVAV]::Read($h, [uint32]$TargetPid, [uint64]($ev + 0x928), 4), 0)
$mvp = [RVAV]::U32([RVAV]::Read($h, [uint32]$TargetPid, [uint64]($ev + 0xA14), 4), 0)
$camHdr = if ($cam -ge 0x10000) { [RVAV]::U32([RVAV]::Read($h, [uint32]$TargetPid, [uint64]$cam, 4), 0) } else { 0 }
"EV camera=0x{0:X8} hdr=0x{1:X8} cls=0x{2:X2} me=0x{3:X8} matViewProj=0x{4:X8}" -f $cam, $camHdr, ($camHdr -shr 24), $me, $mvp
$evOk = ($cam -ge 0x10000) -and (($camHdr -shr 24) -eq 0x16) -and ($mvp -ge 0x10000)
if (-not $evOk) {
  "EV gecersiz -> .data 0xAF4 blok aday taramasi (max 3)"
  $cand = 0
  for ($r = 0x240000; $r -le 0x260000 -and $cand -lt 3; $r += 4) {
    $a = [uint64]($base + $r)
    $c = [RVAV]::U32([RVAV]::Read($h, [uint32]$TargetPid, [uint64]($a + 0x918), 4), 0)
    if ($c -lt 0x10000) { continue }
    $ch = [RVAV]::U32([RVAV]::Read($h, [uint32]$TargetPid, [uint64]$c, 4), 0)
    if (($ch -shr 24) -ne 0x16) { continue }
    $m = [RVAV]::U32([RVAV]::Read($h, [uint32]$TargetPid, [uint64]($a + 0xA14), 4), 0)
    if ($m -lt 0x10000) { continue }
    "  aday[{0}] evRva=0x{1:X6} camera=0x{2:X8} matViewProj=0x{3:X8}" -f $cand, $r, $c, $m
    $cand++
  }
  if ($cand -eq 0) { Fail "EV yedek aday bulunamadi" }
}

# 5) ent_scale export yok; olcekli entity varsa vec_for_ent vs manuel matris (1 kez)
$expTxt = 'C:\zula\exports.txt'
if (Test-Path $expTxt) {
  $hasScale = Select-String -Path $expTxt -Pattern 'ent_scale\b' -Quiet
  "ent_scale export=$hasScale (yoksa sabit olcek varsayilmaz)"
} else { "exports.txt yok" }
"vec_for_ent/manual karsilastirmasi: GECEMEDIM (canli olcekli entity + matViewProj orneklemi gerekli)"

[RVAV]::CloseHandle($h) | Out-Null
