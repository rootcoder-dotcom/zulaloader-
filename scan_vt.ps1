param([uint32]$GamePid = 28652, [uint64]$D3D = 0x66E60000, [uint32]$D3DSz = 0x00179000)
$src = @'
using System;
using System.Runtime.InteropServices;
public static class ZV {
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
}
'@
Add-Type -TypeDefinition $src
$h=[ZV]::Open()
$lo=[uint64]$D3D; $hi=$lo+$D3DSz
$chunk=0x10000; $buf=New-Object byte[] $chunk
$hits=New-Object System.Collections.Generic.List[string]
for($off=0; $off -lt $D3DSz; $off+=$chunk){
  $n=[Math]::Min($chunk,$D3DSz-$off)
  if(-not [ZV]::Read($h,$GamePid,$lo+$off,$buf,$n)){ continue }
  for($i=0; $i -le $n-120; $i+=4){
    $ok=$true
    for($k=0;$k -lt 30;$k++){
      $v=[BitConverter]::ToUInt32($buf,$i+$k*4)
      if($v -lt $lo -or $v -ge $hi){ $ok=$false; break }
    }
    if($ok){ $hits.Add(('vt=0x{0:X8}' -f ($lo+$off+$i))) }
  }
}
"VT hits=$($hits.Count)"
$hits | Select-Object -First 40
[ZV]::CloseHandle($h)|Out-Null
