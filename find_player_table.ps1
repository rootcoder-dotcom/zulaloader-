param([uint32]$GamePid = 28652, [uint64]$Base = 0x61240000,
      [uint32]$ArenaMin = 0x1627B7A8, [uint32]$ArenaMax = 0x1867C468,
      [uint32]$From = 0x00100000, [uint32]$To = 0x7FFF0000)
$src = @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;
public static class ZP {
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

  public static string Entities(IntPtr h, uint pid, uint headAddr, uint amin, uint amax) {
    var sb=new StringBuilder(); var hpSet=new HashSet<uint>();
    uint n=R32(h,pid,headAddr);
    for(int i=0; i<30000 && n>=amin && n<amax; i++) {
      uint v=R32(h,pid,n); uint cls=v>>24;
      uint m=R32(h,pid,n+0xC);
      if((cls==4 || cls==5) && m>=0x38000000u && m<0x38100000u) {
        int hp=(int)R32(h,pid,n+0x74);
        if(hp>0 && hp<=1000) { hpSet.Add(n); if(sb.Length<4000) sb.AppendFormat("{0:X8}(hp{1}) ",n,hp); }
      }
      uint next=R32(h,pid,n+4); if(next==0) break; n=next;
    }
    return "hpEnts="+hpSet.Count+" : "+sb.ToString();
  }

  static HashSet<uint> ents;
  static List<string> results;
  static void ScanBlock(uint block, byte[] data, int len) {
    int run=0, start=0; uint[] ptrs=new uint[64];
    for(int i=0;i+4<=len;i+=4){
      uint p=BitConverter.ToUInt32(data,i);
      if(ents.Contains(p)){
        if(run==0) start=i;
        if(run<64) ptrs[run]=p;
        run++;
      } else {
        if(run>=2){
          var sb=new StringBuilder();
          sb.AppendFormat("addr=0x{0:X8} rva=0x{1:X8} run={2} |", (ulong)block+(uint)start,
              (ulong)block+(uint)start-0x61240000UL, run);
          for(int k=0;k<Math.Min(run,16);k++) sb.AppendFormat(" [{0}]={1:X8}", k, ptrs[k]);
          results.Add(sb.ToString());
        }
        run=0;
      }
    }
    if(run>=2){
      var sb=new StringBuilder();
      sb.AppendFormat("addr=0x{0:X8} run={1} |", (ulong)block+(uint)start, run);
      for(int k=0;k<Math.Min(run,16);k++) sb.AppendFormat(" [{0}]={1:X8}", k, ptrs[k]);
      results.Add(sb.ToString());
    }
  }
  public static List<string> Run(IntPtr h, uint pid, HashSet<uint> e, uint from, uint to) {
    ents=e; results=new List<string>();
    byte[] big=new byte[0x10000+0x100]; byte[] small=new byte[0x1000+0x100];
    for(uint block=from; block<to; block+=0x10000){
      if(!Read(h,pid,block,big,0x10000+0x100)){
        for(uint pg=block; pg<block+0x10000; pg+=0x1000){
          if(!Read(h,pid,pg,small,0x1000+0x100)) continue;
          ScanBlock(pg,small,0x1000);
        }
        continue;
      }
      ScanBlock(block,big,0x10000);
    }
    return results;
  }
}
'@
Add-Type -TypeDefinition $src
$h=[ZP]::Open()
if($h -eq [IntPtr](-1)){ 'DRV HATA'; exit 1 }
$set=New-Object 'System.Collections.Generic.HashSet[uint32]'
# collect via C# helper string
$info=[ZP]::Entities($h,$GamePid,[uint32]($Base+0x273E80),[uint32]$ArenaMin,[uint32]$ArenaMax)
"ENT: $info"
[regex]::Matches($info,'([0-9A-F]{8})\(hp') | ForEach-Object { [void]$set.Add([Convert]::ToUInt32($_.Groups[1].Value,16)) }
"setCount=$($set.Count)"
$t0=Get-Date
$r=[ZP]::Run($h,$GamePid,$set,[uint32]$From,[uint32]$To)
"hits=$($r.Count) sure=$(((Get-Date)-$t0).TotalSeconds.ToString('N1'))"
$r | Select-Object -First 60
[ZP]::CloseHandle($h)|Out-Null
