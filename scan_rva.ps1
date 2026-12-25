param([uint32]$GamePid = 28652, [uint64]$Base = 0x61240000, [uint64]$D3D = 0x66E60000, [uint32]$D3DSz = 0x00179000)

$src = @'
using System;
using System.Runtime.InteropServices;
public static class ZS {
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
  public static uint Read32(IntPtr h, uint pid, ulong addr) {
    byte[] b = new byte[4];
    return Read(h,pid,addr,b,4) ? BitConverter.ToUInt32(b,0) : 0;
  }
}
'@
Add-Type -TypeDefinition $src
$h = [ZS]::Open()
if ($h -eq [IntPtr](-1) -or $h -eq [IntPtr]::Zero) { 'DRV OPEN HATA'; exit 1 }

$chunk = 0x10000
$buf = New-Object byte[] $chunk
$d3dLo = [uint64]$D3D; $d3dHi = $d3dLo + $D3DSz
$devCands = New-Object System.Collections.Generic.List[string]
$ptrHist = @{}

# .data
for($off=0x224000; $off -lt 0x5DA000; $off += $chunk) {
    $n = [Math]::Min($chunk, 0x5DA000 - $off)
    if (-not [ZS]::Read($h,$GamePid,$Base+$off,$buf,$n)) { continue }
    for($i=0; $i -le $n-4; $i+=4) {
        $p = [BitConverter]::ToUInt32($buf,$i)
        if ($p -lt 0x10000 -or $p -gt 0x7FFFFFFF) { continue }
        if ($p -ge $Base -and $p -lt ($Base + 0xA4C000)) { continue }
        $bucket = ('0x{0:X1}' -f ($p -shr 28))
        if ($ptrHist.ContainsKey($bucket)) { $ptrHist[$bucket]++ } else { $ptrHist[$bucket]=1 }
        # vtable pointer check: read first dword at candidate object
        $vt = [ZS]::Read32($h,$GamePid,$p)
        if ($vt -ge $d3dLo -and $vt -lt $d3dHi) {
            # check vtable[0], [16], [17] inside d3d9.dll
            $v0 = [ZS]::Read32($h,$GamePid,$vt)
            $v16 = [ZS]::Read32($h,$GamePid,$vt+16*4)
            $v17 = [ZS]::Read32($h,$GamePid,$vt+17*4)
            if ($v0 -ge $d3dLo -and $v0 -lt $d3dHi -and $v16 -ge $d3dLo -and $v16 -lt $d3dHi -and $v17 -ge $d3dLo -and $v17 -lt $d3dHi) {
                $devCands.Add(('RVA=0x{0:X8} p=0x{1:X8} vt=0x{2:X8} v0=0x{3:X8} v16=0x{4:X8} v17=0x{5:X8}' -f ($off+$i),$p,$vt,$v0,$v16,$v17))
            }
        }
    }
}
"--- ptr histogram ---"
$ptrHist.GetEnumerator() | Sort-Object Name | ForEach-Object { "  {0} : {1}" -f $_.Name, $_.Value }
"--- D3D device pointer candidates: $($devCands.Count) ---"
$devCands | Select-Object -First 40
[ZS]::CloseHandle($h) | Out-Null
