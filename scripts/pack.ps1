# Builds the launcher as players get it: out\Marrow, with Marrow.exe, its fonts, pictures and what
# the registry held on the day. The compiler makes console programs without an icon, so both are
# put right here.
param([string]$To = "$PSScriptRoot\..\out\Marrow")
$ErrorActionPreference = 'Stop'
$root = Resolve-Path "$PSScriptRoot\.."; Push-Location $root
try {
    . .\scripts\env.ps1
    New-Item out -ItemType Directory -Force | Out-Null
    $said = .\scripts\one.ps1 blood build launcher.main --release -o out\marrow.exe
    if ($LASTEXITCODE) { $said; throw 'the build failed' }
    $said | select -Last 1
    New-Item $To -ItemType Directory -Force | Out-Null
    foreach ($d in 'art', 'fonts') { if (Test-Path "$To\$d") { Remove-Item "$To\$d" -Recurse -Force }; Copy-Item "launcher\$d" "$To\$d" -Recurse }
    Copy-Item launcher\catalogue.json, LICENSE, THIRD_PARTY_NOTICES.md $To -Force
    $exe = "$To\Marrow.exe"
    $b = [IO.File]::ReadAllBytes("$root\out\marrow.exe")
    $pe = [BitConverter]::ToInt32($b, 0x3c)
    if ([BitConverter]::ToUInt16($b, $pe + 92) -ne 3) { throw 'not a console program, so this script is out of date' }
    $b[$pe + 92] = 2
    [IO.File]::WriteAllBytes($exe, $b)
    Add-Type -EA SilentlyContinue @"
using System; using System.IO; using System.Runtime.InteropServices;
public class Stamp {
 [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)] static extern IntPtr BeginUpdateResource(string f, bool d);
 [DllImport("kernel32.dll", SetLastError=true)] static extern bool UpdateResource(IntPtr h, IntPtr type, IntPtr name, ushort lang, byte[] data, uint n);
 [DllImport("kernel32.dll", SetLastError=true)] static extern bool EndUpdateResource(IntPtr h, bool drop);
 public static void Icon(string exe, string ico) {
  var i = File.ReadAllBytes(ico); int n = BitConverter.ToUInt16(i, 4);
  var g = new MemoryStream(); g.Write(i, 0, 6); var h = BeginUpdateResource(exe, false);
  if (h == IntPtr.Zero) throw new Exception("open " + Marshal.GetLastWin32Error());
  for (int k = 0; k < n; k++) { int at = 6 + 16 * k; int size = BitConverter.ToInt32(i, at + 8), from = BitConverter.ToInt32(i, at + 12);
   var d = new byte[size]; Array.Copy(i, from, d, 0, size); if (!UpdateResource(h, (IntPtr)3, (IntPtr)(k + 1), 1033, d, (uint)size)) throw new Exception("icon");
   g.Write(i, at, 12); g.Write(BitConverter.GetBytes((ushort)(k + 1)), 0, 2); }
  var all = g.ToArray(); if (!UpdateResource(h, (IntPtr)14, (IntPtr)1, 1033, all, (uint)all.Length)) throw new Exception("group");
  if (!EndUpdateResource(h, false)) throw new Exception("save " + Marshal.GetLastWin32Error());
 }
}
"@
    [Stamp]::Icon((Resolve-Path $exe).Path, (Resolve-Path launcher\art\marrow.ico).Path)
    "{0:N1} MB in {1} files at {2}" -f ((Get-ChildItem $To -Recurse -File | measure Length -Sum).Sum / 1MB), (Get-ChildItem $To -Recurse -File).Count, (Resolve-Path $To)
} finally { Pop-Location }
