# Marks the source as a release, after its tests and before it is packed: the number of the run, the
# channel, the target, and who the launcher is to Microsoft. Without Marrow's own client ID nobody
# can sign in with it, unless Minecraft's is asked for by name, which is for tests inside the team
# only.
param(
    [Parameter(Mandatory)][ValidateRange(1, 9007199254740991)][uint64]$Build,
    [Parameter(Mandatory)][ValidateSet('windows-x86_64', 'linux-x86_64', 'macos-arm64', IgnoreCase = $false)][string]$Target,
    [string]$Client = '',
    [switch]$StandIn
)
$ErrorActionPreference = 'Stop'
$root = Resolve-Path "$PSScriptRoot\.."
$guid = '^(?!0{8}-0{4}-0{4}-0{4}-0{12}$)[0-9a-f]{8}(-[0-9a-f]{4}){3}-[0-9a-f]{12}\z'
$versionRe = '^(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)(-nightly\.(0|[1-9][0-9]*)(\.(0|[1-9][0-9]*))*)?\z'
$keyRe = '^(?!0{64}\z)[0-9a-f]{64}\z'
$expectedOrigin = 'https://update.marrowmc.com'

function Stamp($file, $from, $to) {
    $text = [IO.File]::ReadAllText("$root/$file")
    if ([regex]::Matches($text, $from, [Text.RegularExpressions.RegexOptions]::Multiline).Count -ne 1) { throw "$file has changed: $from" }
    [IO.File]::WriteAllText("$root/$file", [regex]::Replace($text, $from, $to, [Text.RegularExpressions.RegexOptions]::Multiline))
}

function ReadConst($text, $name) {
    $m = [regex]::Match($text, "^pub const ${name}: str = `"([^`"]*)`"$", [Text.RegularExpressions.RegexOptions]::Multiline)
    if (-not $m.Success) { throw "missing $name in launcher/build.blood" }
    $m.Groups[1].Value
}

$Client = $Client.Trim()
if ($Client -and $Client -notmatch $guid) { throw 'the client ID is not one that Microsoft gives out' }
$text = [IO.File]::ReadAllText("$root/launcher/build.blood") -replace "`r`n", "`n"
$version = ReadConst $text 'VERSION'
if ($version.Length -gt 64 -or $version -cnotmatch $versionRe) { throw "invalid release version in launcher/build.blood: $version" }
$origin = ReadConst $text 'ORIGIN'
if ($origin -cne $expectedOrigin) { throw "ORIGIN in launcher/build.blood must be $expectedOrigin" }
$pubKey = ReadConst $text 'PUBLIC_KEY'
$backupKey = ReadConst $text 'BACKUP_PUBLIC_KEY'
if ($pubKey -cnotmatch $keyRe) { throw 'PUBLIC_KEY in launcher/build.blood must be 64 non-zero lowercase hex digits' }
if ($backupKey -cnotmatch $keyRe) { throw 'BACKUP_PUBLIC_KEY in launcher/build.blood must be 64 non-zero lowercase hex digits' }
if ($pubKey -ceq $backupKey) { throw 'PUBLIC_KEY and BACKUP_PUBLIC_KEY must be distinct' }

$channel = if ($version -cmatch '-nightly\.') { 'nightly' } else { 'stable' }
Stamp 'launcher/build.blood' '^pub const BUILD: u64 = 0\b' "pub const BUILD: u64 = $Build"
Stamp 'launcher/build.blood' '^pub const RELEASE: str = ""' "pub const RELEASE: str = `"$channel`""
Stamp 'launcher/build.blood' '^pub const TARGET: str = ""' "pub const TARGET: str = `"$Target`""

$door = [IO.File]::ReadAllText("$root/launcher/door.blood")
$own = $door -match 'CLIENT: str = "([^"]+)"' -and $Matches[1] -match $guid
if ($Client -or (!$own -and !$StandIn)) { Stamp 'launcher/door.blood' 'CLIENT: str = [^\r\n]+' "CLIENT: str = `"$Client`"" }
"build $Build, $channel, $Target"
