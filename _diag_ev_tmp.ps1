param([uint32]$GamePid = 13500, [uint64]$Base = 0x61AD0000)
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
}
'@
Add-Type $src
$h=[IntPtr]::Zero
foreach($dev in @('\\.\GLOBALROOT\Device\zuladrv2','\\.\zuladrv2')){
  $try=[ZD]::CreateFileW($dev,3221225472,0,[IntPtr]::Zero,3,0,[IntPtr]::Zero)
  if($try -ne [IntPtr](-1) -and $try -ne [IntPtr]::Zero){ $h=$try; break }
}
if($h -eq [IntPtr]::Zero){'DRV OPEN HATA';exit 1}

"=== EV @ base+0x251770 (+0x900..+0xAC0) sifirdan farkli ==="
$ev=$Base+0x251770
foreach($off in @(0x918,0x9B4,0x9C8,0xA00,0xA04,0xA08,0xA0C,0xA10,0xA14,0xA18,0xA98,0xA9C,0xAA0)){
  "  EV+0x{0:X3} = 0x{1:X8}" -f $off,([ZD]::R32($h,$GamePid,$ev+$off))
}
"=== doc EV @ base+0x243578 (+0x900..+0xAC0) ==="
$dev2=$Base+0x243578
foreach($off in @(0x918,0xA04,0xA0C,0xA98,0xA9C,0xAA0)){
  "  dEV+0x{0:X3} = 0x{1:X8}" -f $off,([ZD]::R32($h,$GamePid,$dev2+$off))
}

function IsHeap([uint32]$v){
  if($v -lt 0x10000 -or $v -gt 0x7FFFFFFF){ return $false }
  if($v -ge $Base -and $v -lt ($Base+0xA4C000)){ return $false }
  return $true
}
# zincir tabanli halka testi: node+0x04 pointer zinciri
function ChainLen([uint32]$first){
  $cur=[uint64]$first; $n=0
  while($cur -ne 0 -and $n -lt 600){
    $nx=[ZD]::R32($h,$GamePid,$cur+0x04)
    if($nx -eq 0){ break }
    if(-not (IsHeap $nx)){ break }
    $cur=[uint64]$nx; $n++
    if($cur -eq [uint64]$first){ break }
  }
  return $n
}
"=== .data zincir tabanli halka taramasi (base+0x208000..0x2A0000) ==="
$lo=[uint64]0x208000; $hi=[uint64]0x2A0000; $chunk=0x10000; $found=0
for($o=$lo; $o -lt $hi; $o+=$chunk){
  $buf=New-Object byte[] $chunk
  if(-not [ZD]::Read($h,$GamePid,$Base+$o,$buf,$chunk)){ continue }
  for($i=0;$i -lt $chunk;$i+=4){
    $v=[BitConverter]::ToUInt32($buf,$i)
    if(-not (IsHeap $v)){ continue }
    $wl=ChainLen $v
    if($wl -ge 30){
      $slot=$Base+$o+$i
      "  slot=0x{0:X8} (+0x{1:X6}) node=0x{2:X8} halka={3}" -f $slot,($o+$i),$v,$wl
      $found++
    }
  }
}
"TOPLAM zincir aday=$found"
[ZD]::CloseHandle($h)|Out-Null
