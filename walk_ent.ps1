param([uint32]$GamePid = 28652, [uint64]$Base = 0x61240000)
$src = @'
using System;
using System.Runtime.InteropServices;
public static class ZW {
  [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)]
  public static extern IntPtr CreateFileW(string name, uint access, uint share, IntPtr sec, uint disp, uint flags, IntPtr tmpl);
  [DllImport("kernel32.dll")] public static extern bool CloseHandle(IntPtr h);
  [DllImport("kernel32.dll")] public static extern bool DeviceIoControl(IntPtr h, uint code, IntPtr inbuf, uint inlen, IntPtr outbuf, uint outlen, out uint ret, IntPtr ovl);
  public static IntPtr Open() { return CreateFileW(@"\\.\GLOBALROOT\Device\zuladrv2", 3221225472, 0, IntPtr.Zero, 3, 0, IntPtr.Zero); }
  public static bool Read(IntPtr h, uint pid, ulong addr, byte[] dst, int size) {
    int total = 24 + size; IntPtr buf = Marshal.AllocHGlobal(total);
    for(int i=0;i<total;i++) Marshal.WriteByte(buf,i,0);
    Marshal.WriteInt32(buf,0,(int)pid); Marshal.WriteInt64(buf,8,(long)addr); Marshal.WriteInt64(buf,16,(long)size);
    uint ret=0; bool ok=DeviceIoControl(h,0x222004,buf,(uint)total,buf,(uint)total,out ret,IntPtr.Zero);
    if(ok && ret>=24+size) Marshal.Copy(IntPtr.Add(buf,24),dst,0,size);
    Marshal.FreeHGlobal(buf); return ok && ret>=24+size;
  }
  public static uint R32(IntPtr h, uint pid, ulong addr) { byte[] b=new byte[4]; return Read(h,pid,addr,b,4)?BitConverter.ToUInt32(b,0):0; }
}
'@
Add-Type -TypeDefinition $src
$h=[ZW]::Open()
$base=[uint64]$Base
$head=[ZW]::R32($h,$GamePid,$base+0x273E80)
$amin=[ZW]::R32($h,$GamePid,$base+0x273E84)
$amax=[ZW]::R32($h,$GamePid,$base+0x273E88)
"arena=0x{0:X8}..0x{1:X8} head=0x{2:X8}" -f $amin,$amax,$head
$hist=@{}
$n=$head; $ents=0; $players=0
for($i=0;$i -lt 20000 -and $n -ge $amin -and $n -lt $amax;$i++){
  $v=[ZW]::R32($h,$GamePid,$n)
  $cls=($v -shr 24)
  $k=('0x{0:X2}' -f $cls)
  if($hist.ContainsKey($k)){$hist[$k]++}else{$hist[$k]=1}
  $next=[ZW]::R32($h,$GamePid,$n+4)
  if($cls -eq 4 -or $cls -eq 5){
    $ents++
    if($ents -le 12){
      $m=[ZW]::R32($h,$GamePid,$n+0xC)
      $p0=[ZW]::R32($h,$GamePid,$n+0x10)
      $p1=[ZW]::R32($h,$GamePid,$n+0x14)
      $p2=[ZW]::R32($h,$GamePid,$n+0x18)
      $fl=[ZW]::R32($h,$GamePid,$n+0x34)
      "  ENT node=0x{0:X8} cls=0x{1:X2} model=0x{2:X8} pos=({3},{4},{5}) flags=0x{6:X8}" -f $n,$cls,$m,$p0,$p1,$p2,$fl
    }
  }
  if($next -eq 0){ break }
  $n=$next
}
"walked=$i ent_cls45=$ents"
$hist.GetEnumerator() | Sort-Object Name | ForEach-Object { "  cls {0} : {1}" -f $_.Name,$_.Value }
[ZW]::CloseHandle($h)|Out-Null
