param([uint32]$GamePid = 28652,
      [uint32]$ArenaMin = 0x1627B7A8, [uint32]$ArenaMax = 0x1867C468,
      [uint32]$From = 0x00100000, [uint32]$To = 0x7FFF0000)
$src = @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;
public static class ZM {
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

  static IntPtr H; static uint PID;
  static uint amin, amax;
  static List<string> results;
  static int pagesScanned;

  static void ScanBlock(uint block, byte[] data, int len) {
    // candidate list base at addr = block+i ; array at addr+0x513
    const int AOF=0x513, N=16;
    int lim = len - (AOF + N*4);
    for(int i=0;i<=lim;i+=4){
      int off = i + AOF;
      int inA=0;
      for(int k=0;k<N;k++){
        uint p=BitConverter.ToUInt32(data,off+k*4);
        if(p>=amin && p<amax) inA++;
      }
      if(inA<5) continue;
      int modOk=0; var sb=new StringBuilder();
      sb.AppendFormat("addr=0x{0:X8} arena={1} |", (ulong)block+(uint)i, inA);
      for(int k=0;k<N;k++){
        uint p=BitConverter.ToUInt32(data,off+k*4);
        uint m=0;
        if(p>=amin && p<amax){ m=R32(H,PID,p+0xC); if(m!=0) modOk++; }
        sb.AppendFormat(" [{0}]={1:X8}/m{2:X8}", k,p,m);
      }
      if(modOk>=5) results.Add("modOk="+modOk+" "+sb.ToString());
    }
  }
  public static List<string> Run(IntPtr h, uint pid, uint from, uint to, uint aMin, uint aMax) {
    H=h; PID=pid; amin=aMin; amax=aMax; results=new List<string>(); pagesScanned=0;
    byte[] probe=new byte[4];
    byte[] big=new byte[0x10000+0x600];
    byte[] small=new byte[0x1000+0x600];
    for(uint block=from; block<to; block+=0x10000){
      if(!Read(h,pid,block,big,0x10000+0x600)){
        for(uint pg=block; pg<block+0x10000; pg+=0x1000){
          if(!Read(h,pid,pg,small,0x1000+0x600)) continue;
          pagesScanned++;
          ScanBlock(pg,small,0x1000);
        }
        continue;
      }
      pagesScanned+=16;
      ScanBlock(block,big,0x10000);
    }
    return results;
  }
}
'@
Add-Type -TypeDefinition $src
$h=[ZM]::Open()
if($h -eq [IntPtr](-1)){ 'DRV HATA'; exit 1 }
$t0=Get-Date
$r=[ZM]::Run($h,$GamePid,[uint32]$From,[uint32]$To,[uint32]$ArenaMin,[uint32]$ArenaMax)
"hits=$($r.Count) sure=$(((Get-Date)-$t0).TotalSeconds.ToString('N1'))"
$r | Select-Object -First 30
[ZM]::CloseHandle($h)|Out-Null
