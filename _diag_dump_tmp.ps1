param([int]$Walk = 30)
$src = @'
using System;using System.Runtime.InteropServices;
public static class ZH {
 [DllImport("kernel32.dll",CharSet=CharSet.Unicode,SetLastError=true)] public static extern IntPtr CreateFileW(string n,uint a,uint s,IntPtr x,uint d,uint f,IntPtr t);
 [DllImport("kernel32.dll")] public static extern bool CloseHandle(IntPtr h);
 [DllImport("kernel32.dll")] public static extern bool DeviceIoControl(IntPtr h,uint c,IntPtr i,uint il,IntPtr o,uint ol,out uint r,IntPtr ov);
 public static bool RD(IntPtr h,uint pid,ulong a,byte[] d,int sz){int tot=24+sz;IntPtr b=Marshal.AllocHGlobal(tot);for(int k=0;k<tot;k++)Marshal.WriteByte(b,k,0);Marshal.WriteInt32(b,0,(int)pid);Marshal.WriteInt64(b,8,(long)a);Marshal.WriteInt64(b,16,(long)sz);uint r=0;bool ok=DeviceIoControl(h,0x222004,b,(uint)tot,b,(uint)tot,out r,IntPtr.Zero);if(ok&&r>=24+sz)Marshal.Copy(IntPtr.Add(b,24),d,0,sz);Marshal.FreeHGlobal(b);return ok&&r>=24+sz;}
 public static uint R32(IntPtr h,uint pid,ulong a){byte[] b=new byte[4];return RD(h,pid,a,b,4)?BitConverter.ToUInt32(b,0):0xFFFFFFFF;}
 public static ulong MOD(IntPtr h,uint pid,string name){int tot=8+256+16;IntPtr b=Marshal.AllocHGlobal(tot);for(int k=0;k<tot;k++)Marshal.WriteByte(b,k,0);Marshal.WriteInt32(b,0,(int)pid);for(int k=0;k<name.Length;k++)Marshal.WriteInt16(b,8+k*2,(short)name[k]);uint r=0;bool ok=DeviceIoControl(h,0x22200C,b,(uint)tot,b,(uint)tot,out r,IntPtr.Zero);ulong bb=0;if(ok&&r>=152)bb=(ulong)Marshal.ReadInt64(b,136);Marshal.FreeHGlobal(b);return bb;}
}
'@
Add-Type $src
$h=[ZH]::CreateFileW('\\.\GLOBALROOT\Device\zuladrv2',3221225472,0,[IntPtr]::Zero,3,0,[IntPtr]::Zero)
if($h -eq [IntPtr]::Zero -or $h -eq [IntPtr](-1)){'DRV HATA';exit 1}
$target=0;$base=0
foreach($tp in (Get-Process zula -ErrorAction SilentlyContinue|Sort-Object Id)){ $b=[ZH]::MOD($h,[uint32]$tp.Id,'acknex.dll'); if($b -gt 0){$target=$tp.Id;$base=$b;break} }
if($target -eq 0){'oyun yok';exit 2}
"PID=$target base=0x{0:X8}  Walk=$Walk" -f $base

function Dump([uint64]$addr,[int]$n){
  $buf=New-Object byte[] $n
  if(-not [ZH]::RD($h,[uint32]$target,$addr,$buf,$n)){ "  <okunamadi 0x{0:X8}>" -f $addr; return }
  for($r=0;$r -lt $n;$r+=16){
    $line="  +{0:X4}: " -f $r
    for($c=0;$c -lt 16;$c++){ $line += "{0:X2} " -f $buf[$r+$c] }
    $line += " | "
    for($c=0;$c -lt 16;$c++){ $ch=$buf[$r+$c]; if($ch -ge 32 -and $ch -lt 127){$line+=[char]$ch}else{$line+='.'} }
    $line
  }
}

function Walk([uint64]$first,[int]$n){
  $seen=@{}
  $cur=$first
  for($i=0;$i -lt $n;$i++){
    if($cur -lt 0x10000 -or $cur -gt 0x7FFFFFFF){ "   [$i] cur=0x{0:X8} GECERSIZ" -f $cur; break }
    if($seen.ContainsKey([string]$cur)){ "   [$i] cur=0x{0:X8} HALKA" -f $cur; break }
    $seen[[string]$cur]=1
    $nx=[ZH]::R32($h,[uint32]$target,[uint64]($cur+0x04))
    $n08=[ZH]::R32($h,[uint32]$target,[uint64]($cur+0x08))
    $n0C=[ZH]::R32($h,[uint32]$target,[uint64]($cur+0x0C))
    $n26=[ZH]::R32($h,[uint32]$target,[uint64]($cur+0x260))
    $n34=[ZH]::R32($h,[uint32]$target,[uint64]($cur+0x34))
    if($i -lt 8){ "   [{0}] node=0x{1:X8} next=0x{2:X8} +08=0x{3:X8} +0C=0x{4:X8} +260=0x{5:X8} +34=0x{6:X8}" -f $i,$cur,$nx,$n08,$n0C,$n26,$n34 }
    $cur=[uint64]$nx
  }
}

foreach($off in 0x271B90,0x271F50,0x274064){
  "=== slot base+0x{0:X} (0x{1:X8}) ===" -f $off,($base+$off)
  Dump ([uint64]($base+$off)) 0x40
}

"=== R2b adayi 0x271F50 zinciri ==="
$f=[ZH]::R32($h,[uint32]$target,[uint64]($base+0x271F50))
"  ilk=0x{0:X8}" -f $f
if($f -gt 0x10000 -and $f -lt 0x7FFFFFFF){ Walk ([uint64]$f) $Walk }

[ZH]::CloseHandle($h)|Out-Null
