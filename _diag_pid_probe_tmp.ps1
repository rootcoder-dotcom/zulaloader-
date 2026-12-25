$src = @'
using System;using System.Runtime.InteropServices;
public static class ZP {
 [DllImport("kernel32.dll",CharSet=CharSet.Unicode,SetLastError=true)] public static extern IntPtr CreateFileW(string n,uint a,uint s,IntPtr x,uint d,uint f,IntPtr t);
 [DllImport("kernel32.dll")] public static extern bool CloseHandle(IntPtr h);
 [DllImport("kernel32.dll")] public static extern bool DeviceIoControl(IntPtr h,uint c,IntPtr i,uint il,IntPtr o,uint ol,out uint r,IntPtr ov);
 public static bool RD(IntPtr h,uint pid,ulong a,byte[] d,int sz){int tot=24+sz;IntPtr b=Marshal.AllocHGlobal(tot);for(int k=0;k<tot;k++)Marshal.WriteByte(b,k,0);Marshal.WriteInt32(b,0,(int)pid);Marshal.WriteInt64(b,8,(long)a);Marshal.WriteInt64(b,16,(long)sz);uint r=0;bool ok=DeviceIoControl(h,0x222004,b,(uint)tot,b,(uint)tot,out r,IntPtr.Zero);if(ok&&r>=24+sz)Marshal.Copy(IntPtr.Add(b,24),d,0,sz);Marshal.FreeHGlobal(b);return ok&&r>=24+sz;}
 public static uint R32(IntPtr h,uint pid,ulong a){byte[] b=new byte[4];return RD(h,pid,a,b,4)?BitConverter.ToUInt32(b,0):0xFFFFFFFF;}
}
'@
Add-Type $src
$h=[ZP]::CreateFileW('\\.\GLOBALROOT\Device\zuladrv2',3221225472,0,[IntPtr]::Zero,3,0,[IntPtr]::Zero)
if($h -eq [IntPtr]::Zero -or $h -eq [IntPtr](-1)){'DRV HATA';exit 1}
$base=0x61AD0000
$ev=$base+0x251770
foreach($tp in @(4692,11424,17196,20512)){
  $dos=New-Object byte[] 2
  $ok=[ZP]::RD($h,[uint32]$tp,[uint64]$base,$dos,2)
  $sig=if($ok){'{0}{1}' -f [char]$dos[0],[char]$dos[1]}else{'--'}
  # EV ici: pd3ddev = ev+0xA9C, matView = ev+0xA04, head = base+0x274064
  $pd =[ZP]::R32($h,[uint32]$tp,[uint64]($ev+0xA9C))
  $mv =[ZP]::R32($h,[uint32]$tp,[uint64]($ev+0xA04))
  $hd =[ZP]::R32($h,[uint32]$tp,[uint64]($base+0x274064))
  "PID {0,-6} MZ={1} dos_ok={2} pd3ddev=0x{3:X8} matView=0x{4:X8} head=0x{5:X8}" -f $tp,$sig,$ok,$pd,$mv,$hd
}
[ZP]::CloseHandle($h)|Out-Null
