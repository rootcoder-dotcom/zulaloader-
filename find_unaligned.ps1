param([uint32]$GamePid = 28652, [uint64]$Base = 0x61240000,
      [uint32]$ArenaMin = 0x1627B7A8, [uint32]$ArenaMax = 0x1867C468)
$src = @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;
public static class ZU {
  [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)]
  public static extern IntPtr CreateFileW(string name, uint access, uint share, IntPtr sec, uint disp, uint flags, IntPtr tmpl);
  [DllImport("kernel32.dll")] public static extern bool CloseHandle(IntPtr h);
  [DllImport("kernel32.dll")] public static extern bool DeviceIoControl(IntPtr h, uint code, IntPtr inbuf, uint inlen, IntPtr outbuf, uint outlen, out uint ret, IntPtr ovl);
  public static IntPtr Open() { return CreateFileW(@"\\.\GLOBALROOT\Device\zuladrv2", 3221225472, 0, IntPtr.Zero, 3, 0, IntPtr.Zero); }
  public static bool Read(IntPtr h, uint pid, ulong addr, byte[] dst, int size) {
    int total=24+size; IntPtr buf=Marshal.AllocHGlobal(total);
    for(int i=0;i<total;i++) Marshal.WriteByte(buf,i,0);
    Marshal.WriteInt32(buf,0,(int)pid); Marshal.WriteInt64(buf,8,(long)addr); Marshal.WriteInt64(buf,16,(long)size);
    uint ret=0; bool ok=DeviceIoControl(h,0x222004,buf,(uint)total,buf,(uint)total,out ret,IntPtr.Zero);
    if(ok && ret>=24+size) Marshal.Copy(IntPtr.Add(buf,24),dst,0,size);
    Marshal.FreeHGlobal(buf); return ok && ret>=24+size;
  }
  public static uint R32(IntPtr h, uint pid, ulong addr) { byte[] b=new byte[4]; return Read(h,pid,addr,b,4)?BitConverter.ToUInt32(b,0):0; }
  static HashSet<uint> ents; static List<string> res;
  static void Scan(byte[] b, ulong addr, int len) {
    int run=0, start=0; uint[] ps=new uint[32];
    for(int i=0;i+4<=len;i++){
      uint p=BitConverter.ToUInt32(b,i);
      if(ents.Contains(p)) { if(run==0) start=i; if(run<32) ps[run]=p; run++; }
      else {
        if(run>=6){
          var sb=new StringBuilder(); sb.AppendFormat("addr=0x{0:X8} run={1} |", addr+(ulong)start, run);
          for(int k=0;k<run;k++) sb.AppendFormat(" {0:X8}",ps[k]); res.Add(sb.ToString());
        }
        run=0;
      }
    }
    if(run>=6){ var sb=new StringBuilder(); sb.AppendFormat("addr=0x{0:X8} run={1}", addr+(ulong)start, run); res.Add(sb.ToString()); }
  }
  public static List<string> Run(IntPtr h, uint pid, HashSet<uint> e, ulong start, ulong end) {
    ents=e; res=new List<string>(); const int CH=0x10000;
    byte[] b=new byte[CH+64];
    for(ulong pos=start;pos<end;pos+=(ulong)CH){
      int want=(int)Math.Min((ulong)CH,end-pos);
      if(!Read(h,pid,pos,b,want+64)) continue;
      Scan(b,pos,want);
    }
    return res;
  }
}
'@
Add-Type -TypeDefinition $src
$h=[ZU]::Open()
if($h -eq [IntPtr](-1)){ 'DRV HATA'; exit 1 }
$set=New-Object 'System.Collections.Generic.HashSet[uint32]'
$head=[ZU]::R32($h,$GamePid,[uint32]($Base+0x273E80))
$n=$head
for($i=0;$i -lt 30000 -and $n -ge $ArenaMin -and $n -lt $ArenaMax;$i++){
  $cls=[ZU]::R32($h,$GamePid,$n) -shr 24
  $m=[ZU]::R32($h,$GamePid,[uint64]$n+0xC)
  if(($cls -eq 4 -or $cls -eq 5) -and $m -ge 0x38000000 -and $m -lt 0x38100000){ [void]$set.Add($n) }
  $next=[ZU]::R32($h,$GamePid,[uint64]$n+4); if($next -eq 0){break}; $n=$next
}
"entities=$($set.Count)"
$t0=Get-Date
$r1=[ZU]::Run($h,$GamePid,$set,$Base+0x1000,$Base+0x5DA000)
"acknex hits=$($r1.Count) sure=$(((Get-Date)-$t0).TotalSeconds.ToString('N1'))"
$r1 | Select-Object -First 20
$t0=Get-Date
$r2=[ZU]::Run($h,$GamePid,$set,[uint64]0x400000,[uint64]0x81F000)
"Zula.exe hits=$($r2.Count) sure=$(((Get-Date)-$t0).TotalSeconds.ToString('N1'))"
$r2 | Select-Object -First 20
[ZU]::CloseHandle($h)|Out-Null
