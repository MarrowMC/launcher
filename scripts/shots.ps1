# Captures every page offscreen into out\, for looking at: at the size of a large maximised window
# and at the smallest common one. Run after a build.
param([string]$Packs = "$env:TEMP\opencode\mh2", [string]$Empty = "$env:TEMP\opencode\mh-empty")
$root = Resolve-Path "$PSScriptRoot\.."; $out = "$root\out"
$env:MARROW_DOWNLOADS = "$out\cards"
$pages = [ordered]@{ browse = '--page', 'browse'; modpacks = '--page', 'modpacks'; adding = '--page', 'adding'; find = '--page', 'browse', '--find', 'st'; mod = '--page', 'mod', '--at', '1'; bloodstream = '--page', 'mod', '--at', '0'; modpack = '--page', 'mod', '--at', '9'; edit = '--page', 'edit'
    packs = '--page', 'packs'; home = @(); account = '--page', 'account'; share = '--page', 'share'; setup = '--tab', 'setup'
    versions = '--tab', 'versions'; maker = '--page', 'maker', '--at', '1'; open = '--page', 'open'; welcome = @() }
foreach ($size in @(@('big', 1707, 913), @('small', 1160, 740))) {
    $made = foreach ($p in $pages.Keys) {
        $env:MARROW_HOME = if ($p -eq 'welcome') { $Empty } else { $Packs }
        $png = "$out\$($size[0])-$p.png"; $more = $pages[$p]
        & "$out\marrow.exe" --shot $png --width $size[1] --height $size[2] @more
        if ($LASTEXITCODE) { "$p failed: $LASTEXITCODE" | Write-Warning }
        $png
    }
    python -I "$PSScriptRoot\sheet.py" "$out\$($size[0]).png" 1000 @made
}
