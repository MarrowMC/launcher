// Writes the catalogue the launcher ships with, from a checkout of MarrowMC/marrow and one of
// MarrowMC/registry: bun catalogue.mjs MARROW REGISTRY, after `bun scripts/gen_registry.ts` in
// MARROW/site with REGISTRY_DIR set to REGISTRY. It is only what is shown before the live one
// arrives, and it carries the words and pictures the registry has no place for yet.
import { copyFileSync, existsSync, readFileSync, readdirSync, writeFileSync } from "node:fs"
import { execFileSync } from "node:child_process"
import { pathToFileURL } from "node:url"
const [marrow, registry] = process.argv.slice(2)
const { CATALOG_MODS, CATALOG_PACKS } = await import(pathToFileURL(`${marrow}/site/src/data/catalogData.ts`))
const root = new URL("../launcher/", import.meta.url).pathname.slice(1)
const read = (p) => JSON.parse(readFileSync(p, "utf8"))
// Pictures the launcher already keeps under a name of its own.
const known = { "standalone-sunset-comp": "dusk", "standalone-sunset-solas": "violet", "standalone-sunset-unbound": "amber", "standalone-sunset-vanilla": "vanilla", "factory-cross-mod-poster": "factory" }
const file = (src) => src.split("/").pop().replace(/\.webp$/, "")
const name = (src) => known[file(src)] ?? file(src)
const media = new Map()
const art = (m) => { const n = name(m.src); if (!media.has(n) || m.focus) media.set(n, { file: file(m.src), focus: m.focus ?? "50% 50%", zoom: m.zoom ?? 1.15 }); return n }
// Written for the launcher, where the site has no field for it.
const extra = {
  bloodstream: {
    // Its own pictures have none from the same spot as a vanilla one, and that is what tells most.
    before: "vanilla", same: ["dusk"], also: [{ src: "standalone-sunset-comp.webp", caption: "The warm sunset preset, against vanilla." }],
    presses: [{ key: "B", does: "Open the shader drawer" }, { key: "Esc", does: "Close it" }],
  },
}
// Where the subject is in captures whose middle is not it.
const aim = { "standalone-laserio-beams": ["36% 60%", 3], "mod-rs2-blocks": ["50% 47%", 1.9], "mod-enderio-conduit": ["50% 55%", 1.7], "bench-marrow-mdi": ["50% 45%", 1.2] }
// Mods of others keep their pictures with themselves. The launcher fetches those when it is online.
const ours = (m) => m && existsSync(`${marrow}/site/public/media/${file(m.src)}.webp`)
// In the registry's own order, so that nothing in the list moves when its answer arrives.
const mods = [...CATALOG_MODS].sort((a, b) => (a.id < b.id ? -1 : 1)).map((m) => {
  const more = extra[m.id] ?? {}
  if (ours(m.cover)) art(m.cover)
  if (more.before) art({ src: "standalone-sunset-vanilla.webp" })
  const { schema, owners, versions, ...e } = read(`${registry}/mods/${m.id}.json`)
  // Which systems it is built for is all the launcher reads of its files.
  return { ...e, versions: versions.map((v) => ({ ...v, layers: v.layers.map((l) => ({ kind: l.kind })) })), about: m.overview, does: m.highlights, before: more.before ?? "", presses: more.presses ?? [],
    shots: [...m.gallery.slice(0, 1), ...(more.also ?? []), ...m.gallery.slice(1)].filter(ours).map((g) => ({ art: art(g), title: g.caption ?? "", same_spot: (more.same ?? []).includes(name(g.src)) })) }
})
// The systems that every mod of a pack's newest version is built for, as the registry's index says it.
const builds = (versions) => {
  const each = versions.filter((v) => !v.yanked).at(-1).mods.map((m) => {
    const at = read(`${registry}/mods/${m.id}.json`).versions.find((v) => v.version === m.version)
    return (at?.layers ?? []).filter((l) => l.kind.startsWith("clot-")).map((l) => l.kind.slice(5))
  })
  // One mod can have several files for a system, each for another Marrow.
  return each.length ? [...new Set(each.reduce((all, one) => all.filter((b) => one.includes(b))))].sort() : []
}
const packs = CATALOG_PACKS.map((p) => { if (ours(p.banner)) art(p.banner); const { schema, owners, ...e } = read(`${registry}/packs/${p.id}.json`); return { ...e, builds: builds(e.versions), about: p.overview } })
// Those inside Bloodstream come first, in its own order. Their pictures stay on the site, and the
// launcher fetches them like those of any new shader.
const listed = readdirSync(`${registry}/shaders`).filter((f) => f.endsWith(".json")).map((f) => read(`${registry}/shaders/${f}`))
const inside = listed.filter((e) => e.kind === "signature").sort((a, b) => (a.preset ?? Number.MAX_SAFE_INTEGER) - (b.preset ?? Number.MAX_SAFE_INTEGER))
const looks = listed.filter((e) => e.kind !== "signature")
for (const e of looks) for (const src of [e.before, e.after]) if (src) art({ src })
const shaders = [...inside, ...looks].map(({ schema, owners, preset, category, ...e }) => e)
writeFileSync(`${root}catalogue.json`, JSON.stringify({ schema: 1, mc: read(`${registry}/runtime.json`).mc, mods, packs, shaders }, null, 1))
for (const [n, at] of media) {
  if (aim[n]) [at.focus, at.zoom] = aim[n]
  copyFileSync(`${marrow}/site/public/media/${at.file}.webp`, `${root}art/${n}.webp`)
  // One that is there was looked at, and the site's own framing is for its large pictures.
  if (!aim[n] && existsSync(`${root}art/${n}-icon.png`)) continue
  execFileSync("python", ["-I", new URL("icon.py", import.meta.url).pathname.slice(1), `${root}art/${n}.webp`, `${root}art/${n}-icon.png`, ...at.focus.replaceAll("%", "").split(" "), String(at.zoom)])
}
console.log(`${mods.length} mods, ${packs.length} packs, ${shaders.length} shaders, ${media.size} pictures`)
