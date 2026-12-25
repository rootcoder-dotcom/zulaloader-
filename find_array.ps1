param([uint32]$GamePid = 28652, [uint64]$Base = 0x61240000,
      [uint32]$ArenaMin = 0x1627B7A8, [uint32]$ArenaMax = 0x1867C468)

$src = @'
using System;
using System.Runtime.InteropServices;
public static class ZA2 {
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
  public static uint R32(IntPtr h, uint pid, ulong addr) {
    byte[] b=new byte[4]; return Read(h,pid,addr,b,4)?BitConverter.ToUInt32(b,0):0;
  }
}
'@
Add-Type -TypeDefinition $src
$h=[ZA2]::Open()
if($h -eq [IntPtr](-1)){ 'DRV HATA'; exit 1 }

$chunk=0x10000; $buf=New-Object byte[] $chunk
$cands=New-Object System.Collections.Generic.List[string]
for($off=0x1C8000; $off -lt 0x5DA000; $off+=$chunk) {
  $n=[Math]::Min($chunk,0x5DA000-$off)
  if(-not [ZA2]::Read($h,$GamePid,$Base+$off,$buf,$n)){ continue }
  $lim=$n-0x513-64
  for($i=0;$i -le $lim;$i+=4){
    $inArena=0
    for($k=0;$k -lt 16;$k++){
      $p=[BitConverter]::ToUInt32($buf,$i+0x513+$k*4)
      if($p -ge $ArenaMin -and $p -lt $ArenaMax){ $inArena++ }
    }
    if($inArena -lt 6){ continue }
    $valid=0; $sample=@()
    for($k=0;$k -lt 16;$k++){
      $ent=[BitConverter]::ToUInt32($buf,$i+0x513+$k*4)
      if($ent -lt $ArenaMin -or $ent -ge $ArenaMax){ continue }
      $model=[ZA2]::R32($h,$GamePid,$ent+0xC)
      if($model -ne 0){
        $valid++
        if($sample.Count -lt 4){ $sample += ('[{0}] e=0x{1:X8} m=0x{2:X8} +10=0x{3:X8} +34=0x{4:X8}' -f $k,$ent,$model,[ZA2]::R32($h,$GamePid,$ent+0x10),[ZA2]::R32($h,$GamePid,$ent+0x34)) }
      }
    }
    if($valid -ge 2){
      $addr=$Base+$off+$i
      $cands.Add(('addr=0x{0:X8} rva=0x{1:X8} inArena={2} model_ok={3} | {4}' -f $addr,($off+$i),$inArena,$valid,($sample -join ' ; ')))
    }
  }
}
"cands=$($cands.Count)"
$cands | Select-Object -First 30
[ZA2]::CloseHandle($h)|Out-Null
