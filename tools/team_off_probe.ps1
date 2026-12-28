# team_off_probe.ps1 - teamOff kaniti: 1 bayt hizalı 3 yönlü diff (A+B+C+D)
# probe_player.ps1 turevi: mevcut zuladrv2 READ_MEMORY / GET_MODULE IOCTL'leri.
# Kullanim:
#   powershell -File tools\team_off_probe.ps1 -Pid 28496 -Mode base
#   powershell -File tools\team_off_probe.ps1 -Pid 28496 -Mode snap -GapMs 2000 -Win 0x300
#   powershell -File tools\team_off_probe.ps1 -Mode filter -Win 0x300
# Not: /Zp1 (acknex struct hizalamasi 1 BYTE) -> her bayt offseti, 1/2/4 bayt genislik.
#      Kullanici ground-truth etiketi (OSMAN+DAYI+MILLA+POKADIN) SADECE dump analizinde
#      kullanilir; calisma zamani ESP isimden/modelden takim cikarsamaz.
param(
    [int]$TargetPid = 28496,
    [ValidateSet('base','snap','filter')][string]$Mode = 'snap',
    [int]$GapMs = 2000,
    [string]$Win = '0x300',
    [string]$OutDir = 'C:\zula\dumps'
)

[Threading.Thread]::CurrentThread.CurrentCulture = [Globalization.CultureInfo]::InvariantCulture
$src = @'
using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;

public static class TEAMOFF {
  [DllImport("kernel32.dll", CharSet=CharSet.Ansi, SetLastError=true)]
  public static extern IntPtr CreateFileA(string name, uint access, uint share,
      IntPtr sec, uint disp, uint flags, IntPtr tmpl);
  [DllImport("kernel32.dll", SetLastError=true)]
  public static extern bool DeviceIoControl(IntPtr h, uint ioctl, IntPtr inBuf, uint inLen,
      IntPtr outBuf, uint outLen, out uint bytes, IntPtr overlapped);
  [DllImport("kernel32.dll")] public static extern bool CloseHandle(IntPtr h);
  public static uint Ctl(uint fn) { return (0x22u << 16) | (fn << 2); }

  [StructLayout(LayoutKind.Sequential, Pack=8, CharSet=CharSet.Unicode)]
  public struct GETMOD {
    public uint Pid, Pad;
    [MarshalAs(UnmanagedType.ByValTStr, SizeConst=64)] public string Name;
    public ulong Base, Size;
  }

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
  public static uint R32(IntPtr h, uint pid, ulong addr) {
    byte[] b = Read(h, pid, addr, 4);
    return (b != null) ? BitConverter.ToUInt32(b, 0) : 0;
  }
  public static string Str(IntPtr h, uint pid, uint addr, int max) {
    if (addr < 0x10000) return "";
    byte[] b = Read(h, pid, addr, (uint)max);
    if (b == null) return "";
    string s = Encoding.ASCII.GetString(b);
    int z = s.IndexOf('\0');
    if (z >= 0) s = s.Substring(0, z);
    var sb = new StringBuilder();
    foreach (char c in s) { if (c >= 0x20 && c <= 0x7E) sb.Append(c); else break; }
    return sb.ToString();
  }
  public static ulong ModuleBase(IntPtr h, uint pid, string mod) {
    GETMOD gm = new GETMOD(); gm.Pid = pid; gm.Name = mod;
    IntPtr p = Marshal.AllocHGlobal(256);
    try {
      Marshal.Copy(new byte[256], 0, p, 256);
      Marshal.StructureToPtr(gm, p, false);
      uint ret = 0;
      bool ok = DeviceIoControl(h, Ctl(0x803), p, 256, p, 256, out ret, IntPtr.Zero);
      if (!ok) return 0;
      GETMOD r = (GETMOD)Marshal.PtrToStructure(p, typeof(GETMOD));
      return r.Base;
    } finally { Marshal.FreeHGlobal(p); }
  }

  public class Player {
    public uint Ptr, Flags, Hp;
    public string Name, Model, Slot, Weapon;
    public int[] Pos = new int[3];
    public double CamDist;
    public bool SelfBit;
    public string Label;
    public byte[][] Snap = new byte[2][];
    public void SetSnap(int i, byte[] b) { Snap[i] = b; }
    public void SetPos(int x, int y, int z) { Pos[0] = x; Pos[1] = y; Pos[2] = z; }
    public override string ToString() {
      return string.Format("0x{0:X8} {1,-30} fl=0x{2:X4} hp={3,-3} pos=({4},{5},{6}) d={7:F1} self={8} {9}",
        Ptr, Name, Flags, Hp, Pos[0], Pos[1], Pos[2], CamDist, SelfBit ? 1 : 0, Label);
    }
  }

  /* Active VIEW (hdr>>24 == 0x16) zinciri: +0x28..+0x30 kamera konumu (int/1024).
     Saglam dogrulama: sinif 0x16 + makul kamera koordinatlari (|x/y/z| <= 20000). */
  static bool ValidView(IntPtr h, uint pid, uint v, ulong baseAddr, ulong size, ref double[] cam) {
    bool inHeap = v >= 0x10000000u && v <= 0x20000000u;
    bool inMod  = v >= baseAddr && v < baseAddr + size;
    if (!inHeap && !inMod) return false;
    uint hdr = R32(h, pid, v);
    if ((hdr >> 24) != 0x16 || (hdr & 0xFFFFFFu) > 0x10000u) return false;
    byte[] b = Read(h, pid, v + 0x28, 12);
    if (b == null) return false;
    double[] c = new double[3];
    for (int i = 0; i < 3; i++) {
      c[i] = BitConverter.ToInt32(b, i * 4) / 1024.0;
      if (Math.Abs(c[i]) > 20000.0) return false;
    }
    if (c[0] == 0 && c[1] == 0 && c[2] == 0) return false;
    cam = c;
    return true;
  }
  public static bool ResolveView(IntPtr h, uint pid, ulong baseAddr, ulong modSize,
      ref uint viewPtr, ref string src, ref double[] cam) {
    viewPtr = 0; src = "yok"; cam = new double[3];
    uint[] direct = { 0x27FFB8, 0x252090, 0x271E6C };
    string[] directSrc = { "ActiveView", "render_view", "legacy_271E6C" };
    for (int i = 0; i < direct.Length; i++) {
      uint v = R32(h, pid, baseAddr + direct[i]);
      if (ValidView(h, pid, v, baseAddr, modSize, ref cam)) { viewPtr = v; src = directSrc[i]; return true; }
    }
    uint camObj = R32(h, pid, baseAddr + 0x252088);
    if (camObj >= 0x10000) {
      uint v = R32(h, pid, camObj + 4);
      if (ValidView(h, pid, v, baseAddr, modSize, ref cam)) { viewPtr = v; src = "camera->next"; return true; }
    }
    return false;
  }

  /* Canli CHAR halkasi: base+0x273E80 (min +0x273E84, max +0x273E88). */
  public static List<Player> Scan(IntPtr h, uint pid, ulong baseAddr, double[] cam) {
    var list = new List<Player>();
    uint min = R32(h, pid, baseAddr + 0x273E84);
    uint max = R32(h, pid, baseAddr + 0x273E88);
    uint cur = R32(h, pid, baseAddr + 0x273E80);
    var seen = new HashSet<uint>();
    int walked = 0;
    while (cur >= min && cur <= max && walked < 1500 && seen.Add(cur)) {
      walked++;
      uint hdr = R32(h, pid, cur), nx = R32(h, pid, cur + 4);
      if ((hdr >> 24) == 4 || (hdr >> 24) == 5) {
        uint md = R32(h, pid, cur + 0x0C);
        uint fl = R32(h, pid, cur + 0x34);
        string name = Str(h, pid, md, 48);
        if (name.StartsWith("CHAR_") && (fl & 0x200) != 0) {
          byte[] b = Read(h, pid, cur + 0x10, 12);
          uint hp = R32(h, pid, cur + 0x8C);   /* W1 HP_OFS */
          if (b != null && hp > 0) {
            Player p = new Player();
            p.Ptr = cur; p.Flags = fl; p.Hp = hp; p.Name = name; p.Model = name;
            p.SelfBit = (fl & 0x100) != 0;
            for (int i = 0; i < 3; i++) p.Pos[i] = BitConverter.ToInt32(b, i * 4);
            if (p.Pos[0] != 0 || p.Pos[1] != 0 || p.Pos[2] != 0) {
              double dx = p.Pos[0] / 1024.0 - cam[0];
              double dy = p.Pos[1] / 1024.0 - cam[1];
              double dz = p.Pos[2] / 1024.0 - cam[2];
              p.CamDist = Math.Sqrt(dx*dx + dy*dy + dz*dz);
              string[] parts = name.Split('_');
              p.Slot = parts.Length > 1 ? parts[1] : "";
              p.Weapon = FindWeapon(h, pid, cur);
              p.Label = GroundTruth(p.Slot);
              list.Add(p);
            }
          }
        }
      }
      if (nx == 0 || nx == cur) break;
      cur = nx;
    }
    return list;
  }

  /* Silah adi: ENTITY icindeki .MDL pointer'larindan CHAR_/HAIR_ disindaki ilk model. */
  public static string FindWeapon(IntPtr h, uint pid, uint ptr) {
    byte[] b = Read(h, pid, ptr, 0x800);
    if (b == null) return "?";
    for (int o = 0; o + 4 <= 0x600; o += 4) {
      uint v = BitConverter.ToUInt32(b, o);
      if (v < 0x10000 || v >= 0x20000000 || (v & 3) != 0) continue;
      string s = Str(h, pid, v, 48);
      if (s.EndsWith(".MDL", StringComparison.OrdinalIgnoreCase) &&
          !s.StartsWith("CHAR_") && !s.StartsWith("HAIR_") && s.Length <= 48)
        return s;
    }
    return "?";
  }

  /* Offline ground-truth (kullanici mesaji): dayı + mılla + pokadın + osman = takim. */
  public static string GroundTruth(string slot) {
    string s = slot.ToUpperInvariant();
    if (s == "OSMAN" || s == "DAYI" || s == "MILLA" || s == "POKADIN") return "T";
    return "R";
  }

  public static uint Val(byte[] b, int o, int w) {
    uint v = 0;
    for (int i = 0; i < w; i++) v |= ((uint)b[o + i]) << (8 * i);
    return v;
  }

  public class Cand {
    public int Off, Width;
    public uint TVal;
    public int TN, RN, LowConf;
    public string Values;
    public override string ToString() {
      return string.Format("off=+0x{0:X3} w={1} T={2} (T={3},R={4},lowConf={5}) R=[{6}]",
        Off, Width, TVal, TN, RN, LowConf, Values);
    }
  }

  /* A: self + tum T ayni; B: tum R farkli; C: 2 snapshot ayni; D: deger <= 32. */
  public static List<Cand> Filter(List<Player> ps, int win) {
    var res = new List<Cand>();
    int t = 0, r = 0;
    foreach (var p in ps) { if (p.Label == "T") t++; else r++; }
    if (t < 4 || r < 3) return res;   /* self + >=3 takim arkadasi, >=3 dusman */
    int[] widths = { 1, 2, 4 };
    foreach (int w in widths) {
      for (int o = 0; o + w <= win; o++) {
        uint tv = 0; bool hasT = false, ok = true;
        var rvals = new List<uint>();
        foreach (var p in ps) {
          if (p.Snap[0] == null || p.Snap[1] == null) { ok = false; break; }
          uint a = Val(p.Snap[0], o, w), b = Val(p.Snap[1], o, w);
          if (a != b) { ok = false; break; }            /* C: 2 snapshot ayni */
          if (p.Label == "T") {
            if (!hasT) { tv = a; hasT = true; }
            else if (tv != a) { ok = false; break; }    /* A: self + tum T ayni */
          } else rvals.Add(a);
        }
        if (!ok || !hasT || tv > 32) continue;          /* D: deger <= 32 */
        foreach (uint u in rvals) if (u == tv) { ok = false; break; } /* B: tum R farkli */
        if (!ok) continue;
        Cand c = new Cand();
        c.Off = o; c.Width = w; c.TVal = tv; c.TN = t; c.RN = r;
        c.LowConf = (tv == 0) ? 1 : 0;
        var sv = new List<string>();
        foreach (uint u in rvals) if (!sv.Contains(u.ToString())) sv.Add(u.ToString());
        c.Values = string.Join(",", sv.ToArray());
        res.Add(c);
      }
    }
    res.Sort((x, y) => {
      int a = x.LowConf.CompareTo(y.LowConf);          /* 0 degerli = dusuk guven sona */
      if (a != 0) return a;
      a = x.Off.CompareTo(y.Off);                       /* en dusuk offset once */
      if (a != 0) return a;
      return x.Width.CompareTo(y.Width);
    });
    return res;
  }

}
'@
Add-Type -TypeDefinition $src -ErrorAction Stop

$winBytes = [int]([Convert]::ToInt32(($Win -replace '^0x',''), 16))
$outDir = $OutDir
if (-not (Test-Path $outDir)) { [void](New-Item -ItemType Directory -Path $outDir -Force) }
$reportPath = Join-Path $outDir 'team_filter_report.txt'
$lines = New-Object System.Collections.Generic.List[string]
function Say([string]$s) { $lines.Add($s); Write-Output $s }

$h = [IntPtr]::Zero
$preOk = $false
$players = New-Object System.Collections.Generic.List[TEAMOFF+Player]
if ($Mode -ne 'filter') {
  $h = [TEAMOFF]::CreateFileA('\\.\GLOBALROOT\Device\zuladrv2', [uint32]3221225472, 0, [IntPtr]::Zero, 3, 0, [IntPtr]::Zero)
  if ($h -eq [IntPtr](-1) -or $h -eq [IntPtr]::Zero) { Say 'DRV OPEN ERR'; exit 1 }
  $base = [TEAMOFF]::ModuleBase($h, [uint32]$TargetPid, 'acknex.dll')
  $modSize = [uint64]0
  $gm = New-Object TEAMOFF+GETMOD
  $gm.Pid = [uint32]$TargetPid; $gm.Name = 'acknex.dll'
  $gmp = [Runtime.InteropServices.Marshal]::AllocHGlobal(256)
  [Runtime.InteropServices.Marshal]::StructureToPtr($gm, $gmp, $false)
  $ret = 0
  [void][TEAMOFF]::DeviceIoControl($h, [TEAMOFF]::Ctl(0x803), $gmp, 256, $gmp, 256, [ref]$ret, [IntPtr]::Zero)
  $modSize = ([TEAMOFF+GETMOD][Runtime.InteropServices.Marshal]::PtrToStructure($gmp, [type][TEAMOFF+GETMOD])).Size
  [Runtime.InteropServices.Marshal]::FreeHGlobal($gmp)
  Say ("PID={0} acknex_base=0x{1:X8} size=0x{2:X8}" -f $TargetPid, $base, $modSize)
  if ($base -eq 0) { [TEAMOFF]::CloseHandle($h) | Out-Null; exit 1 }

  $viewPtr = [uint32]0; $viewSrc = ''; $cam = [double[]](0,0,0)
  $viewOk = [TEAMOFF]::ResolveView($h, [uint32]$TargetPid, $base, $modSize, [ref]$viewPtr, [ref]$viewSrc, [ref]$cam)
  $camFloat = [TEAMOFF]::Read($h, [uint32]$TargetPid, $base + 0x27FC6C, 12)
  $camF = if ($camFloat) { @([BitConverter]::ToSingle($camFloat,0), [BitConverter]::ToSingle($camFloat,4), [BitConverter]::ToSingle($camFloat,8)) } else { @(0,0,0) }
  Say ("[0] VIEW zinciri: ok={0} src={1} viewAnchor=0x{2:X8} +0x28..0x30/1024=({3:N2},{4:N2},{5:N2})" -f $viewOk, $viewSrc, $viewPtr, $cam[0], $cam[1], $cam[2])
  Say ("[0] CameraPosX/Y/Z float: ({0:N2},{1:N2},{2:N2})" -f $camF[0], $camF[1], $camF[2])

  $players = [TEAMOFF]::Scan($h, [uint32]$TargetPid, $base, $cam)
  Say ("[0] canli CHAR node: {0}" -f $players.Count)
  foreach ($p in $players) { Say ("    " + $p.ToString()) }

  $ordered = @($players | Sort-Object CamDist)
  $local = if ($ordered.Count -gt 0) { $ordered[0] } else { $null }
  $second = if ($ordered.Count -gt 1) { $ordered[1] } else { $null }
  $nearOk = ($local -ne $null) -and ($local.CamDist -le 45.0)
  $selfBitOk = ($local -ne $null) -and $local.SelfBit
  Say ("[0] YEREL KAYIT: ptr=0x{0:X8} model={1} hp@0x8C={2} kamera-uzakligi={3:N2} selfBit(0x100)={4} ikinci={5:N2}" -f `
      $(if ($local) { $local.Ptr } else { 0 }), $(if ($local) { $local.Name } else { '-' }), `
      $(if ($local) { $local.Hp } else { 0 }), $(if ($local) { $local.CamDist } else { -1 }), `
      $selfBitOk, $(if ($second) { $second.CamDist } else { -1 }))

  $tCount = @($players | Where-Object { $_.Label -eq 'T' }).Count
  $rCount = @($players | Where-Object { $_.Label -eq 'R' }).Count
  $preOk = $viewOk -and $nearOk -and ($local -ne $null) -and ($local.Label -eq 'T') -and ($tCount -ge 4) -and ($rCount -ge 3)
  Say ("[0] ON KOSUL: view={0} near={1} selfEtiket={2} T={3} (>=4: self+3 takim) R={4} (>=3) => {5}" -f `
      $viewOk, $nearOk, $(if ($local) { $local.Label } else { '-' }), $tCount, $rCount, $(if ($preOk) { 'GECTI' } else { 'GECEMEDI' }))
}

if ($Mode -eq 'snap' -and $preOk) {
    foreach ($snap in 0..1) {
        foreach ($p in $players) {
            $b = [TEAMOFF]::Read($h, [uint32]$TargetPid, [uint64]$p.Ptr, [uint32]$winBytes)
            if ($b -ne $null) {
                $p.SetSnap($snap, $b)
                $fname = Join-Path $outDir ('{0:X8}_{1}.bin' -f $p.Ptr, $snap)
                [IO.File]::WriteAllBytes($fname, $b)
            }
        }
        if ($snap -eq 0) {
            Say ("[1] snapshot0 alindi ({0} oyuncu, pencere=0x{1:X3}, bekleniyor {2} ms)" -f $players.Count, $winBytes, $GapMs)
            Start-Sleep -Milliseconds $GapMs
        } else {
            Say ("[1] snapshot1 alindi ({0} oyuncu, aralik={1} ms)" -f $players.Count, $GapMs)
        }
    }
    $mf = Join-Path $outDir 'manifest.csv'
    $csv = New-Object System.Collections.Generic.List[string]
    $csv.Add('snap,ptr,slot,name,model,weapon,dist,hp,flags,posx,posy,posz,self,label')
    for ($snap = 0; $snap -le 1; $snap++) {
        foreach ($p in $players) {
            $csv.Add(('{0},0x{1:X8},{2},{3},{4},{5},{6:F2},{7},0x{8:X},{9},{10},{11},{12},{13}' -f `
                $snap, $p.Ptr, $p.Slot, $p.Name, $p.Model, $p.Weapon, $p.CamDist, $p.Hp, $p.Flags, `
                $p.Pos[0], $p.Pos[1], $p.Pos[2], $(if ($p.SelfBit) {1} else {0}), $p.Label))
        }
    }
    [IO.File]::WriteAllLines($mf, $csv)
    Say ("[1] manifest -> {0}" -f $mf)
    $cands = [TEAMOFF]::Filter($players, $winBytes)
    Say ("[2] 3 yonlu filtre A+B+C+D (1 bayt hizali, 1/2/4 bayt): aday={0}" -f $cands.Count)
    foreach ($c in $cands) {
        Say ("    " + $c.ToString() + $(if ($c.LowConf -eq 1) { ' [DUSUK GUVEN: deger=0]' } else { '' }))
    }
    $nonzero = @($cands | Where-Object { $_.LowConf -eq 0 })
    Say ("[2] ONEMLI (deger!=0) aday={0} | birincisi={1} | yedek={2}" -f $nonzero.Count, `
        $(if ($nonzero.Count -gt 0) { '+0x{0:X3} w={1} T={2}' -f $nonzero[0].Off,$nonzero[0].Width,$nonzero[0].TVal } else { 'YOK' }), `
        $(if ($nonzero.Count -gt 1) { '+0x{0:X3} w={1} T={2}' -f $nonzero[1].Off,$nonzero[1].Width,$nonzero[1].TVal } else { 'YOK' }))
} elseif ($Mode -eq 'filter') {
    $mf = Join-Path $outDir 'manifest.csv'
    if (-not (Test-Path $mf)) { Say "manifest YOK: $mf"; exit 1 }
    $rows = Import-Csv $mf
    $byPtr = @{}
    foreach ($row in $rows) {
        $key = $row.ptr
        if (-not $byPtr.ContainsKey($key)) {
            $p = New-Object TEAMOFF+Player
            $p.Ptr = [Convert]::ToUInt32($key.Substring(2), 16)
            $p.Name = $row.name; $p.Model = $row.model; $p.Slot = $row.slot; $p.Weapon = $row.weapon
            $p.CamDist = [double]::Parse($row.dist, [Globalization.CultureInfo]::InvariantCulture)
            $p.Hp = [uint32]::Parse($row.hp); $p.Flags = [Convert]::ToUInt32($row.flags.Substring(2), 16)
            $p.SetPos([int]$row.posx, [int]$row.posy, [int]$row.posz)
            $p.SelfBit = ($row.self -eq '1'); $p.Label = $row.label
            $byPtr[$key] = $p
        }
        $p = $byPtr[$key]
        $snap = [int]$row.snap
        $fname = Join-Path $outDir ('{0:X8}_{1}.bin' -f $p.Ptr, $snap)
        if (Test-Path $fname) { $p.SetSnap($snap, [IO.File]::ReadAllBytes($fname)) }
    }
    $ps = New-Object System.Collections.Generic.List[TEAMOFF+Player]
    foreach ($kv in $byPtr.GetEnumerator()) { $ps.Add($kv.Value) }
    $cands = [TEAMOFF]::Filter($ps, $winBytes)
    Say ("[2] dosyadan filtre: aday={0}" -f $cands.Count)
    foreach ($c in $cands) { Say ("    " + $c.ToString() + $(if ($c.LowConf -eq 1) { ' [DUSUK GUVEN: deger=0]' } else { '' })) }
} else {
    Say '[0] base modu: snapshot alinmadi (on kosul sonucu yukarida).'
}

[IO.File]::WriteAllLines($reportPath, $lines)
[TEAMOFF]::CloseHandle($h) | Out-Null
Say ("rapor -> {0}" -f $reportPath)
