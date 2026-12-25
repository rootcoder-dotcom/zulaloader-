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
foreach($dev in @('\\.\GLOBALROOT\Device\zuladrv2','\\.\zuladrv2','\\.\GLOBALROOT\Device\zuladrv','\\.\zuladrv')){
  $try=[ZD]::CreateFileW($dev,3221225472,0,[IntPtr]::Zero,3,0,[IntPtr]::Zero)
  if($try -ne [IntPtr](-1) -and $try -ne [IntPtr]::Zero){ $h=$try; "DEV OK: $dev"; break }
}
if($h -eq [IntPtr]::Zero){'DRV OPEN HATA';exit 1}
$mod=[ZD]::Module($h,$GamePid,'acknex.dll'); $mod
$base=[uint64]0
if($mod -match 'base=0x([0-9A-Fa-f]+)'){ $base=[uint64]('0x'+$Matches[1]) }
"BASE=0x{0:X8}  PID={1}" -f $base,$GamePid
"--- arena min/max (doc +0x265E70/74 ve +0xE1F8) ---"
"min@0x265E70=0x{0:X8} max@0x265E74=0x{1:X8}" -f ([ZD]::R32($h,$GamePid,$base+0x265E70)),([ZD]::R32($h,$GamePid,$base+0x265E74))
"min@0x274068=0x{0:X8} max@0x27406C=0x{1:X8}" -f ([ZD]::R32($h,$GamePid,$base+0x274068)),([ZD]::R32($h,$GamePid,$base+0x27406C))
"--- slot taramasi (node=*(slot); v0C=node+0x0C; v34=node+0x34) ---"
$slots=@(0x265E6C,0x274064,0x271E6C,0x280064,0x26B03C,0x25209C,0x260000)
foreach($s in $slots){
  $a=$base+[uint64]$s
  $node=[uint64]([ZD]::R32($h,$GamePid,$a))
  $v0C=[ZD]::R32($h,$GamePid,$node+0x0C)
  $v34=[ZD]::R32($h,$GamePid,$node+0x34)
  $u16=[math]::Floor([double]$v34/65536.0)
  $ok0C = ($v0C -ge 0x37F00000 -and $v0C -le 0x38000000)
  $ok34 = ($u16 -eq 0x0400)
  "slot+0x{0:X6} addr=0x{1:X8} node=0x{2:X8} v0C=0x{3:X8}[{4}] v34=0x{5:X8}[{6}]" -f $s,$a,$node,$v0C,$ok0C,$v34,$ok34
}
"--- halka yurume testi (slot -> *slot -> +0x04 ...) ---"
foreach($s in @(0x265E6C,0x274064,0x26B03C,0x260000)){
  $node=[uint64]([ZD]::R32($h,$GamePid,$base+[uint64]$s))
  $first=$node; $cur=$node; $n=0; $closed=$false
  while($cur -ne 0 -and $n -lt 600){
    if($cur -eq $first -and $n -gt 0){ $closed=$true; break }
    $n++
    $cur=[uint64]([ZD]::R32($h,$GamePid,$cur+0x04))
  }
  "slot+0x{0:X6}: ilk=0x{1:X8} yurunen={2} kapandi={3}" -f $s,$first,$n,$closed
}
[ZD]::CloseHandle($h)|Out-Null
