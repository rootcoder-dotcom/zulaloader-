param([int]$N = 400)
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
"PID=$target base=0x{0:X8}" -f $base

# R2b'nin buldugu/muhtemel slot: base+0x271F50. Onunla basla, baska slotlari da dene.
$seeds = 0x271F50,0x271F4C,0x271F54,0x274064
foreach($sd in $seeds){
  $slot = $base + $sd
  $first = [ZH]::R32($h,[uint32]$target,[uint64]$slot)
  "=== seed base+0x{0:X} (0x{1:X8}) ilk=0x{2:X8} ===" -f $sd,$slot,$first
  if($first -lt 0x10000 -or $first -gt 0x7FFFFFFF){ "  GECERSIZ ilk"; continue }

  $seen=@{}
  $cur=[uint64]$first
  $min0C=[uint64]::MaxValue; $max0C=0
  $min26=[uint64]::MaxValue; $max26=0
  $cnt=0; $ok34=0; $loop=$false
  for($i=0;$i -lt $N;$i++){
    if($cur -lt 0x10000 -or $cur -gt 0x7FFFFFFF){ break }
    if($seen.ContainsKey([string]$cur)){ $loop=$true; break }
    $seen[[string]$cur]=1
    $v0C=[ZH]::R32($h,[uint32]$target,[uint64]($cur+0x0C))
    $v26=[ZH]::R32($h,[uint32]$target,[uint64]($cur+0x260))
    $v34=[ZH]::R32($h,[uint32]$target,[uint64]($cur+0x34))
    if($v0C -ne 0xFFFFFFFF -and $v0C -gt 0x10000){ if($v0C -lt $min0C){$min0C=$v0C}; if($v0C -gt $max0C){$max0C=$v0C} }
    if($v26 -ne 0xFFFFFFFF -and $v26 -gt 0x10000){ if($v26 -lt $min26){$min26=$v26}; if($v26 -gt $max26){$max26=$v26} }
    if(($v34 -band 0xFFFF0000) -eq 0x04000000){ $ok34++ }
    $cnt++
    $cur=[uint64]([ZH]::R32($h,[uint32]$target,[uint64]($cur+0x04)))
  }
  "  yurunen=$cnt  loop=$loop  +34ok=$ok34"
  if($min0C -lt [uint64]::MaxValue){ "  +0xC min=0x{0:X8} max=0x{1:X8}" -f $min0C,$max0C }
  if($min26 -lt [uint64]::MaxValue){ "  +0x260 min=0x{0:X8} max=0x{1:X8}" -f $min26,$max26 }
  "  MEVCUT validator(0x37F00000..0x38000000) uyari: " + (($min0C -ge 0x37F00000 -and $max0C -le 0x38000000))
  "  ONERILEN (0x38000000..0x38100000) uyari: " + (($min0C -ge 0x38000000 -and $max0C -lt 0x38100000))
}
[ZH]::CloseHandle($h)|Out-Null
