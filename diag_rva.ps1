param([uint32]$GamePid = 28652, [uint64]$Base = 0x61240000)

$src = @'
using System;
using System.Runtime.InteropServices;
using System.Text;
public static class ZD {
  [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)]
  public static extern IntPtr CreateFileW(string name, uint access, uint share, IntPtr sec, uint disp, uint flags, IntPtr tmpl);
  [DllImport("kernel32.dll")] public static extern bool CloseHandle(IntPtr h);
  [DllImport("kernel32.dll")] public static extern bool DeviceIoControl(IntPtr h, uint code, IntPtr inbuf, uint inlen, IntPtr outbuf, uint outlen, out uint ret, IntPtr ovl);
  public static IntPtr Open() { return CreateFileW(@"\\.\GLOBALROOT\Device\zuladrv2", 3221225472, 0, IntPtr.Zero, 3, 0, IntPtr.Zero); }
  public static bool Read(IntPtr h, uint pid, ulong addr, byte[] dst, int size) {
    int total = 24 + size; IntPtr buf = Marshal.AllocHGlobal(total);
    for(int i=0;i<total;i++) Marshal.WriteByte(buf,i,0);
    Marshal.WriteInt32(buf,0,(int)pid); Marshal.WriteInt64(buf,8,(long)addr); Marshal.WriteInt64(buf,16,(long)size);
    uint ret=0; bool ok=DeviceIoControl(h,0x222004,buf,(uint)total,buf,(uint)total,out ret,IntPtr.Zero);
    if(ok && ret>=24+size) Marshal.Copy(IntPtr.Add(buf,24),dst,0,size);
    Marshal.FreeHGlobal(buf); return ok && ret>=24+size;
  }
  public static uint Read32(IntPtr h, uint pid, ulong addr) {
    byte[] b = new byte[4];
    return Read(h,pid,addr,b,4) ? BitConverter.ToUInt32(b,0) : 0;
  }
  public static string Module(IntPtr h, uint pid, string name) {
    int total = 8 + 128 + 16; IntPtr buf = Marshal.AllocHGlobal(total);
    for(int i=0;i<total;i++) Marshal.WriteByte(buf,i,0);
    Marshal.WriteInt32(buf,0,(int)pid);
    for(int i=0;i<name.Length;i++) Marshal.WriteInt16(buf,8+i*2,(short)name[i]);
    uint ret=0; bool ok=DeviceIoControl(h,0x22200C,buf,(uint)total,buf,(uint)total,out ret,IntPtr.Zero);
    ulong b=0,s=0;
    if(ok && ret>=152) { b=(ulong)Marshal.ReadInt64(buf,136); s=(ulong)Marshal.ReadInt64(buf,144); }
    Marshal.FreeHGlobal(buf);
    return string.Format("ok={0} base=0x{1:X8} size=0x{2:X8}", ok, b, s);
  }
}
'@
Add-Type -TypeDefinition $src

$h = [ZD]::Open()
if ($h -eq [IntPtr](-1) -or $h -eq [IntPtr]::Zero) { 'DRV OPEN HATA'; exit 1 }

foreach ($m in @('d3d9.dll','acknex.dll','Zula.exe')) {
    "MOD $m : " + [ZD]::Module($h, $GamePid, $m)
}

# EV region dump (nonzero dwords)
$ev = $Base + 0x243578
"EV=0x{0:X8}" -f $ev
$buf = New-Object byte[] 0xC00
if ([ZD]::Read($h,$GamePid,$ev - 0x100,$buf,$buf.Length)) {
    $start = $ev - 0x100
    for($o=0;$o -lt $buf.Length;$o+=4){
        $v=[BitConverter]::ToUInt32($buf,$o)
        if($v -ne 0){ "  EV{0:+0x;-0x} (+0x{1:X3}) = 0x{2:X8}" -f ($start+$o-$ev), ($start+$o-$Base), $v }
    }
}
[ZD]::CloseHandle($h) | Out-Null
