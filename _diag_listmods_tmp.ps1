param([int]$Target)
$src = @'
using System;using System.Runtime.InteropServices;
public static class ZL {
 [DllImport("kernel32.dll",CharSet=CharSet.Unicode,SetLastError=true)] public static extern IntPtr CreateFileW(string n,uint a,uint s,IntPtr x,uint d,uint f,IntPtr t);
 [DllImport("kernel32.dll")] public static extern bool CloseHandle(IntPtr h);
 [DllImport("kernel32.dll")] public static extern bool DeviceIoControl(IntPtr h,uint c,IntPtr i,uint il,IntPtr o,uint ol,out uint r,IntPtr ov);
 public static string[] LIST(IntPtr h,uint pid){
   int tot=16+256*128;
   IntPtr b=Marshal.AllocHGlobal(tot);
   for(int k=0;k<tot;k++)Marshal.WriteByte(b,k,0);
   Marshal.WriteInt32(b,0,(int)pid);
   uint r=0;
   bool ok=DeviceIoControl(h,0x222020,b,(uint)tot,b,(uint)tot,out r,IntPtr.Zero);
   var list=new System.Collections.Generic.List<string>();
   if(ok && r>=16){
     int cnt=Marshal.ReadInt32(b,8);
     int why=Marshal.ReadInt32(b,12);
     list.Add("Count="+cnt+" why="+why);
     for(int i=0;i<cnt && i<256;i++){
       string s="";
       for(int j=0;j<64;j++){short ch=Marshal.ReadInt16(b,16+i*128+j*2); if(ch==0)break; s+=(char)ch;}
       if(s.Length>0)list.Add(s);
     }
   } else { list.Add("IOCTL FAIL r="+r); }
   Marshal.FreeHGlobal(b);
   return list.ToArray();
 }
}
'@
Add-Type $src
$h=[ZL]::CreateFileW('\\.\GLOBALROOT\Device\zuladrv2',3221225472,0,[IntPtr]::Zero,3,0,[IntPtr]::Zero)
if($h -eq [IntPtr]::Zero -or $h -eq [IntPtr](-1)){'DRV HATA';exit 1}
"PID=$Target modul listesi:"
[ZL]::LIST($h,[uint32]$Target) | ForEach-Object { "  $_" }
[ZL]::CloseHandle($h)|Out-Null
