// A release service for one test on this computer. It signs with a key made on the spot, listens on
// 127.0.0.1 only, and forgets everything when it ends. Never point it at a real key.
//
//   node update-trial.mjs key <folder>                       makes key.pem, prints the public half
//   node update-trial.mjs serve <folder> <port>              serves what `offer` left there
//   node update-trial.mjs offer <folder> <port> <channel> <version> <build> <archive>
import { createHash, createPrivateKey, createPublicKey, generateKeyPairSync, sign } from "node:crypto"
import { mkdirSync, readFileSync, writeFileSync, existsSync, appendFileSync } from "node:fs"
import { createServer } from "node:http"
import { join } from "node:path"

const [what, dir, port, channel, version, build, archive] = process.argv.slice(2)
const sha = (b) => createHash("sha256").update(b).digest("hex")

if (what === "key") {
  mkdirSync(dir, { recursive: true })
  const { privateKey } = generateKeyPairSync("ed25519")
  writeFileSync(join(dir, "key.pem"), privateKey.export({ type: "pkcs8", format: "pem" }))
  console.log(createPublicKey(privateKey).export({ type: "spki", format: "der" }).subarray(-32).toString("hex"))
} else if (what === "offer") {
  const origin = `http://127.0.0.1:${port}`
  const put = (name, bytes) => {
    const at = `/release/marrow/files/${sha(bytes)}`
    mkdirSync(join(dir, "www", at), { recursive: true })
    writeFileSync(join(dir, "www", at, name), bytes)
    return { url: `${origin}${at}/${name}`, size: bytes.length, sha256: sha(bytes) }
  }
  const zip = put("marrow.zip", readFileSync(archive))
  const says = Buffer.from(JSON.stringify({ app: "marrow", artifact: "desktop", channel, version, build: Number(build), files: 1, targets: { "windows-x64": zip.sha256 } }))
  const sig = sign(null, says, createPrivateKey(readFileSync(join(dir, "key.pem"))))
  const feed = {
    schema: 1, app: "marrow", artifact: "desktop", channel, sequence: Number(build), published_at: new Date().toISOString(),
    release: { version, rollout_percent: 100, required: false, distributions: [{ kind: "direct" }], targets: { "windows-x64": zip, "update-json": put("update.json", says), "update-sig": put("update.sig", sig) } },
  }
  mkdirSync(join(dir, "www/release/marrow/desktop"), { recursive: true })
  writeFileSync(join(dir, "www/release/marrow/desktop", `${channel}.json`), JSON.stringify(feed, null, 2))
} else if (what === "serve") {
  createServer((q, r) => {
    appendFileSync(join(dir, "asked.log"), `${q.method} ${q.url} ${q.headers.range ?? ""}\n`)
    const path = join(dir, "www", new URL(q.url, "http://x").pathname)
    if (!existsSync(path)) return r.writeHead(404).end()
    const all = readFileSync(path)
    const from = Number(/^bytes=(\d+)-$/.exec(q.headers.range ?? "")?.[1] ?? 0)
    r.writeHead(from ? 206 : 200, { "content-length": all.length - from, ...(from && { "content-range": `bytes ${from}-${all.length - 1}/${all.length}` }) }).end(all.subarray(from))
  }).listen(Number(port), "127.0.0.1")
}
