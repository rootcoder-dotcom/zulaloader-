$src = @'
using System;
using System.Runtime.InteropServices;
public static class ZD {
  [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)]
  public static extern IntPtr CreateFileW(string name, uint access, uint share, IntPtr sec, uint disp, uint flags, IntPtr tmpl);
  [DllImport("kernel32.dll")] public static extern bool CloseHandle(IntPtr h);
  [DllImport("kernel32.dll")] public static extern bool DeviceIoControl(IntPtr h, uint code, IntPtr inbuf, uint inlen, IntPtr outbuf, uint outlen, out uint ret, IntPtr ovl);
  public static bool Read(IntPtr h, uint pid, ulong addr, byte[] dst, int size) {
    int total = 24 + size; IntPtr buf = Marshal.AllocHGlobal(total);
    for(int i=0;i<total;i++) Marshal.WriteByte(buf,i,0);
    Marshal.WriteInt32(buf,0,(int)pid); Marshal.WriteInt64(buf,8,(long)addr); Marshal.WriteInt64(buf,16,(long)size);
    uint ret=0; bool ok=DeviceIoControl(h,0x222004,buf,(uint)total,buf,(uint)total,out ret,IntPtr.Zero);
    if(ok && ret>=24+size) Marshal.Copy(IntPtr.Add(buf,24),dst,0,size);
    Marshal.FreeHGlobal(buf); return ok && ret>=24+size;
  }
  public static uint R32(IntPtr h, uint pid, ulong addr){ byte[] b=new byte[4]; return Read(h,pid,addr,b,4)?BitConverter.ToUInt32(b,0):0; }
  public static ulong MOD(IntPtr h, uint pid) {
    int total = 8 + 256 + 16; IntPtr buf = Marshal.AllocHGlobal(total);
    for(int i=0;i<total;i++) Marshal.WriteByte(buf,i,0);
    Marshal.WriteInt32(buf,0,(int)pid);
    string name="acknex.dll";
    for(int i=0;i<name.Length;i++) Marshal.WriteInt16(buf,8+i*2,(short)name[i]);
    uint ret=0; bool ok=DeviceIoControl(h,0x22200C,buf,(uint)total,buf,(uint)total,out ret,IntPtr.Zero);
    ulong b=0; if(ok && ret>=152) b=(ulong)Marshal.ReadInt64(buf,136);
    Marshal.FreeHGlobal(buf); return b;
  }
}
'@
Add-Type $src
$h=[IntPtr]::Zero
foreach($dev in @('\\.\GLOBALROOT\Device\zuladrv2','\\.\zuladrv2')){
  $try=[ZD]::CreateFileW($dev,3221225472,0,[IntPtr]::Zero,3,0,[IntPtr]::Zero)
  if($try -ne [IntPtr](-1) -and $try -ne [IntPtr]::Zero){ $h=$try; break }
}
if($h -eq [IntPtr]::Zero){'DRV OPEN HATA';exit 1}
"PID    NAME           Title            acknexBase  pd3ddev    matView"
foreach($p in (Get-Process | Where-Object { $_.ProcessName -match 'zula' } | Sort-Object Id)){
  $b=[ZD]::MOD($h,[uint32]$p.Id)
  $pd=0; $mv=0
  if($b -gt 0){ $pd=[ZD]::R32($h,[uint32]$p.Id,$b+0x251770+0xA9C); $mv=[ZD]::R32($h,[uint32]$p.Id,$b+0x251770+0xA04) }
  "{0,-6} {1,-14} {2,-16} 0x{3:X8}  0x{4:X8}  0x{5:X8}" -f $p.Id,$p.ProcessName,$p.MainWindowTitle,$b,$pd,$mv
}
[ZD]::CloseHandle($h)|Out-Null
