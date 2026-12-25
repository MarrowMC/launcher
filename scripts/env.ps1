# Dot-source before building on Windows: . .\scripts\env.ps1
#
# Blood reads C headers for external packages only from known system folders. Visual Studio installed
# outside Program Files is not one of them, so name its tools and SDK the way vcvars does.
$ErrorActionPreference = 'Stop'

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path -LiteralPath $vswhere)) { throw 'Visual Studio Build Tools with the C++ workload is required.' }
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw 'Visual Studio Build Tools has no C++ x64 tools installed.' }
$vc = (Get-Content -LiteralPath (Join-Path $vs 'VC\Auxiliary\Build\Microsoft.VCToolsVersion.default.txt')).Trim()
$env:VCToolsInstallDir = (Join-Path $vs "VC\Tools\MSVC\$vc") + '\'

$sdk = (Get-ItemProperty 'HKLM:\SOFTWARE\WOW6432Node\Microsoft\Microsoft SDKs\Windows\v10.0').InstallationFolder
$sdkVersion = Get-ChildItem -LiteralPath (Join-Path $sdk 'Include') -Directory |
    Where-Object Name -Match '^10\.' | Sort-Object { [version]$_.Name } | Select-Object -Last 1
$env:WindowsSdkDir = $sdk
$env:WindowsSDKVersion = $sdkVersion.Name + '\'

if (-not $env:BLOOD_CC) {
    $env:BLOOD_CC = "$env:LOCALAPPDATA\Programs\Blood-LLVM\21.1.8\bin\clang.exe", "$env:ProgramFiles\LLVM\bin\clang.exe" |
        Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1
    if (-not $env:BLOOD_CC) {
        $found = Get-Command clang.exe -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1
        if ($found) { $env:BLOOD_CC = $found.Source }
    }
    if (-not $env:BLOOD_CC) { throw 'Clang is required. Install LLVM, or name clang.exe in BLOOD_CC.' }
}
if (-not (Test-Path -LiteralPath $env:BLOOD_CC)) { throw "BLOOD_CC does not exist: $env:BLOOD_CC" }

$bloodBin = Join-Path $env:LOCALAPPDATA 'Programs\Blood\bin'
if (-not (Get-Command blood -ErrorAction SilentlyContinue)) { $env:Path = "$bloodBin;$env:Path" }
