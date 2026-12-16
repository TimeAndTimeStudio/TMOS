// TMGit — Phase 5 tests: security guards, hooks, injection, audits.
import test, { before, after } from "node:test";
import assert from "node:assert/strict";
import fs from "node:fs/promises";
import path from "node:path";
import { spawn } from "node:child_process";
import {
  startServer,
  get,
  post,
  upload,
  git,
  rawRequest,
  ROOT,
} from "./helpers.js";

let server;

before(async () => {
  server = await startServer();
  await post(server.base, "/api/repos", { name: "sec" });
});

after(async () => {
  await server.stop();
});

test("a foreign Host header is rejected with 403", async () => {
  const raw = await rawRequest(server.port, [
    "GET /api/config HTTP/1.1",
    "Host: evil.example.com",
    "Connection: close",
  ]);
  assert.match(raw, /^HTTP\/1\.1 403 /);

  const good = await rawRequest(server.port, [
    "GET /api/config HTTP/1.1",
    `Host: 127.0.0.1:${server.port}`,
    "Connection: close",
  ]);
  assert.match(good, /^HTTP\/1\.1 200 /);
});

test("a foreign Origin is rejected with 403", async () => {
  const res = await post(
    server.base,
    "/api/repos",
    { name: "anything" },
    { Origin: "http://evil.com" },
  );
  assert.equal(res.status, 403);
  assert.equal(res.body.code, "FORBIDDEN_ORIGIN");

  const allowed = await post(
    server.base,
    "/api/repos",
    { name: "legit" },
    { Origin: `http://127.0.0.1:${server.port}` },
  );
  assert.equal(allowed.status, 201);
});

test("non-GET requests without X-TMGit-Request are rejected", async () => {
  const res = await fetch(`${server.base}/api/repos`, {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify({ name: "sneaky" }),
  });
  assert.equal(res.status, 403);
  assert.equal((await res.json()).code, "FORBIDDEN_ORIGIN");
});

test("a cross-origin multipart POST to the upload endpoint is blocked", async () => {
  const fd = new FormData();
  fd.append("path", "evil.txt");
  fd.append("file", new Blob(["evil"]), "evil.txt");

  // 1. With the custom header but a foreign Origin.
  const withOrigin = await fetch(`${server.base}/api/repos/sec/uploads`, {
    method: "POST",
    headers: { "X-TMGit-Request": "1", Origin: "https://attacker.example" },
    body: fd,
  });
  assert.equal(withOrigin.status, 403);

  // 2. Without the custom header (a plain HTML form cannot add one).
  const plainForm = await fetch(`${server.base}/api/repos/sec/uploads`, {
    method: "POST",
    headers: { "Content-Type": "multipart/form-data; boundary=xyz" },
    body: `--xyz\r\nContent-Disposition: form-data; name="path"\r\n\r\nevil.txt\r\n--xyz--\r\n`,
  });
  assert.equal(plainForm.status, 403);

  const status = await git(path.join(server.reposDir, "sec"), ["status", "--porcelain"]);
  assert.equal(status.trim(), "");
});

test("no CORS headers are ever sent", async () => {
  for (const urlPath of ["/", "/api/config", "/api/repos"]) {
    const res = await get(server.base, urlPath);
    assert.equal(res.headers.get("access-control-allow-origin"), null, urlPath);
    assert.equal(res.headers.get("access-control-allow-credentials"), null, urlPath);
  }
});

test("response security headers are present", async () => {
  const page = await get(server.base, "/");
  assert.match(page.headers.get("content-security-policy") || "", /default-src 'self'/);
  assert.match(page.headers.get("content-security-policy") || "", /frame-ancestors 'none'/);
  assert.equal(page.headers.get("x-content-type-options"), "nosniff");
  assert.equal(page.headers.get("referrer-policy"), "no-referrer");

  const api = await get(server.base, "/api/config");
  assert.equal(api.headers.get("cache-control"), "no-store");
  assert.equal(api.headers.get("x-content-type-options"), "nosniff");
});

test("unknown API routes are JSON 404 and known routes 405", async () => {
  const unknown = await get(server.base, "/api/nothing");
  assert.equal(unknown.status, 404);
  assert.equal(unknown.body.code, "NOT_FOUND");

  const wrongMethod = await fetch(`${server.base}/api/repos`, { method: "DELETE" });
  assert.equal(wrongMethod.status, 403); // custom-header guard runs first
  const body = await wrongMethod.json();
  assert.equal(body.code, "FORBIDDEN_ORIGIN");

  const allowedMethod = await fetch(`${server.base}/api/config`, {
    method: "DELETE",
    headers: { "X-TMGit-Request": "1" },
  });
  assert.equal(allowedMethod.status, 405);
  assert.equal((await allowedMethod.json()).code, "METHOD_NOT_ALLOWED");
});

test("injection-style repository names are inert", async () => {
  const names = [
    "a;rm -rf /",
    "a$(whoami)",
    "a`id`",
    'a"|id',
    "a&&id",
    "$HOME",
    "--upload-pack=x",
  ];
  for (const name of names) {
    const res = await post(server.base, "/api/repos", { name });
    assert.equal(res.status, 400, name);
    assert.equal(res.body.code, "INVALID_REPO_NAME", name);
  }
  const entries = await fs.readdir(server.reposDir);
  assert.ok(!entries.some((e) => e.includes("$") || e.includes(";") || e.includes("`")));
});

test("hooks planted in a repository never run", async () => {
  const dir = path.join(server.reposDir, "sec");
  const hooks = path.join(dir, ".git", "hooks");
  await fs.mkdir(hooks, { recursive: true });
  const marker = path.join(server.dataDir, "hook-ran");
  const script = `#!/bin/sh\ntouch "${marker}"\n`;
  for (const name of ["pre-commit", "post-commit", "pre-receive"]) {
    await fs.writeFile(path.join(hooks, name), script, { mode: 0o755 });
  }

  const res = await upload(server.base, "sec", [{ path: "hooked.txt", content: "x" }]);
  assert.equal(res.status, 201);

  // Revert exercises the commit-tree / reset path as well.
  const list = await get(server.base, "/api/repos/sec/commits");
  const root = list.body.commits.find((c) => c.isRoot);
  const reverted = await post(server.base, "/api/repos/sec/revert", { commit: root.hash });
  assert.equal(reverted.status, 201);

  assert.equal(await fs.access(marker).then(() => true).catch(() => false), false);
});

test("server refuses to start when Git is unavailable", async () => {
  const child = spawn(process.execPath, [path.join(ROOT, "server", "index.js")], {
    cwd: ROOT,
    env: { ...process.env, GIT_BIN: "/nonexistent/git-binary", PORT: "0" },
    stdio: ["ignore", "pipe", "pipe"],
  });
  let out = "";
  child.stdout.on("data", (d) => (out += d));
  child.stderr.on("data", (d) => (out += d));
  const code = await new Promise((resolve) => child.on("exit", resolve));
  assert.equal(code, 1);
  assert.match(out, /Git is not installed/i);
});

test("server starts with a clear error when Git is too old", async () => {
  const fake = path.join(server.dataDir, "fake-git");
  await fs.writeFile(fake, "#!/bin/sh\necho 'git version 2.20.0'\n", { mode: 0o755 });
  const child = spawn(process.execPath, [path.join(ROOT, "server", "index.js")], {
    cwd: ROOT,
    env: { ...process.env, GIT_BIN: fake, PORT: "0" },
    stdio: ["ignore", "pipe", "pipe"],
  });
  let out = "";
  child.stdout.on("data", (d) => (out += d));
  child.stderr.on("data", (d) => (out += d));
  const code = await new Promise((resolve) => child.on("exit", resolve));
  assert.equal(code, 1);
  assert.match(out, /too old/i);
});

test("stale staging content is removed at startup", async () => {
  const dataDir = await fs.mkdtemp(path.join(process.env.TMPDIR || "/tmp", "tmgit-stale-"));
  await fs.mkdir(path.join(dataDir, "tmp", "leftover"), { recursive: true });
  await fs.writeFile(path.join(dataDir, "tmp", "leftover", "0"), "stale");
  const fresh = await startServer({ dataDir });
  try {
    assert.deepEqual(await fs.readdir(path.join(dataDir, "tmp")), []);
  } finally {
    await fresh.stop({ keepData: true });
    await fs.rm(dataDir, { recursive: true, force: true }).catch(() => {});
  }
});

test("source audit: no shell, no forbidden Git commands, no dependencies", async () => {
  const serverDir = path.join(ROOT, "server");
  const files = (await fs.readdir(serverDir)).filter((f) => f.endsWith(".js"));
  const sources = {};
  for (const f of files) sources[f] = await fs.readFile(path.join(serverDir, f), "utf8");

  for (const [name, src] of Object.entries(sources)) {
    assert.equal(/\bexec\s*\(/.test(src), false, `${name} uses exec()`);
    assert.equal(/shell:\s*true/.test(src), false, `${name} uses a shell`);
    assert.equal(/child_process.*execSync/s.test(src), false, `${name} uses execSync`);
  }

  const forbidden =
    /"(push|pull|fetch|merge|rebase|cherry-pick|clone|remote|stash|submodule|switch|checkout|branch|reset\s+--hard\s+[0-9a-f]{7,})"/;
  for (const [name, src] of Object.entries(sources)) {
    assert.equal(forbidden.test(src), false, `${name} contains a forbidden command`);
  }

  const pkg = JSON.parse(await fs.readFile(path.join(ROOT, "package.json"), "utf8"));
  assert.deepEqual(Object.keys(pkg.dependencies ?? {}).sort(), []);
  assert.deepEqual(Object.keys(pkg.devDependencies ?? {}).sort(), []);

  // No external requests: the front end references only same-origin assets.
  const html = await fs.readFile(path.join(ROOT, "public", "index.html"), "utf8");
  assert.equal(/https?:\/\//.test(html.replace(/<!--[\s\S]*?-->/g, "")), false);
  const jsDir = path.join(ROOT, "public", "js");
  const jsFiles = [];
  for (const entry of await fs.readdir(jsDir, { withFileTypes: true })) {
    if (entry.isDirectory()) {
      for (const f of await fs.readdir(path.join(jsDir, entry.name))) {
        jsFiles.push(path.join(jsDir, entry.name, f));
      }
    } else jsFiles.push(path.join(jsDir, entry.name));
  }
  for (const file of jsFiles) {
    const src = await fs.readFile(file, "utf8");
    assert.equal(/https?:\/\/(?!127\.0\.0\.1)/.test(src), false, `${file} has an external URL`);
  }
  const css = await fs.readFile(path.join(ROOT, "public", "css", "app.css"), "utf8");
  assert.equal(/https?:\/\//.test(css), false, "app.css has an external URL");
});

test("the two icons are served and the title icon carries a background", async () => {
  const favicon = await fetch(`${server.base}/img/favicon.svg`);
  const logo = await fetch(`${server.base}/img/logo.svg`);
  assert.equal(favicon.status, 200);
  assert.equal(logo.status, 200);
  const faviconText = await favicon.text();
  const logoText = await logo.text();
  assert.match(faviconText, /fill="#000000"/); // background icon → tab/title
  assert.doesNotMatch(logoText, /fill="#000000"/); // no background → system + pages
  assert.equal(favicon.headers.get("content-type").includes("svg"), true);

  const page = await get(server.base, "/");
  assert.match(page.body, /img\/favicon\.svg/);
  assert.match(page.body, /img\/logo\.svg/);
});
