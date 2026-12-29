# Proves an update with real programs, in a folder of its own: stays staged on a normal close, goes
# in when the player presses Update, and is put back when the new one is broken. Windows only.
#
# It builds launchers from a copy of the source, with a key and an address that exist only for this
# run, and lets that copy speak plain http to 127.0.0.1. Nothing here touches the real source, the
# registry or the player's own Marrow.
param([string]$In = "$env:TEMP\marrow-update-trial", [int]$Port = 3917, [switch]$KeepBuilds)
$ErrorActionPreference = 'Stop'
$from = (Resolve-Path "$PSScriptRoot\..").Path
$tool = "$PSScriptRoot\update-trial.mjs"
if (-not $KeepBuilds) { Remove-Item $In -Recurse -Force -EA SilentlyContinue }
New-Item "$In\made" -ItemType Directory -Force | Out-Null
Add-Type -AssemblyName System.IO.Compression.FileSystem
Add-Type 'using System;using System.Runtime.InteropServices;[StructLayout(LayoutKind.Sequential)]public struct TRect{public int L,T,R,B;}[StructLayout(LayoutKind.Sequential)]public struct TPt{public int X,Y;}public class T{[DllImport("user32.dll")]public static extern bool SetWindowPos(IntPtr h,IntPtr a,int x,int y,int w,int t,uint f);[DllImport("user32.dll")]public static extern bool PostMessage(IntPtr h,uint m,IntPtr w,IntPtr l);[DllImport("user32.dll")]public static extern IntPtr SendMessage(IntPtr h,uint m,IntPtr w,IntPtr l);[DllImport("user32.dll")]public static extern bool GetClientRect(IntPtr h,out TRect r);[DllImport("user32.dll")]public static extern bool ClientToScreen(IntPtr h,ref TPt p);[DllImport("user32.dll")]public static extern uint GetDpiForWindow(IntPtr h);[DllImport("user32.dll")]public static extern bool SetProcessDpiAwarenessContext(IntPtr v);}' -EA SilentlyContinue
[void][T]::SetProcessDpiAwarenessContext([IntPtr](-4))

function swap($file, $a, $b) {
    $t = [IO.File]::ReadAllText($file); if (-not $t.Contains($a)) { throw "$file has changed: $a" }
    [IO.File]::WriteAllText($file, $t.Replace($a, $b))
}
function swapRe($file, $pattern, $replacement) {
    $t = [IO.File]::ReadAllText($file)
    if ([regex]::Matches($t, $pattern, [Text.RegularExpressions.RegexOptions]::Multiline).Count -ne 1) { throw "$file has changed: $pattern" }
    [IO.File]::WriteAllText($file, [regex]::Replace($t, $pattern, $replacement, [Text.RegularExpressions.RegexOptions]::Multiline))
}
# A launcher stamped as a release would be, with everything it is packed with.
function make($name, $version, $build, $channel, [switch]$Crashes) {
    if (Test-Path "$In\made\$name.zip") { return }
    $src = "$In\src"; Remove-Item $src -Recurse -Force -EA SilentlyContinue
    robocopy $from $src /E /XD out research later .git /NFL /NDL /NJH /NJS /NP | Out-Null
    $b = "$src\launcher\build.blood"
    swapRe $b '^pub const VERSION: str = "[^"]*"' "pub const VERSION: str = `"$version`""
    swapRe $b '^pub const BUILD: u64 = \d+' "pub const BUILD: u64 = $build"
    swapRe $b '^pub const RELEASE: str = "[^"]*"' "pub const RELEASE: str = `"$channel`""
    swapRe $b '^pub const TARGET: str = "[^"]*"' 'pub const TARGET: str = "windows-x86_64"'
    swapRe $b '^pub const ORIGIN: str = "[^"]*"' "pub const ORIGIN: str = `"http://127.0.0.1:$Port`""
    swapRe $b '^pub const PUBLIC_KEY: str = "[^"]*"' "pub const PUBLIC_KEY: str = `"$key`""
    swapRe $b '^pub const BACKUP_PUBLIC_KEY: str = "[^"]*"' 'pub const BACKUP_PUBLIC_KEY: str = ""'
    swap "$src\packages\net\system.blood" 'open_native(bells, req, false)?' 'open_native(bells, req, true)?'
    if ($Crashes) { swap "$src\launcher\main.blood" '        if turns == 1 {
            if r.has_open_error(.Main) {'.Replace("`r", '') '        if turns == 1 {
            if !a.proof { return 9 }
            if r.has_open_error(.Main) {'.Replace("`r", '') }
    $prevDb = $env:BLOOD_DB
    $env:BLOOD_DB = "$In\db"
    try { & "$src\scripts\pack.ps1" -To "$In\made\$name" | Out-Host }
    finally { $env:BLOOD_DB = $prevDb }
    # Entry names have to have forward slashes, which .NET sees to.
    [IO.Compression.ZipFile]::CreateFromDirectory("$In\made\$name", "$In\made\$name.zip")
}
function offer($channel, $version, $build, $zip) { node $tool offer "$In\service" $Port $channel $version $build $zip windows-x86_64; if ($LASTEXITCODE) { throw 'offer' } }
function until($what, [scriptblock]$is, [int]$s = 60) {
    $w = [Diagnostics.Stopwatch]::StartNew()
    while (-not (& $is)) { if ($w.Elapsed.TotalSeconds -gt $s) { throw "FAILED: $what" }; Start-Sleep -Milliseconds 50 }
    "ok   $what ({0:N1} s)" -f $w.Elapsed.TotalSeconds | Out-Host
}
function mine { Get-Process Marrow, keeper -EA SilentlyContinue | ? { $_.Path -and $_.Path.StartsWith($app) } }
function aside { foreach ($p in mine) { if ($p.MainWindowHandle -ne 0) { [void][T]::SetWindowPos($p.MainWindowHandle, [IntPtr]::Zero, -3000, 0, 1280, 800, 0x14) } } }
function open { $p = Start-Process "$app\Marrow.exe" -PassThru; until 'a window opens' { aside; $p.Refresh(); $p.MainWindowHandle -ne 0 }; $p }
function shut { foreach ($p in mine) { if ($p.MainWindowHandle -ne 0) { [void][T]::PostMessage($p.MainWindowHandle, 0x10, [IntPtr]::Zero, [IntPtr]::Zero) } }; until 'everything has ended' { -not (mine) } }
# Presses the top bar's Update pill (22pt circle, 12pt left of the three 46pt window keys, centered in 36pt).
function pressUpdate($p) {
    $p.Refresh(); $h = $p.MainWindowHandle
    if ($h -eq 0) { throw 'FAILED: no window to press Update in' }
    $r = New-Object TRect; [void][T]::GetClientRect($h, [ref]$r)
    $dpi = [T]::GetDpiForWindow($h); if ($dpi -lt 48) { $dpi = 96 }
    $s = $dpi / 96.0
    $x = [int]($r.R - (3 * 46 + 12 + 11) * $s)
    $y = [int](18 * $s)
    $pt = New-Object TPt; $pt.X = $x; $pt.Y = $y
    if (-not [T]::ClientToScreen($h, [ref]$pt)) { throw 'FAILED: ClientToScreen for Update pill' }
    $slp = [IntPtr]([int64]((($pt.Y -band 0xffff) -shl 16) -bor ($pt.X -band 0xffff)))
    # WM_NCHITTEST (0x0084) must report HTCLIENT (1), not HTCAPTION (2), over the pill.
    $hit = [T]::SendMessage($h, 0x0084, [IntPtr]::Zero, $slp).ToInt64()
    if ($hit -ne 1) { throw "FAILED: Update pill WM_NCHITTEST returned $hit (expected 1 / HTCLIENT)" }
    $lp = [IntPtr]((($y -band 0xffff) -shl 16) -bor ($x -band 0xffff))
    [void][T]::PostMessage($h, 0x0200, [IntPtr]::Zero, $lp)
    Start-Sleep -Milliseconds 120
    [void][T]::PostMessage($h, 0x0201, [IntPtr]1, $lp)
    Start-Sleep -Milliseconds 40
    [void][T]::PostMessage($h, 0x0202, [IntPtr]::Zero, $lp)
}
function is($name) { (Get-FileHash "$app\Marrow.exe").Hash -eq (Get-FileHash "$In\made\$name\Marrow.exe").Hash }
function whole($name) {
    foreach ($f in Get-ChildItem "$In\made\$name" -Recurse -File) {
        $there = $app + $f.FullName.Substring("$In\made\$name".Length)
        if (-not (Test-Path $there) -or (Get-FileHash $there).Hash -ne (Get-FileHash $f.FullName).Hash) { return $false }
    }
    $true
}

$prevDisable = $env:MARROW_DISABLE_UPDATES
$prevHome = $env:MARROW_HOME
$prevDl = $env:MARROW_DOWNLOADS
$prevAlsoft = $env:ALSOFT_DRIVERS
$app = "$In\app"; $env:MARROW_HOME = "$In\home"; $env:MARROW_DOWNLOADS = "$In\downloads"
$env:ALSOFT_DRIVERS = 'null'
Remove-Item Env:MARROW_DISABLE_UPDATES -EA SilentlyContinue
if (-not $env:BLOOD_CC) { . "$from\scripts\env.ps1" }
if (-not (Test-Path "$In\service\key.pem")) { node $tool key "$In\service" | Set-Content "$In\service.pub" }
$key = (Get-Content "$In\service.pub").Trim()
make 'one' '0.1.0' 1 'stable'
make 'two' '0.2.0' 2 'stable'
make 'bad' '0.2.1' 3 'stable' -Crashes
# Something else entirely: it answers the proof and then ends at once, as a crash does.
if (-not (Test-Path "$In\made\odd.zip")) {
    Copy-Item "$In\made\two" "$In\made\odd" -Recurse
    Set-Content "$In\made\odd.c" 'int main(int n,char**a){return n>1&&a[1][2]==''p''?0:7;}'
    & $env:BLOOD_CC "$In\made\odd.c" -o "$In\made\odd\Marrow.exe"; if ($LASTEXITCODE) { throw 'odd' }
    [IO.Compression.ZipFile]::CreateFromDirectory("$In\made\odd", "$In\made\odd.zip")
}
# One that cannot even prove itself.
if (-not (Test-Path "$In\made\dead.zip")) {
    Copy-Item "$In\made\two" "$In\made\dead" -Recurse
    Set-Content "$In\made\dead.c" 'int main(void){return 5;}'
    & $env:BLOOD_CC "$In\made\dead.c" -o "$In\made\dead\Marrow.exe"; if ($LASTEXITCODE) { throw 'dead' }
    [IO.Compression.ZipFile]::CreateFromDirectory("$In\made\dead", "$In\made\dead.zip")
}
function fresh($name, $channel = 'stable') {
    Remove-Item $app, $env:MARROW_HOME -Recurse -Force -EA SilentlyContinue
    Copy-Item "$In\made\$name" $app -Recurse
    New-Item $env:MARROW_HOME, $env:MARROW_DOWNLOADS -ItemType Directory -Force | Out-Null
    Set-Content "$env:MARROW_HOME\launcher.json" "{`"memory_mb`":4096,`"links`":`"`",`"channel`":`"$channel`"}"
}
$ready = "$app\.update\ready.json"; $note = "$app\.update\swap.json"
$service = Start-Process node -ArgumentList "`"$tool`" serve `"$In\service`" $Port --redirect" -PassThru -WindowStyle Hidden
try {
    'A stable 0.1.0 -> 0.2.0 update stays staged on close and goes in on Update click (via 302)'
    fresh 'one'; offer 'stable' '0.2.0' 2 "$In\made\two.zip"
    # The player had an `art` folder of their own where the launcher was unpacked.
    New-Item "$app\art\trip" -ItemType Directory -Force | Out-Null
    Set-Content "$app\art\cat.png" 'mine'; Set-Content "$app\art\trip\one.png" 'mine'
    # Confirm the trial server serves strong ETag and 304 Not Modified.
    $feedUrl = "http://127.0.0.1:$Port/release/marrow/desktop/stable.json"
    until 'the trial service answers' { try { (Invoke-WebRequest $feedUrl -TimeoutSec 2).StatusCode -eq 200 } catch { $false } }
    $r1 = Invoke-WebRequest $feedUrl
    $etag = [string]$r1.Headers['ETag']
    if (-not $etag) { throw 'FAILED: missing ETag' }
    $r2 = Invoke-WebRequest $feedUrl -Headers @{ 'If-None-Match' = $etag } -SkipHttpErrorCheck
    if ($r2.StatusCode -ne 304) { throw "FAILED: expected 304, got $($r2.StatusCode)" }
    'ok   ETag and 304 Not Modified'

    [void](open); until 'the new one lies ready' { aside; Test-Path $ready }
    if (-not (is 'one')) { throw 'FAILED: the installed one was touched' }
    if ((Get-Content $ready -Raw) -notmatch '"proved"\s*:\s*true') { throw 'FAILED: staged build was not proved in background' }
    # Closing without pressing Update must leave 0.1.0 installed and 0.2.0 staged.
    shut
    if (-not (whole 'one') -or -not (Test-Path $ready) -or (Test-Path $note)) { throw 'FAILED: closing without clicking swapped the update' }
    'ok   closing without clicking left 0.1.0 in place and 0.2.0 staged'

    # Reopen and press the Update pill to install and relaunch.
    $p = open; Start-Sleep -Milliseconds 600; aside
    pressUpdate $p
    until 'the new one is open and has drawn' { aside; (is 'two') -and -not (Test-Path $note) -and (Get-Process Marrow -EA SilentlyContinue | ? { $_.Path -eq "$app\Marrow.exe" -and $_.MainWindowHandle -ne 0 }) }
    if (-not (whole 'two')) { throw 'FAILED: not all of it went in' }
    'ok   every file is the new one''s'
    shut; if ((Get-Content "$env:MARROW_HOME\launcher.json" -Raw) -notmatch '4096') { throw 'FAILED: settings were lost' }
    # What an update set aside is cleared a little after the next start, so look once more after that.
    [void](open); until 'what the update set aside is cleared' { aside; -not (Test-Path "$app\.update\old") }; shut
    foreach ($f in 'cat.png', 'trip\one.png') { if (-not (Test-Path "$app\art\$f") -or (Get-Content "$app\art\$f") -ne 'mine') { throw "FAILED: the player's own $f is gone" } }
    'ok   the player''s own files are where they were'
    $log = Get-Content "$In\service\asked.log" -Raw
    if ($log -notmatch 'ua=MarrowLauncher/0\.1\.0 \(windows; x86_64\)') { throw 'FAILED: missing launcher User-Agent' }
    if ($log -notmatch 'GET /release/marrow/files/.* status=302' -or $log -notmatch 'GET /cdn/.* status=200') { throw 'FAILED: 302 redirect was not followed' }
    'ok   User-Agent and 302 redirect verified'

    'A restart into something that ends at once'
    fresh 'one'; offer 'stable' '0.3.0' 4 "$In\made\odd.zip"
    $p = open; until 'it lies ready' { aside; Test-Path $ready }
    Start-Sleep -Milliseconds 300; aside; pressUpdate $p
    until 'the old one is back and open' { aside; (Test-Path "$app\.update\spoiled.json") -and (Test-Path "$app\Marrow.exe") -and (is 'one') -and (Get-Process Marrow -EA SilentlyContinue | ? { $_.Path -eq "$app\Marrow.exe" -and $_.MainWindowHandle -ne 0 }) }
    Start-Sleep 17; aside; if (Test-Path $ready) { throw 'FAILED: it was fetched again' }
    'ok   it is not fetched again'
    shut; if (-not (whole 'one')) { throw 'FAILED: not all of the old one is back' }

    'Something that cannot prove itself is spoiled during staging and never becomes ready'
    fresh 'one'; offer 'stable' '0.3.1' 5 "$In\made\dead.zip"
    [void](open); until 'it is spoiled' { aside; Test-Path "$app\.update\spoiled.json" }; shut
    if (-not (whole 'one') -or (Test-Path $ready)) { throw 'FAILED: it was not turned away' }
    'ok   nothing was moved and ready.json was never written'

    'A launcher that goes in without reopening and then never draws'
    fresh 'one'; offer 'stable' '0.2.1' 3 "$In\made\bad.zip"
    [void](open); until 'it lies ready' { aside; Test-Path $ready }; shut
    Copy-Item "$app\Marrow.exe" "$app\.update\keeper.exe" -Force
    $k = Start-Process "$app\.update\keeper.exe" -ArgumentList '--swap', "`"$app\Marrow.exe`"", '0.1.0', '""' -PassThru
    until 'the keeper finishes' { $k.HasExited }
    if (-not (is 'bad')) { throw 'FAILED: it did not go in' }
    foreach ($n in 1, 2) { $p = Start-Process "$app\Marrow.exe" -PassThru; until "start $n comes to nothing" { $p.HasExited } }
    [void](Start-Process "$app\Marrow.exe" -PassThru)
    until 'the third start brings the old one back' { aside; (Test-Path "$app\Marrow.exe") -and (is 'one') -and (Get-Process Marrow -EA SilentlyContinue | ? { $_.Path -eq "$app\Marrow.exe" -and $_.MainWindowHandle -ne 0 }) }
    shut; if (-not (whole 'one')) { throw 'FAILED: not all of the old one is back' }

    'Another window of the same copy keeps it from going in'
    fresh 'one'; offer 'stable' '0.2.0' 2 "$In\made\two.zip"
    $a = open; until 'the new one lies ready' { aside; Test-Path $ready }
    $env:MARROW_HOME = "$In\home2"; New-Item $env:MARROW_HOME -ItemType Directory -Force | Out-Null; $b = open; $env:MARROW_HOME = "$In\home"
    Start-Sleep -Milliseconds 300; aside; pressUpdate $a
    until 'the keeper gives up' { $a.HasExited -and -not (Get-Process keeper -EA SilentlyContinue | ? { $_.Path -like "$app*" }) }
    if (-not (whole 'one') -or -not (Test-Path $ready)) { throw 'FAILED: something was moved' }
    'ok   nothing was moved, and it still lies ready'
    shut
    if (-not (whole 'one') -or -not (Test-Path $ready)) { throw 'FAILED: closing the second window swapped without a click' }
    $c = open; Start-Sleep -Milliseconds 600; aside; pressUpdate $c
    until 'it goes in when the sole window presses Update' { aside; (is 'two') -and -not (Test-Path $note) -and (Get-Process Marrow -EA SilentlyContinue | ? { $_.Path -eq "$app\Marrow.exe" -and $_.MainWindowHandle -ne 0 }) }
    shut; if (-not (whole 'two')) { throw 'FAILED: not all of it went in' }
    'ALL OK'
} finally {
    foreach ($p in mine) { Stop-Process $p -Force -EA SilentlyContinue }
    Stop-Process $service -Force -EA SilentlyContinue
    $env:MARROW_DISABLE_UPDATES = $prevDisable
    $env:MARROW_HOME = $prevHome
    $env:MARROW_DOWNLOADS = $prevDl
    $env:ALSOFT_DRIVERS = $prevAlsoft
}
