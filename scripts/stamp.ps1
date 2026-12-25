# Marks the source as a release, after its tests and before it is packed: the number of the run, the
# channel, and who the launcher is to Microsoft. Without Marrow's own client ID nobody can sign in with
# it, unless Minecraft's is asked for by name, which is for tests inside the team only.
param([Parameter(Mandatory)][ValidateRange(1, [uint64]::MaxValue)][uint64]$Build, [string]$Client = '', [switch]$StandIn)
$ErrorActionPreference = 'Stop'
$root = Resolve-Path "$PSScriptRoot\.."
$guid = '^(?!0{8}-0{4}-0{4}-0{4}-0{12}$)[0-9a-f]{8}(-[0-9a-f]{4}){3}-[0-9a-f]{12}\z'

function Stamp($file, $from, $to) {
    $text = [IO.File]::ReadAllText("$root/$file")
    if ([regex]::Matches($text, $from).Count -ne 1) { throw "$file has changed: $from" }
    [IO.File]::WriteAllText("$root/$file", [regex]::Replace($text, $from, $to))
}

$Client = $Client.Trim()
if ($Client -and $Client -notmatch $guid) { throw 'the client ID is not one that Microsoft gives out' }
$text = [IO.File]::ReadAllText("$root/launcher/build.blood")
if ($text -notmatch 'VERSION: str = "([^"]+)"') { throw 'no version in launcher/build.blood' }
$channel = if ($Matches[1] -match '-nightly\.') { 'nightly' } else { 'stable' }
Stamp 'launcher/build.blood' 'BUILD: u64 = 0\b' "BUILD: u64 = $Build"
Stamp 'launcher/build.blood' 'RELEASE: str = ""' "RELEASE: str = `"$channel`""

$door = [IO.File]::ReadAllText("$root/launcher/door.blood")
$own = $door -match 'CLIENT: str = "([^"]+)"' -and $Matches[1] -match $guid
if ($Client -or (!$own -and !$StandIn)) { Stamp 'launcher/door.blood' 'CLIENT: str = [^\r\n]+' "CLIENT: str = `"$Client`"" }
"build $Build, $channel"
