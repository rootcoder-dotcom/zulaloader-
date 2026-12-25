param([uint32]$GamePid = 28652, [uint32]$MePtr = 0x163A650C,
      [string]$FromS = '00100000', [string]$ToS = 'C0000000')
$src = @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
public static class ZMR {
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
  public static List<ulong> Find(IntPtr h, uint pid, uint me, uint from, uint to) {
    var l=new List<ulong>(); const int CH=0x10000;
    byte[] b=new byte[CH+4];
    for(uint pos=from; pos+4<=to; pos+=(uint)CH) {
      int want=(int)Math.Min((uint)CH, to-pos);
      if(!Read(h,pid,pos,b,want+4)) continue;
      for(int i=0;i+4<=want;i+=4) {
        if(BitConverter.ToUInt32(b,i)==me) l.Add((ulong)pos+(uint)i);
      }
    }
    return l;
  }
}
'@
Add-Type -TypeDefinition $src
$h=[ZMR]::Open()
$from=[Convert]::ToUInt32($FromS,16); $to=[Convert]::ToUInt32($ToS,16)
$r=[ZMR]::Find($h,$GamePid,[uint32]$MePtr,$from,$to)
"refs=$($r.Count)"
$r | ForEach-Object { "  0x{0:X8}" -f $_ }
[ZMR]::CloseHandle($h)|Out-Null
