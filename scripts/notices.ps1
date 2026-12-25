# Writes licences/wgpu-native-crates.txt: the notices of every Rust crate inside the renderer the
# launcher ships with on Linux. Run it again when the version in scripts/env.sh changes. It takes the
# list from wgpu-native's own lock file at that version. Needs cargo, and builds nothing.
$ErrorActionPreference = 'Stop'
$root = Resolve-Path "$PSScriptRoot\.."

# A crate can leave its licence out of what it publishes. It says which commit it was made from.
function Licence-From($repository, $at) {
    $sha = (Get-Content "$at\.cargo_vcs_info.json" -Raw | ConvertFrom-Json).git.sha1
    if ($repository -notmatch '^https://github\.com/([^/]+/[^/]+?)(\.git)?/?$') { return }
    foreach ($name in 'LICENSE-MIT', 'LICENSE', 'LICENSE.txt', 'LICENSE.md', 'COPYING') {
        $r = Invoke-WebRequest "https://raw.githubusercontent.com/$($Matches[1])/$sha/$name" -SkipHttpErrorCheck
        if ($r.StatusCode -eq 200) { return [string]$r.Content }
    }
}

function Tidy($text) { "`n" + (($text -replace "`r`n?", "`n").Trim("`n") -replace '(?m)[ \t]+$', '') + "`n" }
$line = "`n$('=' * 78)`n"
$env = Get-Content "$root\scripts\env.sh" -Raw
if ($env -notmatch 'wgpu-native/releases/download/(v[0-9.]+)/') { throw 'no version of wgpu-native in scripts/env.sh' }
$tag = $Matches[1]
$dir = Join-Path ([IO.Path]::GetTempPath()) "marrow-notices-$([guid]::NewGuid().ToString('n'))"
New-Item "$dir\src" -ItemType Directory | Out-Null
try {
    foreach ($f in 'Cargo.toml', 'Cargo.lock') { Invoke-WebRequest "https://raw.githubusercontent.com/gfx-rs/wgpu-native/$tag/$f" -OutFile "$dir\$f" }
    # Cargo wants a crate to be there before it says what it needs.
    foreach ($f in 'src\lib.rs', 'build.rs') { New-Item "$dir\$f" -ItemType File | Out-Null }
    $all = @{}
    foreach ($target in 'x86_64-unknown-linux-gnu', 'aarch64-unknown-linux-gnu') {
        $meta = cargo metadata --locked --format-version 1 --filter-platform $target --manifest-path "$dir\Cargo.toml" | ConvertFrom-Json
        if ($LASTEXITCODE) { throw 'cargo metadata failed' }
        $by = @{}; foreach ($p in $meta.packages) { $by[$p.id] = $p }
        $node = @{}; foreach ($n in $meta.resolve.nodes) { $node[$n.id] = $n }
        # What is only needed to build it is not inside it.
        $open = [Collections.Generic.Stack[string]]::new(); $open.Push($meta.resolve.root); $seen = @{}
        while ($open.Count) {
            $id = $open.Pop(); if ($seen[$id]) { continue }; $seen[$id] = $true
            foreach ($d in $node[$id].deps) { if ($d.dep_kinds | Where-Object { $null -eq $_.kind }) { $open.Push($d.pkg) } }
            if ($id -ne $meta.resolve.root) { $all["$($by[$id].name) $($by[$id].version)"] = $by[$id] }
        }
    }
    $names = [string[]]$all.Keys; [Array]::Sort($names, [StringComparer]::Ordinal)
    $out = [Text.StringBuilder]::new()
    [void]$out.Append("The Rust crates inside wgpu-native $tag for Linux, and their notices. Where a crate can be had under`nMIT or another licence, it is taken under MIT. Written by scripts/notices.ps1.`n")
    $without = @()
    foreach ($n in $names) {
        $p = $all[$n]; $at = Split-Path $p.manifest_path
        $files = @(Get-ChildItem $at -File | Where-Object Name -Match '^(LICEN[CS]E|COPYING|COPYRIGHT|NOTICE|UNLICENSE)' | Sort-Object Name)
        if ($p.license -match '\bMIT\b' -and $p.license -notmatch '\bAND\b') {
            $mit = @($files | Where-Object { $_.Name -match 'MIT' -or ((Get-Content $_ -Raw) -match 'Permission is hereby granted, free of charge') })
            if ($mit) { $files = @($mit[0]) + @($files | Where-Object Name -Match '^(NOTICE|COPYRIGHT)|UNICODE') | Select-Object -Unique }
        }
        [void]$out.Append("$line$n`nLicence: $($p.license)`n$($p.repository)`n")
        $texts = if ($files) { $files | ForEach-Object { [IO.File]::ReadAllText($_.FullName) } } else { Licence-From $p.repository $at }
        # CC0 gives everything away and asks for no notice.
        if (!$texts -and $p.license -ne 'CC0-1.0') { $without += "$n, $($p.license), $($p.repository)" }
        foreach ($text in $texts) { [void]$out.Append((Tidy $text)) }
    }
    if ($without) { throw "no licence text found: $($without -join '; ')" }
    # Every Rust library holds a part of this one too.
    $std = Invoke-WebRequest 'https://raw.githubusercontent.com/rust-lang/rust/1.87.0/LICENSE-MIT'
    [void]$out.Append("${line}The Rust standard library`nLicence: MIT OR Apache-2.0`nhttps://github.com/rust-lang/rust`n" + (Tidy ([string]$std.Content)))
    [IO.File]::WriteAllText("$root\licences\wgpu-native-crates.txt", $out.ToString())
    "$($names.Count) crates of $tag"
} finally { Remove-Item $dir -Recurse -Force }
