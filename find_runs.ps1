param([uint32]$GamePid = 28652,
      [uint64]$Base = 0x61240000, [uint32]$ImgSz = 0x00A4C000,
      [uint32]$ArenaMin = 0x1627B7A8, [uint32]$ArenaMax = 0x1867C468)
$src = @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
public static class ZR {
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
  public static List<string> Runs(IntPtr h, uint pid, ulong start, ulong end, uint amin, uint amax) {
    var res=new List<string>(); const int CH=0x4000;
    byte[] b=new byte[CH];
    int run=0; ulong runStart=0;
    for(ulong pos=start; pos<end; pos+=(ulong)CH){
      int n=(int)Math.Min((ulong)CH,end-pos);
      if(!Read(h,pid,pos,b,n)){ run=0; continue; }
      for(int i=0;i+4<=n;i+=4){
        uint p=BitConverter.ToUInt32(b,i);
        if(p>=amin && p<amax){
          if(run==0) runStart=pos+(ulong)i;
          run++;
        } else {
          if(run>=8) res.Add(string.Format("addr=0x{0:X8} rva=0x{1:X8} len={2}", runStart, runStart-0x61240000UL, run));
          run=0;
        }
      }
    }
    if(run>=8) res.Add(string.Format("addr=0x{0:X8} rva=0x{1:X8} len={2}", runStart, runStart-0x61240000UL, run));
    return res;
  }
}
'@
Add-Type -TypeDefinition $src
$h=[ZR]::Open()
$hits=[ZR]::Runs($h,$GamePid,$Base,$Base+$ImgSz,[uint32]$ArenaMin,[uint32]$ArenaMax)
"runs=$($hits.Count)"
$hits | Select-Object -First 40
[ZR]::CloseHandle($h)|Out-Null
