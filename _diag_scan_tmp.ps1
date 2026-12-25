param([uint32]$GamePid = 13500)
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
  public static string Module(IntPtr h, uint pid, string name) {
    int total = 8 + 128 + 16; IntPtr buf = Marshal.AllocHGlobal(total);
    for(int i=0;i<total;i++) Marshal.WriteByte(buf,i,0);
    Marshal.WriteInt32(buf,0,(int)pid);
    for(int i=0;i<name.Length;i++) Marshal.WriteInt16(buf,8+i*2,(short)name[i]);
    uint ret=0; bool ok=DeviceIoControl(h,0x22200C,buf,(uint)total,buf,(uint)total,out ret,IntPtr.Zero);
    ulong b=0,s=0; if(ok&&ret>=152){b=(ulong)Marshal.ReadInt64(buf,136);s=(ulong)Marshal.ReadInt64(buf,144);}
    Marshal.FreeHGlobal(buf);
    return string.Format("ok={0} base=0x{1:X8} size=0x{2:X8}",ok,b,s);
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
$base=[uint64]0x61AD0000
$pd3=[ZD]::R32($h,$GamePid,$base+0x251770+0xA9C)
"BASE=0x{0:X8} pd3ddev=0x{1:X8}" -f $base,$pd3

function Test-Node([uint32]$node){
  if($node -lt 0x10000){ return $false }
  $v0C=[ZD]::R32($h,$GamePid,[uint64]$node+0x0C)
  $v34=[ZD]::R32($h,$GamePid,[uint64]$node+0x34)
  $u16=[math]::Floor([double]$v34/65536.0)
  return (($v0C -ge 0x37F00000) -and ($v0C -le 0x38000000) -and ($u16 -eq 0x0400))
}
function Walk([uint32]$first){
  $cur=[uint64]$first; $n=0
  while($cur -ne 0 -and $n -lt 400){
    $nx=[ZD]::R32($h,$GamePid,$cur+0x04)
    if($nx -eq 0){ break }
    $cur=[uint64]$nx; $n++
    if($cur -eq [uint64]$first){ break }
  }
  return $n
}

# .data bolumunu tara: base+0x208000 .. base+0x2A0000
$lo=[uint64]0x208000; $hi=[uint64]0x2A0000
$chunk=0x10000
$found=0
for($o=$lo; $o -lt $hi; $o+=$chunk){
  $buf=New-Object byte[] $chunk
  if(-not [ZD]::Read($h,$GamePid,$base+$o,$buf,$chunk)){ continue }
  for($i=0;$i -lt $chunk;$i+=4){
    $v=[BitConverter]::ToUInt32($buf,$i)
    if($v -lt 0x10000 -or $v -gt 0x7FFFFFFF){ continue }
    if($v -ge $base -and $v -lt ($base+0xA4C000)){ continue }  # modul ici pointer degil (heap dugum beklenir)
    if(Test-Node $v){
      $wl=Walk $v
      if($wl -ge 10){
        $slot=$base+$o+$i
        "ADAY slot=0x{0:X8} (+0x{1:X6}) -> node=0x{2:X8} halka={3}" -f $slot,($o+$i),$v,$wl
        $found++
      }
    }
  }
}
"TOPLAM aday=$found"
[ZD]::CloseHandle($h)|Out-Null
