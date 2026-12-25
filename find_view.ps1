param([uint32]$GamePid = 28652, [uint64]$Base = 0x61240000)
$src = @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
public static class ZV2 {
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
  public static List<string> Run(IntPtr h, uint pid, ulong baseAddr) {
    var res=new List<string>(); const int CH=0x10000;
    byte[] b=new byte[CH];
    for(uint off=0x224000; off<0x5DA000; off+=CH){
      int want=(int)Math.Min((uint)CH,0x5DA000-off);
      if(!Read(h,pid,baseAddr+off,b,want)) continue;
      for(int i=0;i+4<=want;i+=4){
        uint p=BitConverter.ToUInt32(b,i);
        if(p<0x100000 || p>0x7FFFFFFF) continue;
        byte[] ob=new byte[0x40];
        if(!Read(h,pid,p,ob,0x40)) continue;
        int x=BitConverter.ToInt32(ob,0x28), y=BitConverter.ToInt32(ob,0x2C), z=BitConverter.ToInt32(ob,0x30);
        int pan=BitConverter.ToInt32(ob,0x34), tilt=BitConverter.ToInt32(ob,0x38);
        if(x!=int.MinValue && y!=int.MinValue && pan!=int.MinValue && tilt!=int.MinValue &&
           Math.Abs(x)>1000000 && Math.Abs(x)<100000000 && Math.Abs(y)>1000000 && Math.Abs(y)<100000000
           && z>0 && z<10000000 && Math.Abs(pan)<200000 && Math.Abs(tilt)<200000){
          uint cls=BitConverter.ToUInt32(ob,0);
          res.Add(string.Format("slot=0x{0:X8} rva=0x{1:X8} p=0x{2:X8} cls=0x{3:X2} pos=({4},{5},{6}) pan={7} tilt={8}",
             baseAddr+(ulong)off+(uint)i, off+i, p, cls>>24, x,y,z,pan,tilt));
        }
      }
    }
    return res;
  }
}
'@
Add-Type -TypeDefinition $src
$h=[ZV2]::Open()
$r=[ZV2]::Run($h,$GamePid,[uint64]$Base)
"hits=$($r.Count)"
$r | Select-Object -First 40
[ZV2]::CloseHandle($h)|Out-Null
