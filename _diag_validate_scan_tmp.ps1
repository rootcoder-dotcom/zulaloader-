$src = @'
using System;using System.Runtime.InteropServices;
public static class ZH {
 [DllImport("kernel32.dll",CharSet=CharSet.Unicode,SetLastError=true)] public static extern IntPtr CreateFileW(string n,uint a,uint s,IntPtr x,uint d,uint f,IntPtr t);
 [DllImport("kernel32.dll")] public static extern bool CloseHandle(IntPtr h);
 [DllImport("kernel32.dll")] public static extern bool DeviceIoControl(IntPtr h,uint c,IntPtr i,uint il,IntPtr o,uint ol,out uint r,IntPtr ov);
 public static bool RD(IntPtr h,uint pid,ulong a,byte[] d,int sz){int tot=24+sz;IntPtr b=Marshal.AllocHGlobal(tot);for(int k=0;k<tot;k++)Marshal.WriteByte(b,k,0);Marshal.WriteInt32(b,0,(int)pid);Marshal.WriteInt64(b,8,(long)a);Marshal.WriteInt64(b,16,(long)sz);uint r=0;bool ok=DeviceIoControl(h,0x222004,b,(uint)tot,b,(uint)tot,out r,IntPtr.Zero);if(ok&&r>=24+sz)Marshal.Copy(IntPtr.Add(b,24),d,0,sz);Marshal.FreeHGlobal(b);return ok&&r>=24+sz;}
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

$lo = $base + 0x262064
$hi = $base + 0x286064
$CH = 0x4000
$map = @{}   # slotString -> value V
for([uint64]$a=$lo; $a -lt $hi; $a += $CH){
  $sz=[int][Math]::Min($CH, $hi-$a)
  $buf=New-Object byte[] $sz
  if(-not [ZH]::RD($h,[uint32]$target,$a,$buf,$sz)){ continue }
  for($i=0;$i+4 -le $sz;$i+=4){
    $v=[BitConverter]::ToUInt32($buf,$i)
    if($v -gt 0x10000 -and $v -lt 0x7FFFFFFF){
      $map[[string]($a+$i)]=$v
    }
  }
}
"slot sayisi (gecerli isaretci iceren)=$($map.Count)"

# benzersiz V -> dugum bayraklari
$uniq=@{}
foreach($k in $map.Keys){ $v=$map[$k]; if(-not $uniq.ContainsKey([string]$v)){ $uniq[[string]$v]=$true } }
"benzersiz V=$($uniq.Count)"

$nodeOk=@{}
foreach($vs in $uniq.Keys){
  $v=[uint64]$vs
  $b1=New-Object byte[] 4; $b2=New-Object byte[] 4
  if(-not [ZH]::RD($h,[uint32]$target,[uint64]($v+0x0C),$b1,4)){ continue }
  if(-not [ZH]::RD($h,[uint32]$target,[uint64]($v+0x34),$b2,4)){ continue }
  $v0C=[BitConverter]::ToUInt32($b1,0)
  $v34=[BitConverter]::ToUInt32($b2,0)
  $ok = ($v0C -ge 0x37F00000 -and $v0C -lt 0x38100000 -and (($v34 -band 0xFFFF0000) -eq 0x04000000))
  $nodeOk[$vs]=$ok
}

"--- YENI validator (0x37F00000..0x38100000) gecen slotlar ---"
$hit=0
foreach($k in ($map.Keys | Sort-Object { [uint64]$_ })){
  $v=$map[$k]
  if($nodeOk[[string]$v]){
    $off=[uint64]$k - $base
    "  slot=0x{0:X8} (base+0x{1:X}) -> node=0x{2:X8}" -f ([uint64]$k),$off,$v
    $hit++
  }
}
"toplam gecen slot=$hit"
[ZH]::CloseHandle($h)|Out-Null
