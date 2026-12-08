// E1: the phone page's in-browser packer (sha256 + buildMapk) must produce
// packages the device installer accepts. Extracts the functions from
// Desk/web/index.html and writes a package for repo_test --install.
// Run: node Desk/test/page_pack_test.js <out.mapk>
const fs = require("fs");
const path = require("path");
const html = fs.readFileSync(path.join(__dirname, "..", "web", "index.html"), "utf8");
const js = html.match(/<script>([\s\S]*)<\/script>/)[1];
const pick = (start, end) => js.slice(js.indexOf(start), js.indexOf(end));
const code = pick("const K=new Uint32Array", "const TPL=");
const crypto = require("crypto");
const fn = new Function("TextEncoder", code + "; return {sha256, buildMapk, hex};");
const { sha256, buildMapk, hex } = fn(TextEncoder);
let fails = 0;
for (const n of [0, 1, 55, 56, 63, 64, 65, 1000, 70000]) {
  const b = crypto.randomBytes(n);
  const want = crypto.createHash("sha256").update(b).digest("hex");
  if (hex(sha256(new Uint8Array(b))) !== want) { console.log("sha256 mismatch at", n); fails++; }
}
const src = new TextEncoder().encode('function draw() gfx.clear(0) gfx.text("hi", 0, 0, 65535) end\n');
const pkg = buildMapk({ id: "page.test", name: "Page Test", version: "1.0.0", api: 1, category: "tool",
                        color: "#3A7BD5", caps: ["led"], mem_kb: 48, storage_kb: 2 }, [["main.lua", src]]);
fs.writeFileSync(process.argv[2], Buffer.from(pkg));
console.log(fails ? "page_pack_test: FAILED" : "page_pack_test: sha256 ok, package written (" + pkg.length + " bytes)");
process.exit(fails ? 1 : 0);
