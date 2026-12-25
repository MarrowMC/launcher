// A release service for one test on this computer. It signs with a key made on the spot, listens on
// 127.0.0.1 only, and forgets everything when it ends. Never point it at a real key.
//
//   node update-trial.mjs key <folder>                                   makes key.pem, prints the public half
//   node update-trial.mjs serve <folder> <port> [--redirect]             serves what `offer` left there
//   node update-trial.mjs offer <folder> <port> <channel> <version> <build> <archive> [target]
import { createHash, createPrivateKey, createPublicKey, generateKeyPairSync, sign } from "node:crypto"
import { mkdirSync, readFileSync, writeFileSync, existsSync, appendFileSync, statSync } from "node:fs"
import { createServer } from "node:http"
import { join, resolve, sep } from "node:path"

const [what, dir, port, channel, version, build, archive, targetArg] = process.argv.slice(2)
const DOMAIN = Buffer.from("marrow-update-v1\0", "utf8")
const sha = (b) => createHash("sha256").update(b).digest("hex")

function matchesEtag(header, etag) {
  if (!header) return false
  return header.split(",").some((part) => {
    const item = part.trim()
    if (item === "*") return true
    return (item.startsWith("W/") ? item.slice(2) : item) === etag
  })
}

if (what === "key") {
  mkdirSync(dir, { recursive: true })
  const { privateKey } = generateKeyPairSync("ed25519")
  writeFileSync(join(dir, "key.pem"), privateKey.export({ type: "pkcs8", format: "pem" }))
  console.log(createPublicKey(privateKey).export({ type: "spki", format: "der" }).subarray(-32).toString("hex"))
} else if (what === "offer") {
  const target = targetArg || "windows-x86_64"
  const origin = `http://127.0.0.1:${port}`
  const name = `marrow-launcher-${version}-${target}.zip`
  const bytes = readFileSync(archive)
  const digest = sha(bytes)
  const at = `/release/marrow/files/${digest}`
  mkdirSync(join(dir, "www", at), { recursive: true })
  writeFileSync(join(dir, "www", at, name), bytes)
  const zip = { url: `${origin}${at}/${name}`, size: bytes.length, sha256: digest }
  const says = Buffer.from(JSON.stringify({
    app: "marrow",
    artifact: "desktop",
    channel,
    version,
    build: Number(build),
    files: 1,
    targets: { [target]: { sha256: zip.sha256, size: zip.size } },
  }) + "\n")
  const sig = sign(null, Buffer.concat([DOMAIN, says]), createPrivateKey(readFileSync(join(dir, "key.pem"))))
  const feed = {
    schema: 1,
    app: "marrow",
    artifact: "desktop",
    channel,
    sequence: Number(build),
    published_at: new Date().toISOString(),
    release: {
      version,
      rollout_percent: 100,
      revoked_versions: [],
      statement: says.toString("base64url"),
      signature: sig.toString("hex"),
      targets: { [target]: zip },
      downloads: { [target]: { name, size: zip.size, sha256: zip.sha256 } },
    },
  }
  mkdirSync(join(dir, "www/release/marrow/desktop"), { recursive: true })
  writeFileSync(join(dir, "www/release/marrow/desktop", `${channel}.json`), JSON.stringify(feed, null, 2))
} else if (what === "serve") {
  const redirect = process.argv.includes("--redirect")
  const www = resolve(dir, "www")
  mkdirSync(www, { recursive: true })
  createServer((q, r) => {
    const pathname = new URL(q.url, "http://127.0.0.1").pathname
    const log = (status) => {
      appendFileSync(
        join(dir, "asked.log"),
        `${q.method} ${q.url} status=${status} range=${q.headers.range ?? ""} inm=${q.headers["if-none-match"] ?? ""} ua=${q.headers["user-agent"] ?? ""}\n`,
      )
    }
    if (redirect && pathname.startsWith("/release/marrow/files/")) {
      const rest = pathname.slice("/release/marrow/files/".length)
      log(302)
      return r.writeHead(302, { location: `http://127.0.0.1:${port}/cdn/${rest}`, "content-length": 0 }).end()
    }
    const rel = pathname.startsWith("/cdn/") ? `/release/marrow/files/${pathname.slice(5)}` : pathname
    const full = resolve(www, `.${rel}`)
    if (!full.startsWith(www + sep) || !existsSync(full) || !statSync(full).isFile()) {
      log(404)
      return r.writeHead(404).end()
    }
    const all = readFileSync(full)
    if (pathname.startsWith("/release/marrow/desktop/") && pathname.endsWith(".json")) {
      const etag = `"${sha(all)}"`
      const cacheControl = "private, no-cache, max-age=0, must-revalidate"
      if (matchesEtag(q.headers["if-none-match"], etag)) {
        log(304)
        return r.writeHead(304, { etag, "cache-control": cacheControl }).end()
      }
      log(200)
      return r.writeHead(200, {
        "content-type": "application/json; charset=utf-8",
        "content-length": all.length,
        etag,
        "cache-control": cacheControl,
      }).end(all)
    }
    const rangeMatch = /^bytes=(\d+)-$/.exec(q.headers.range ?? "")
    const from = rangeMatch ? Number(rangeMatch[1]) : 0
    if (rangeMatch && from >= all.length) {
      log(416)
      return r.writeHead(416, { "content-range": `bytes */${all.length}`, "content-length": 0 }).end()
    }
    const status = from ? 206 : 200
    log(status)
    r.writeHead(status, {
      "content-length": all.length - from,
      ...(from && { "content-range": `bytes ${from}-${all.length - 1}/${all.length}` }),
    }).end(all.subarray(from))
  }).listen(Number(port), "127.0.0.1")
}
