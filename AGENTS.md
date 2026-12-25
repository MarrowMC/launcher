# Marrow Launcher Repository Rules

Rules, hygiene standards, and ecosystem contracts for `MarrowMC/launcher`. Keep changes aligned with `MarrowMC/marrow` and `MarrowMC/registry`.

## Scope and Vision
- **Standalone vanilla only:** Target unmodified vanilla **Minecraft Java Edition `26.4.1`** (JDK 25, FFM) and Marrow directly. Never add compatibility layers, shims, or fallbacks for Forge, NeoForge, Fabric, Quilt, Sodium, Iris, Mixin, or ASM.
- **Two-track Minecraft support:** `26.4.1` is the active `latest` target, plus at most one `lts` drop for fixes starting at `27.1` (see `MarrowMC/marrow` `site/docs/specs/VERSIONING.md`).
- **Blood-first:** Prefer Blood and Marrow's existing native `marrow` CLI and pure-Blood packages (for example `image` / `marrow logo` with `caps: []` for deterministic 3D mod icons) where practical. Call out any non-Blood layer or runtime dependency explicitly in the README and PR.
- **No stubs or silent fallbacks:** Ship real, working paths against compiled artifacts. Fail loudly with clear, actionable errors instead of swallowing failures or faking defaults. Never fabricate benchmark numbers (use `null` or `pending` until measured on real hardware).

## Versioning, Pinning, and Registry Contract
- **Channels:** Default to `stable` (SHA-256-verified GitHub Releases installed side by side under `runtimes/<version>/`). Keep `nightly` (building/tracking `main`) strictly opt-in.
- **Pinned instances:** Pin each instance's exact tuple (`mc`, `marrow`, `host`, `blood`, and mod BLAKE3-256 digests) in `marrow.lock.json`. Never silently upgrade an existing instance's Minecraft version or Marrow major/minor version.
- **Registry v1 (`https://marrowmc.com/registry/v1/`):**
  - Endpoints: `index.json` (compact catalog for browse/search), `mods/<id>.json`, `packs/<id>.json`, `shaders/<id>.json`, and `runtime.json`.
  - Send `Accept-Encoding: gzip, br` and `If-None-Match: <etag>` on every request (`304 Not Modified` returns an empty body). Fetch `index.json` once; fetch item JSON lazily on open.
  - Check `<MARROW_HOME>/store/v1/layers/<aa>/<blake3>` (and exact byte size) before downloading.
  - **Allowed download hosts (v1):** `github.com`, `codeberg.org`, and `gitlab.com` over **HTTPS only**.
  - **Verify before use:** Verify exact byte size and BLAKE3-256 digest on every downloaded archive. Reject any mod archive containing `.dll`, `.so`, `.dylib`, `.exe`, `.class`, `.jar`, or `.wasm` (registry mod `code` archives are source-only; prebuilt `clot-{windows-x86_64,linux-x86_64,macos-arm64}` layers are allowed strictly from `https://github.com/MarrowMC/registry/releases/download/` with matching `sdk_schema_hash`, exact size, and BLAKE3-256).
  - **Surface capabilities clearly:** Show every capability a mod requests (including `.InputWrite`, `.MenuWrite`, `.WorldWrite`, `.Net`, and privileged host capabilities `.Fs`, `.NetRaw`, `.Process`), and warn when an update adds a new capability.

## UI and Design (`docs/design.md`)
`docs/design.md` is the one source for how the launcher looks and reads. `MarrowMC/marrow`'s `site/docs/specs/DESIGN_BIBLE.md` is for the site and for what is drawn in the game. The launcher shares its crimson with both.
- **Palette:** Warm black ground `#0e0d0e`, bone `#ece2cd` for the main key, one crimson `#b81d34` (`#cf253e` under the pointer) for Play and what is live, and `#f2cf76` / `#f17471` / `#6bd586` for warn, danger and ok. Every colour has a name in `launcher/tokens.blood`, and a view paints no other.
- **Geometry:** One corner, `4px`, for keys, fields, rows, pictures and what floats. Keys are raised with a darker lower edge, fields are cut in. No rounded pill toggles or stacks of floating bordered web cards.
- **Typography:** `Geist` for everything the launcher says, `Geist Mono` for codes, folders and compiler errors. No pixel face. Sentence case for labels and headings.
- **Restraint:** Progressive disclosure, co-located controls, crisp `GL_NEAREST` pixel art where applicable, and clean launcher-scale icon readability (`32px` / `48px`). Nothing on a page moves because something was pressed.

## Security and Desktop Etiquette
- **Secrets and auth tokens:** Never commit, log, print, or include in crash reports any Microsoft/Xbox/Minecraft access or refresh tokens, OAuth client secrets, `.env` files, `accounts.json`, or `.marrow/control.json` Bearer tokens. Store user credentials in the OS keychain/credential store (not plaintext).
- **Untrusted external data:** Treat all registry JSON, mod manifests, filenames, URLs, and archives as untrusted input. Inspect archive entries before extracting: reject path traversal (`..`, absolute paths), symlinks, and zip bombs (oversized expansion).
- **Other launchers are read-only:** Never edit or delete a user's existing PrismLauncher (or other launcher) profiles, instances, or saves. Keep imports strictly read-only and run tests against isolated temporary `--gameDir` folders.
- **Headless runs (no focus stealing, silent audio):** When launching headless Minecraft for tests or tooling, set `ALSOFT_DRIVERS=null`, pass `-Dmarrow.headless=true` and `-Dmarrow.mc=26.4.1`, and on Windows use `javaw.exe` with no console window (`CreateNoWindow`).
- **Blood `cdylib` safety:** Never unload a Blood `--cdylib` (`FreeLibrary` / `dlclose`) on any platform; leave replaced modules mapped on hot reload.

## Writing Style and Public-Text Hygiene
- **No em dashes:** Never use em dashes (U+2014) in UI copy, docs, README, comments, commit messages, issues, or PRs.
- **Plain, short, human prose:** Say one thing cleanly in as few words as possible.
- **No AI model IDs or codenames:** Never mention exact AI model IDs, codenames, or early-access/embargoed model names in code, comments, docs, commit messages, issues, or PRs.
- **No hardcoded local paths:** Never commit personal home paths (such as `C:\Users\<name>`, `/Users/<name>`, or `/home/<name>`).
- **Blood portability (when writing `.blood`):** No `let mut`, no `/* */` block comments, no `as` casts, explicit `pub`/`priv` on top-level items and struct fields, and `///` doc comments directly above every `pub` item (no blank line between doc and item). Pass a unique `--db` path under a temp directory on concurrent `blood` runs.

## Licenses and Attribution
- Only include third-party code, icons, fonts, or assets with verified permissive licenses (`MIT`, `BSD`, `Apache-2.0`, `CC0`, `Unlicense`, plus `SIL OFL 1.1` for fonts only). Check for nested non-permissive asset files.
- Preserve upstream `LICENSE` files and copyright notices, and credit original authors.
- **Never commit** Mojang/Minecraft proprietary JARs, assets, or third-party shaderpack `.zip` files.

## PRs, Issues, and Releases
- **PR bodies:** Lead with the user-facing outcome (what changed and why it matters). Include **before/after screenshots or video from the real running app** for UI changes (never HTML/SVG mockups), or real CLI output / measured tables for backend changes.
- **Templates:** Follow the org issue/PR templates in `MarrowMC/.github` and the `gh` CLI guide in `MarrowMC/marrow/CONTRIBUTING.md` (always pass `--body-file` so shells do not strip backticks). Use `Closes #N` to close or `Refs #N` for partial work (avoid `does not close #N`, which still triggers GitHub auto-close).
- **Protected files:** `.github/`, `AGENTS.md`, `CODEOWNERS`, workflows, and shell/build scripts require `@Hona` review per `.github/CODEOWNERS`.
- **Releases:** Every GitHub Release (`vX.Y.Z`, including prereleases) must ship clean, curated, user-facing changelog notes (never empty, never a raw commit dump) and SHA-256 checksums for built binaries.

## Pre-Upload Checklist (Before Pushing v0.0.1 / Going Public)
- [ ] **Zero secrets in files or git history:** No Microsoft/Azure OAuth client secrets (note: public desktop device-code/PKCE client IDs are fine only if intended to be public and have no secret), no Xbox/MC access or refresh tokens, no `accounts.json`, no `.env`, no `.marrow/control.json`, no API keys, no signing keys/certs. If pushing an existing local repo, check earlier commits too (not just `HEAD`).
- [ ] **Zero binaries or build artifacts:** No `.exe`, `.dll`, `.so`, `.dylib`, `.jar`, `.zip`, `.pdb`, `.clot`, `.marrow`, `.db`, `.log`, `.toolchain/`, `.marrow/`, `target/`, `dist/`, or `node_modules/`.
- [ ] **Zero Mojang or non-permissive assets:** No bundled Minecraft JARs/assets, no unlicensed fonts (double-check font license and redistribution rights before committing), and all third-party deps/icons/assets are `MIT`/`BSD`/`Apache-2.0`/`CC0`/`Unlicense` with attribution preserved.
- [ ] **Zero personal paths or PII:** No hardcoded user directories, machine names, emails, or real Minecraft usernames/UUIDs in code, fixtures, or screenshots.
- [ ] **Zero em dashes or model IDs:** Scan tracked files and commit messages for U+2014 and any AI model IDs/codenames (including `Co-Authored-By` or generated footers if they name unreleased models).
- [ ] **Archive & download safety:** HTTPS-only allowlisted hosts, BLAKE3-256 + size check before extraction, source-only check on `.marrow` archives, and zip-slip / symlink / zip-bomb guards.
- [ ] **No destructive writes:** Existing PrismLauncher / `.minecraft` directories are never modified or deleted; instance updates never silently bump MC or Marrow major/minor.
- [ ] **Auth & offline clarity:** No cracked/piracy login bypasses; clearly document the Microsoft OAuth flow (PKCE/device code) and how credentials are stored.
- [ ] **Clean `README.md`:** State current status, supported OS/arch, Minecraft `26.4.1` + JDK 25 target, any non-Blood stack choices, and exact build/run steps.
- [ ] **Hygiene CI passes:** `.github/workflows/hygiene.yml` runs green on the first push/PR.
