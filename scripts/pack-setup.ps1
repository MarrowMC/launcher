# Builds the native per-user Windows installer (marrow-launcher-<ver>-windows-x86_64-setup.exe)
# and its payload-free Uninstall.exe. Embeds the exact release .zip as RT_RCDATA 101,
# Uninstall.exe as RT_RCDATA 102, and the UTF-8 version string as RT_RCDATA 103, plus the
# Marrow icon, asInvoker/ComCtl32 v6/PerMonitorV2 manifest, and VS_VERSION_INFO.
param(
    [Parameter(Mandatory)][string]$Zip,
    [string]$Version = '',
    [Parameter(Mandatory)][string]$Out,
    [string]$UninstallOut = ''
)
$ErrorActionPreference = 'Stop'
$caller = $PWD.Path
$root = (Resolve-Path "$PSScriptRoot\..").Path

function Resolve-CallerPath([string]$p) {
    if ([IO.Path]::IsPathRooted($p)) { return [IO.Path]::GetFullPath($p) }
    return [IO.Path]::GetFullPath((Join-Path $caller $p))
}

$zipPath = Resolve-CallerPath $Zip
$outPath = Resolve-CallerPath $Out
$uninstPath = if ($UninstallOut) { Resolve-CallerPath $UninstallOut } else { Join-Path $root 'out\Uninstall.exe' }

if (-not (Test-Path -LiteralPath $zipPath -PathType Leaf)) { throw "missing payload zip: $zipPath" }
if ((Get-Item -LiteralPath $zipPath).Length -le 0) { throw "payload zip is empty: $zipPath" }

$versionRe = '^(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)(-nightly\.(0|[1-9][0-9]*)(\.(0|[1-9][0-9]*))*)?\z'
if (-not $Version) {
    $buildText = [IO.File]::ReadAllText((Join-Path $root 'launcher\build.blood')) -replace "`r`n", "`n"
    $m = [regex]::Match($buildText, '^pub const VERSION: str = "([^"]*)"$', [Text.RegularExpressions.RegexOptions]::Multiline)
    if (-not $m.Success) { throw 'missing VERSION in launcher/build.blood' }
    $Version = $m.Groups[1].Value
}
if ($Version.Length -gt 64 -or $Version -cnotmatch $versionRe) { throw "invalid version: $Version" }
$verParts = ($Version -split '-')[0] -split '\.'
$verQuad = "$($verParts[0]),$($verParts[1]),$($verParts[2]),0"

Push-Location $root
$tmpDir = Join-Path ([IO.Path]::GetTempPath()) ("marrow-pack-setup-" + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $tmpDir -Force | Out-Null
try {
    . .\scripts\env.ps1
    New-Item out -ItemType Directory -Force | Out-Null

    $rawExe = Join-Path $tmpDir 'setup-raw.exe'
    $said = .\scripts\one.ps1 blood build installer.main --release -o $rawExe
    if ($LASTEXITCODE) { $said; throw 'installer build failed' }
    $said | Select-Object -Last 1

    # Switch PE subsystem from console (3) to Windows GUI (2) so no console flashes.
    $guiBytes = [IO.File]::ReadAllBytes($rawExe)
    $pe = [BitConverter]::ToInt32($guiBytes, 0x3c)
    $sub = [BitConverter]::ToUInt16($guiBytes, $pe + 92)
    if ($sub -ne 3) { throw "expected console PE subsystem (3), got $sub" }
    $guiBytes[$pe + 92] = 2

    $rcExe = $null
    if ($env:WindowsSdkDir) {
        $sdkBin = Join-Path $env:WindowsSdkDir 'bin'
        if (Test-Path -LiteralPath $sdkBin -PathType Container) {
            $rcExe = Get-ChildItem -LiteralPath $sdkBin -Directory |
                Where-Object Name -Match '^10\.' |
                Sort-Object { [version]$_.Name } -Descending |
                ForEach-Object { Join-Path $_.FullName 'x64\rc.exe' } |
                Where-Object { Test-Path -LiteralPath $_ -PathType Leaf } |
                Select-Object -First 1
        }
    }
    if (-not $rcExe) {
        foreach ($cand in 'rc.exe', 'llvm-rc.exe') {
            $foundRc = Get-Command $cand -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
            if ($foundRc) { $rcExe = $foundRc.Source; break }
        }
    }
    if (-not $rcExe -and $env:BLOOD_CC) {
        $llvmRc = Join-Path (Split-Path -Parent $env:BLOOD_CC) 'llvm-rc.exe'
        if (Test-Path -LiteralPath $llvmRc -PathType Leaf) { $rcExe = $llvmRc }
    }
    if (-not $rcExe) { throw 'rc.exe or llvm-rc.exe is required to stamp VS_VERSION_INFO; install the Windows SDK or LLVM.' }

    function New-VersionResource([string]$desc, [string]$origName) {
        $rcFile = Join-Path $tmpDir "$origName.rc"
        $resFile = Join-Path $tmpDir "$origName.res"
        $rcText = @"
#include <winver.h>
LANGUAGE 0x09, 0x01
1 VERSIONINFO
 FILEVERSION $verQuad
 PRODUCTVERSION $verQuad
 FILEFLAGSMASK 0x3fL
 FILEFLAGS 0x0L
 FILEOS VOS_NT_WINDOWS32
 FILETYPE VFT_APP
 FILESUBTYPE 0x0L
BEGIN
  BLOCK "StringFileInfo"
  BEGIN
    BLOCK "040904b0"
    BEGIN
      VALUE "CompanyName", "MarrowMC\0"
      VALUE "FileDescription", "$desc\0"
      VALUE "FileVersion", "$Version\0"
      VALUE "InternalName", "$origName\0"
      VALUE "OriginalFilename", "$origName\0"
      VALUE "ProductName", "Marrow Launcher\0"
      VALUE "ProductVersion", "$Version\0"
    END
  END
  BLOCK "VarFileInfo"
  BEGIN
    VALUE "Translation", 0x0409, 1200
  END
END
"@
        [IO.File]::WriteAllText($rcFile, $rcText, [Text.Encoding]::ASCII)
        $incUm = Join-Path $env:WindowsSdkDir "Include\$($env:WindowsSDKVersion)um"
        $incShared = Join-Path $env:WindowsSdkDir "Include\$($env:WindowsSDKVersion)shared"
        $rcOut = & $rcExe /nologo /i $incUm /i $incShared /fo $resFile $rcFile 2>&1
        if ($LASTEXITCODE -or -not (Test-Path -LiteralPath $resFile)) {
            if ($rcOut) { $rcOut | Out-Host }
            throw "resource compiler ($rcExe) failed for $origName (exit $LASTEXITCODE)"
        }
        # Parse the .res stream: skip the 32-byte null header, then read the RT_VERSION (16) record.
        $rb = [IO.File]::ReadAllBytes($resFile)
        $pos = 0
        while ($pos + 8 -le $rb.Length) {
            $dataSize = [BitConverter]::ToInt32($rb, $pos)
            $hdrSize = [BitConverter]::ToInt32($rb, $pos + 4)
            if ($hdrSize -lt 12 -or $pos + $hdrSize + $dataSize -gt $rb.Length) { throw 'malformed .res file' }
            if ($dataSize -gt 0 -and [BitConverter]::ToUInt16($rb, $pos + 8) -eq 0xffff -and [BitConverter]::ToUInt16($rb, $pos + 10) -eq 16) {
                $slice = New-Object byte[] $dataSize
                [Array]::Copy($rb, $pos + $hdrSize, $slice, 0, $dataSize)
                return ,$slice
            }
            $pos = ($pos + $hdrSize + $dataSize + 3) -band (-bnot 3)
        }
        throw "RT_VERSION record not found in $resFile"
    }

    Add-Type -EA SilentlyContinue @"
using System; using System.IO; using System.Runtime.InteropServices;
public class SetupStamp {
 [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)] static extern IntPtr BeginUpdateResource(string f, bool d);
 [DllImport("kernel32.dll", SetLastError=true)] static extern bool UpdateResource(IntPtr h, IntPtr type, IntPtr name, ushort lang, byte[] data, uint n);
 [DllImport("kernel32.dll", SetLastError=true)] static extern bool EndUpdateResource(IntPtr h, bool drop);
 static void Put(IntPtr h, int type, int id, byte[] data, string label) {
  if (!UpdateResource(h, (IntPtr)type, (IntPtr)id, 1033, data, (uint)data.Length))
   throw new Exception(label + " " + Marshal.GetLastWin32Error());
 }
 public static void Apply(string exe, string ico, byte[] manifest, byte[] verInfo, byte[] verText, byte[] zip, byte[] uninst) {
  var h = BeginUpdateResource(exe, false);
  if (h == IntPtr.Zero) throw new Exception("open " + Marshal.GetLastWin32Error());
  try {
   var i = File.ReadAllBytes(ico); int n = BitConverter.ToUInt16(i, 4);
   var g = new MemoryStream(); g.Write(i, 0, 6);
   for (int k = 0; k < n; k++) {
    int at = 6 + 16 * k; int size = BitConverter.ToInt32(i, at + 8), from = BitConverter.ToInt32(i, at + 12);
    var d = new byte[size]; Array.Copy(i, from, d, 0, size);
    Put(h, 3, k + 1, d, "icon");
    g.Write(i, at, 12); g.Write(BitConverter.GetBytes((ushort)(k + 1)), 0, 2);
   }
   Put(h, 14, 1, g.ToArray(), "group");
   Put(h, 24, 1, manifest, "manifest");
   if (verInfo != null) Put(h, 16, 1, verInfo, "version");
   Put(h, 10, 103, verText, "verText");
   if (zip != null) Put(h, 10, 101, zip, "zip");
   if (uninst != null) Put(h, 10, 102, uninst, "uninst");
  } catch {
   EndUpdateResource(h, true);
   throw;
  }
  if (!EndUpdateResource(h, false)) throw new Exception("save " + Marshal.GetLastWin32Error());
 }
}
"@

    $icoPath = (Resolve-Path 'launcher\art\marrow.ico').Path
    $manifestBytes = [IO.File]::ReadAllBytes((Resolve-Path 'installer\native\setup.manifest').Path)
    $verBytes = [Text.Encoding]::UTF8.GetBytes($Version)

    $uninstDir = Split-Path -Parent $uninstPath
    if ($uninstDir) { New-Item -ItemType Directory -Path $uninstDir -Force | Out-Null }
    [IO.File]::WriteAllBytes($uninstPath, $guiBytes)
    $uninstVer = New-VersionResource 'Marrow Launcher Uninstaller' 'Uninstall.exe'
    [SetupStamp]::Apply($uninstPath, $icoPath, $manifestBytes, $uninstVer, $verBytes, $null, $null)

    $outDir = Split-Path -Parent $outPath
    if ($outDir) { New-Item -ItemType Directory -Path $outDir -Force | Out-Null }
    $outTmp = Join-Path $tmpDir 'setup-out.exe'
    [IO.File]::WriteAllBytes($outTmp, $guiBytes)
    $setupName = [IO.Path]::GetFileName($outPath)
    $setupVer = New-VersionResource 'Marrow Launcher Setup' $setupName
    $zipBytes = [IO.File]::ReadAllBytes($zipPath)
    $uninstBytes = [IO.File]::ReadAllBytes($uninstPath)
    [SetupStamp]::Apply($outTmp, $icoPath, $manifestBytes, $setupVer, $verBytes, $zipBytes, $uninstBytes)
    Move-Item -LiteralPath $outTmp -Destination $outPath -Force

    $uLen = (Get-Item -LiteralPath $uninstPath).Length
    $sLen = (Get-Item -LiteralPath $outPath).Length
    "Uninstall.exe: {0:N2} MB ({1} bytes) at {2}" -f ($uLen / 1MB), $uLen, $uninstPath
    "Setup:         {0:N2} MB ({1} bytes) at {2}" -f ($sLen / 1MB), $sLen, $outPath
} finally {
    Remove-Item -LiteralPath $tmpDir -Recurse -Force -ErrorAction SilentlyContinue
    Pop-Location
}
