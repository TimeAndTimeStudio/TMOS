// TMGit — Phase 3 tests: upload, paths, limits, rollback.
import test, { before, after } from "node:test";
import assert from "node:assert/strict";
import fs from "node:fs/promises";
import path from "node:path";
import net from "node:net";
import { startServer, post, upload, git, exists, tmpIsEmpty } from "./helpers.js";

let server;

before(async () => {
  server = await startServer();
  await post(server.base, "/api/repos", { name: "up" });
});

after(async () => {
  await server.stop();
});

const repoDir = () => path.join(server.reposDir, "up");

test("nested paths are preserved and one upload is one commit", async () => {
  const res = await upload(server.base, "up", [
    { path: "photos/2026/a.jpg", content: "AAA" },
    { path: "photos/b.jpg", content: "BBB" },
  ]);
  assert.equal(res.status, 201);
  assert.equal(res.body.committed, true);
  assert.equal(res.body.fileCount, 2);

  const files = (await git(repoDir(), ["ls-files"])).trim().split("\n").sort();
  assert.deepEqual(files, ["photos/2026/a.jpg", "photos/b.jpg"]);
  assert.equal(await fs.readFile(path.join(repoDir(), "photos/2026/a.jpg"), "utf8"), "AAA");

  const names = (await git(repoDir(), ["show", "--name-only", "--format=", "HEAD"]))
    .trim()
    .split("\n")
    .sort();
  assert.deepEqual(names, ["photos/2026/a.jpg", "photos/b.jpg"]);
});

test("custom message is used verbatim; default is Upload: N files", async () => {
  const a = await upload(server.base, "up", [{ path: "m1.txt", content: "1" }], {
    message: "  my custom subject  ",
  });
  assert.equal(a.body.commit.subject, "my custom subject");

  const b = await upload(server.base, "up", [
    { path: "m2.txt", content: "2" },
    { path: "m3.txt", content: "3" },
  ]);
  assert.equal(b.body.commit.subject, "Upload: 2 files");
});

test("identical re-upload makes no commit; changed content does", async () => {
  const before = Number((await git(repoDir(), ["rev-list", "--count", "HEAD"])).trim());
  const same = await upload(server.base, "up", [{ path: "m1.txt", content: "1" }]);
  assert.equal(same.status, 200);
  assert.equal(same.body.committed, false);
  const mid = Number((await git(repoDir(), ["rev-list", "--count", "HEAD"])).trim());
  assert.equal(mid, before);

  const changed = await upload(server.base, "up", [{ path: "m1.txt", content: "changed" }]);
  assert.equal(changed.body.committed, true);
  const after = Number((await git(repoDir(), ["rev-list", "HEAD", "--count"])).trim());
  assert.equal(after, before + 1);
  const status = await git(repoDir(), ["status", "--porcelain"]);
  assert.equal(status.trim(), "");
});

test("awkward names and CRLF content are committed byte-identically", async () => {
  const crlf = Buffer.from("line1\r\nline2\r\n");
  const res = await upload(server.base, "up", [
    { path: "a b.txt", content: "space" },
    { path: "we[i]rd*.txt", content: "glob" },
    { path: "ünï.txt", content: "unicode" },
    { path: "crlf.txt", content: crlf },
    { path: "empty.txt", content: Buffer.alloc(0) },
  ]);
  assert.equal(res.status, 201);
  const listed = (await git(repoDir(), ["-c", "core.quotepath=false", "ls-files"]))
    .trim()
    .split("\n");
  for (const expected of ["a b.txt", "crlf.txt", "empty.txt", "ünï.txt", "we[i]rd*.txt"]) {
    assert.ok(listed.includes(expected), `missing ${expected} in ${JSON.stringify(listed)}`);
  }
  const onDisk = await fs.readFile(path.join(repoDir(), "crlf.txt"));
  assert.deepEqual(onDisk, crlf);
  const blob = await git(repoDir(), ["show", "HEAD:crlf.txt"]);
  assert.equal(blob.includes("\r\n"), true);
});

test("every path rejection leaves the repository and staging untouched", async () => {
  const logBefore = await git(repoDir(), ["log", "--format=%H"]);
  const headBefore = (await git(repoDir(), ["rev-parse", "HEAD"])).trim();

  const cases = [
    { path: "../evil.txt", code: "INVALID_PATH" },
    { path: "/etc/passwd", code: "INVALID_PATH" },
    { path: "a\\b.txt", code: "INVALID_PATH" },
    { path: "C:/win.txt", code: "INVALID_PATH" },
    { path: "a//b.txt", code: "INVALID_PATH" },
    { path: "./x.txt", code: "INVALID_PATH" },
    { path: ".git/config", code: "INVALID_PATH" },
    { path: ".GIT/x", code: "INVALID_PATH" },
    { path: "sub/.git/x", code: "INVALID_PATH" },
    { path: "nul\u0000byte.txt", code: "INVALID_PATH" },
    { path: "photos", code: "PATH_CONFLICT" },
  ];

  for (const c of cases) {
    const res = await upload(server.base, "up", [{ path: c.path, content: "x" }]);
    assert.equal(res.body.code, c.code, `path: ${JSON.stringify(c.path)}`);
  }

  const dup = await upload(server.base, "up", [
    { path: "dup.txt", content: "1" },
    { path: "dup.txt", content: "2" },
  ]);
  assert.equal(dup.body.code, "DUPLICATE_PATH");

  const noPath = await (async () => {
    const fd = new FormData();
    fd.append("file", new Blob(["x"]), "f.txt");
    const res = await fetch(`${server.base}/api/repos/up/uploads`, {
      method: "POST",
      headers: { "X-TMGit-Request": "1" },
      body: fd,
    });
    return { status: res.status, body: await res.json() };
  })();
  assert.equal(noPath.body.code, "INVALID_REQUEST");

  const wrongType = await fetch(`${server.base}/api/repos/up/uploads`, {
    method: "POST",
    headers: { "X-TMGit-Request": "1", "Content-Type": "application/json" },
    body: "{}",
  });
  assert.equal(wrongType.status, 415);

  const logAfter = await git(repoDir(), ["log", "--format=%H"]);
  assert.equal(logAfter, logBefore);
  assert.equal((await git(repoDir(), ["rev-parse", "HEAD"])).trim(), headBefore);
  assert.equal((await git(repoDir(), ["status", "--porcelain"])).trim(), "");
  assert.equal(await tmpIsEmpty(server.tmpDir), true);
});

test("file-vs-directory conflict returns PATH_CONFLICT and changes nothing", async () => {
  const clash = await upload(server.base, "up", [{ path: "photos/2026", content: "x" }]);
  assert.equal(clash.body.code, "PATH_CONFLICT");
  assert.equal((await git(repoDir(), ["status", "--porcelain"])).trim(), "");
});

test("too many files is rejected", async () => {
  process.env.MAX_FILES = "10";
  const small = await startServer();
  try {
    await post(small.base, "/api/repos", { name: "many" });
    const res = await fetch(`${small.base}/api/repos/many/uploads`, {
      method: "POST",
      headers: { "X-TMGit-Request": "1" },
      body: (() => {
        const fd = new FormData();
        for (let i = 0; i < 12; i++) {
          fd.append("path", `f${i}.txt`);
          fd.append("file", new Blob(["x"]), `f${i}.txt`);
        }
        return fd;
      })(),
    });
    const data = await res.json();
    assert.equal(data.code, "TOO_MANY_FILES");
    assert.equal((await git(path.join(small.reposDir, "many"), ["status", "--porcelain"])).trim(), "");
    assert.equal(await tmpIsEmpty(small.tmpDir), true);
  } finally {
    delete process.env.MAX_FILES;
    await small.stop();
  }
});

test("an oversized file is rejected with FILE_TOO_LARGE", async () => {
  const small = await startServer();
  try {
    await post(small.base, "/api/repos", { name: "big" });
    await small.stop({ keepData: true });
    // Restart the same data directory with a 1 MB per-file limit.
    process.env.MAX_FILE_MB = "1";
    const tiny = await startServer({ dataDir: small.dataDir });
    try {
      const res = await upload(tiny.base, "big", [
        { path: "big.bin", content: Buffer.alloc(2 * 1024 * 1024, 7) },
      ]);
      assert.equal(res.body.code, "FILE_TOO_LARGE");
      assert.equal(await tmpIsEmpty(tiny.tmpDir), true);
      const dir = path.join(tiny.reposDir, "big");
      assert.equal(await exists(path.join(dir, "big.bin")), false);
      assert.equal((await git(dir, ["status", "--porcelain"])).trim(), "");
    } finally {
      delete process.env.MAX_FILE_MB;
      await tiny.stop({ keepData: true });
    }
  } finally {
    await fs.rm(small.dataDir, { recursive: true, force: true }).catch(() => {});
  }
});

test("dirty repository refuses uploads with REPO_DIRTY", async () => {
  await post(server.base, "/api/repos", { name: "dirty" });
  const dir = path.join(server.reposDir, "dirty");
  await fs.writeFile(path.join(dir, "stray.txt"), "external edit");
  const res = await upload(server.base, "dirty", [{ path: "a.txt", content: "x" }]);
  assert.equal(res.body.code, "REPO_DIRTY");
  assert.equal(await exists(path.join(dir, "a.txt")), false);
  assert.equal((await git(dir, ["log", "--format=%H"])).trim().split("\n").length, 1);
});

test("parallel uploads to one repository serialize without corruption", async () => {
  await post(server.base, "/api/repos", { name: "par" });
  const results = await Promise.all(
    Array.from({ length: 6 }, (_, i) =>
      upload(server.base, "par", [{ path: `f${i}.txt`, content: `content-${i}` }]),
    ),
  );
  assert.ok(results.every((r) => r.status === 201 || r.body.code === "REPO_BUSY"));
  const dir = path.join(server.reposDir, "par");
  assert.equal((await git(dir, ["status", "--porcelain"])).trim(), "");
  const files = (await git(dir, ["ls-files"])).trim().split("\n").sort();
  assert.deepEqual(
    files,
    ["f0.txt", "f1.txt", "f2.txt", "f3.txt", "f4.txt", "f5.txt"],
  );
  const count = Number((await git(dir, ["rev-list", "--count", "HEAD"])).trim());
  assert.equal(count, 7); // 1 initial + 6 uploads
  const fsck = await git(dir, ["fsck", "--no-progress"]);
  assert.equal(fsck.includes("error"), false);
});

test("an aborted upload leaves no staging and no repository change", async () => {
  await post(server.base, "/api/repos", { name: "abort" });
  const dir = path.join(server.reposDir, "abort");
  const headBefore = (await git(dir, ["rev-parse", "HEAD"])).trim();

  // Raw socket: send a multipart body that never finishes, then hang up.
  await new Promise((resolve, reject) => {
    const socket = net.connect(server.port, "127.0.0.1", () => {
      const boundary = "----tmgitboundary";
      const head =
        `POST /api/repos/abort/uploads HTTP/1.1\r\n` +
        `Host: 127.0.0.1:${server.port}\r\n` +
        `X-TMGit-Request: 1\r\n` +
        `Content-Type: multipart/form-data; boundary=${boundary}\r\n` +
        `Content-Length: 99999999\r\n` +
        `Connection: close\r\n\r\n` +
        `--${boundary}\r\nContent-Disposition: form-data; name="path"\r\n\r\nbig.bin\r\n` +
        `--${boundary}\r\nContent-Disposition: form-data; name="file"; filename="f"\r\n` +
        `Content-Type: application/octet-stream\r\n\r\n`;
      socket.write(head);
      socket.write(Buffer.alloc(256 * 1024, 65));
      setTimeout(() => {
        socket.destroy();
        resolve();
      }, 80);
    });
    socket.on("error", reject);
  });

  await new Promise((r) => setTimeout(r, 800));
  assert.equal(await tmpIsEmpty(server.tmpDir), true);
  assert.equal((await git(dir, ["rev-parse", "HEAD"])).trim(), headBefore);
  assert.equal((await git(dir, ["status", "--porcelain"])).trim(), "");
});
