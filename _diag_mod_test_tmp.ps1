$src = @'
using System;using System.Runtime.InteropServices;
public static class ZM {
 [DllImport("kernel32.dll",CharSet=CharSet.Unicode,SetLastError=true)] public static extern IntPtr CreateFileW(string n,uint a,uint s,IntPtr x,uint d,uint f,IntPtr t);
 [DllImport("kernel32.dll")] public static extern bool CloseHandle(IntPtr h);
 [DllImport("kernel32.dll")] public static extern bool DeviceIoControl(IntPtr h,uint c,IntPtr i,uint il,IntPtr o,uint ol,out uint r,IntPtr ov);
 public static bool RD(IntPtr h,uint pid,ulong a,byte[] d,int sz){int tot=24+sz;IntPtr b=Marshal.AllocHGlobal(tot);for(int k=0;k<tot;k++)Marshal.WriteByte(b,k,0);Marshal.WriteInt32(b,0,(int)pid);Marshal.WriteInt64(b,8,(long)a);Marshal.WriteInt64(b,16,(long)sz);uint r=0;bool ok=DeviceIoControl(h,0x222004,b,(uint)tot,b,(uint)tot,out r,IntPtr.Zero);if(ok&&r>=24+sz)Marshal.Copy(IntPtr.Add(b,24),d,0,sz);Marshal.FreeHGlobal(b);return ok&&r>=24+sz;}
 public static ulong MOD(IntPtr h,uint pid,string name){int tot=8+256+16;IntPtr b=Marshal.AllocHGlobal(tot);for(int k=0;k<tot;k++)Marshal.WriteByte(b,k,0);Marshal.WriteInt32(b,0,(int)pid);for(int k=0;k<name.Length;k++)Marshal.WriteInt16(b,8+k*2,(short)name[k]);uint r=0;bool ok=DeviceIoControl(h,0x22200C,b,(uint)tot,b,(uint)tot,out r,IntPtr.Zero);ulong bb=0;if(ok&&r>=152)bb=(ulong)Marshal.ReadInt64(b,136);Marshal.FreeHGlobal(b);return bb;}
}
'@
Add-Type $src
$h=[ZM]::CreateFileW('\\.\GLOBALROOT\Device\zuladrv2',3221225472,0,[IntPtr]::Zero,3,0,[IntPtr]::Zero)
if($h -eq [IntPtr]::Zero -or $h -eq [IntPtr](-1)){'DRV HATA';exit 1}

# Kontrol: bilinen surec (explorer) uzerinde modul arama
$exp = (Get-Process explorer -ErrorAction SilentlyContinue | Select-Object -First 1).Id
if($exp){ "KTRL explorer($exp) kernel32=0x{0:X8} ntdll=0x{1:X8}" -f [ZM]::MOD($h,[uint32]$exp,'kernel32.dll'),[ZM]::MOD($h,[uint32]$exp,'ntdll.dll') }

foreach($tp in @(4692,11424,17196,20512)){
  "== PID $tp =="
  foreach($m in @('ntdll.dll','kernel32.dll','Zula.exe','acknex.dll','d3d9.dll','chrome_elf.dll')){
    "  {0,-14} 0x{1:X8}" -f $m,[ZM]::MOD($h,[uint32]$tp,$m)
  }
  $nb=[ZM]::MOD($h,[uint32]$tp,'ntdll.dll')
  $b=New-Object byte[] 8
  $ok=[ZM]::RD($h,[uint32]$tp,$nb,$b,8)
  "  read ntdll-base ok=$ok bytes=" + (($b|ForEach-Object{'{0:X2}' -f $_}) -join ' ')
}
[ZM]::CloseHandle($h)|Out-Null
