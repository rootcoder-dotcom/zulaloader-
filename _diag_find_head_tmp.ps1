param([int]$Walk = 40)
$src = @'
using System;using System.Runtime.InteropServices;
public static class ZH {
 [DllImport("kernel32.dll",CharSet=CharSet.Unicode,SetLastError=true)] public static extern IntPtr CreateFileW(string n,uint a,uint s,IntPtr x,uint d,uint f,IntPtr t);
 [DllImport("kernel32.dll")] public static extern bool CloseHandle(IntPtr h);
 [DllImport("kernel32.dll")] public static extern bool DeviceIoControl(IntPtr h,uint c,IntPtr i,uint il,IntPtr o,uint ol,out uint r,IntPtr ov);
 public static bool RD(IntPtr h,uint pid,ulong a,byte[] d,int sz){int tot=24+sz;IntPtr b=Marshal.AllocHGlobal(tot);for(int k=0;k<tot;k++)Marshal.WriteByte(b,k,0);Marshal.WriteInt32(b,0,(int)pid);Marshal.WriteInt64(b,8,(long)a);Marshal.WriteInt64(b,16,(long)sz);uint r=0;bool ok=DeviceIoControl(h,0x222004,b,(uint)tot,b,(uint)tot,out r,IntPtr.Zero);if(ok&&r>=24+sz)Marshal.Copy(IntPtr.Add(b,24),d,0,sz);Marshal.FreeHGlobal(b);return ok&&r>=24+sz;}
 public static uint R32(IntPtr h,uint pid,ulong a){byte[] b=new byte[4];return RD(h,pid,a,b,4)?BitConverter.ToUInt32(b,0):0xFFFFFFFF;}
 public static ulong MOD(IntPtr h,uint pid,string name){int tot=8+256+16;IntPtr b=Marshal.AllocHGlobal(tot);for(int k=0;k<tot;k++)Marshal.WriteByte(b,k,0);Marshal.WriteInt32(b,0,(int)pid);for(int k=0;k<name.Length;k++)Marshal.WriteInt16(b,8+k*2,(short)name[k]);uint r=0;bool ok=DeviceIoControl(h,0x22200C,b,(uint)tot,b,(uint)tot,out r,IntPtr.Zero);ulong bb=0;if(ok&&r>=152)bb=(ulong)Marshal.ReadInt64(b,136);Marshal.FreeHGlobal(b);return bb;}
 public static string STR(IntPtr h,uint pid,ulong a,int max){byte[] b=new byte[max];if(!RD(h,pid,a,b,max))return "<okunamadi>";string s="";for(int i=0;i<max;i++){if(b[i]==0)break;if(b[i]>=32&&b[i]<127)s+=(char)b[i];else{s+='.';} }return s;}
}
'@
Add-Type $src
$h=[ZH]::CreateFileW('\\.\GLOBALROOT\Device\zuladrv2',3221225472,0,[IntPtr]::Zero,3,0,[IntPtr]::Zero)
if($h -eq [IntPtr]::Zero -or $h -eq [IntPtr](-1)){'DRV HATA';exit 1}

$target=0; $base=0
foreach($tp in (Get-Process zula -ErrorAction SilentlyContinue | Sort-Object Id)){
  $b=[ZH]::MOD($h,[uint32]$tp.Id,'acknex.dll')
  if($b -gt 0){ $target=$tp.Id; $base=$b; break }
}
if($target -eq 0){ 'HICBIR zula surecinde acknex yok (oyun kapali)'; [ZH]::CloseHandle($h)|Out-Null; exit 2 }
"PID=$target  acknexBase=0x{0:X8}" -f $base

$ev = $base + 0x251770
$matView = [ZH]::R32($h,[uint32]$target,[uint64]($ev+0xA04))
$matProj = [ZH]::R32($h,[uint32]$target,[uint64]($ev+0xA0C))
$pd3d    = [ZH]::R32($h,[uint32]$target,[uint64]($ev+0xA9C))
"EV=0x{0:X8} matView=0x{1:X8} matProj=0x{2:X8} pd3ddev=0x{3:X8}" -f $ev,$matView,$matProj,$pd3d

# Head aday offsetleri: bizim kod (shift'li) ve dump (shift'siz)
$cand = @{
 'kod 0x274064' = 0x274064
 'dump 0x265E6C (shiftli=0x274064)' = 0x265E6C
 'dumprva+0xE1F8' = (0x265E6C + 0xE1F8)
}
foreach($k in $cand.Keys){
  $slot = $base + [uint64]$cand[$k]
  $first = [ZH]::R32($h,[uint32]$target,[uint64]$slot)
  "--- HEAD aday [$k] slot=0x{0:X8} -> ilk=0x{1:X8}" -f $slot,$first
  if($first -gt 0x10000 -and $first -lt 0x7FFFFFFF){
    $seen=@{}
    $cur=[uint64]$first
    for($i=0;$i -lt $Walk;$i++){
      if($cur -lt 0x10000 -or $cur -gt 0x7FFFFFFF){ "   [$i] cur=0x{0:X8} GECERSIZ" -f $cur; break }
      if($seen.ContainsKey([string]$cur)){ "   [$i] cur=0x{0:X8} HALKA (loop)" -f $cur; break }
      $seen[[string]$cur]=1
      $n0C = [ZH]::R32($h,[uint32]$target,[uint64]($cur+0x0C))
      $n08 = [ZH]::R32($h,[uint32]$target,[uint64]($cur+0x08))
      $n26 = [ZH]::R32($h,[uint32]$target,[uint64]($cur+0x260))
      $n34 = [ZH]::R32($h,[uint32]$target,[uint64]($cur+0x34))
      $nx  = [ZH]::R32($h,[uint32]$target,[uint64]($cur+0x04))
      if($i -lt 6){ "   [{0}] node=0x{1:X8} next=0x{2:X8} +08=0x{3:X8} +0C=0x{4:X8} +260=0x{5:X8} +34=0x{6:X8}" -f $i,$cur,$nx,$n08,$n0C,$n26,$n34 }
      $cur=[uint64]$nx
    }
  }
}
[ZH]::CloseHandle($h)|Out-Null
