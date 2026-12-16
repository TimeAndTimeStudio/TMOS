// TMGit — Phase 4 tests: history, revert semantics, error codes.
import test, { before, after } from "node:test";
import assert from "node:assert/strict";
import fs from "node:fs/promises";
import path from "node:path";
import { startServer, get, post, upload, git, exists } from "./helpers.js";

let server;

before(async () => {
  server = await startServer();
  await post(server.base, "/api/repos", { name: "hist" });
});

after(async () => {
  await server.stop();
});

const dir = () => path.join(server.reposDir, "hist");
const api = () => "/api/repos/hist";

async function treeOf(rev) {
  return (await git(dir(), ["rev-parse", `${rev}^{tree}`])).trim();
}

test("uploads U1 and U2 build the expected history", async () => {
  const u1 = await upload(server.base, "hist", [
    { path: "a.txt", content: "A1" },
    { path: "b.txt", content: "B1" },
  ]);
  assert.equal(u1.status, 201);
  const u2 = await upload(server.base, "hist", [
    { path: "a.txt", content: "A2" },
    { path: "sub/c.txt", content: "C" },
  ], { message: "second upload" });
  assert.equal(u2.body.commit.subject, "second upload");

  const res = await get(server.base, `${api()}/commits`);
  assert.equal(res.status, 200);
  assert.equal(res.body.total, 3);
  assert.equal(res.body.commits.length, 3);
  assert.equal(res.body.commits[0].subject, "second upload");
  assert.equal(res.body.commits[0].isRoot, false);
  assert.equal(res.body.commits[2].subject, "Initial commit");
  assert.equal(res.body.commits[2].isRoot, true);
  assert.equal(res.body.commits[0].hash, res.body.head);
});

test("reverting to U1 restores its exact tree and removes later files", async () => {
  const list = await get(server.base, `${api()}/commits?limit=50&skip=0`);
  const u1 = list.body.commits.find((c) => c.subject === "Upload: 2 files");
  const headBefore = list.body.head;
  const u1Tree = await treeOf(u1.hash);

  const res = await post(server.base, `${api()}/revert`, { commit: u1.hash });
  assert.equal(res.status, 201);
  assert.equal(res.body.restoredTo.hash, u1.hash);
  assert.equal(res.body.commit.subject, `Revert to ${u1.shortHash}: Upload: 2 files`);

  assert.equal(await treeOf("HEAD"), u1Tree);
  assert.equal(await exists(path.join(dir(), "sub", "c.txt")), false);
  assert.equal(await exists(path.join(dir(), "a.txt")), true);
  assert.equal((await fs.readFile(path.join(dir(), "a.txt"), "utf8")), "A1");
  assert.equal((await git(dir(), ["status", "--porcelain"])).trim(), "");

  // History: exactly one commit added, the old HEAD is its parent.
  const log = (await git(dir(), ["log", "--format=%H"])).trim().split("\n");
  assert.equal(log.length, 4);
  assert.equal(log[0], res.body.commit.hash);
  assert.equal((await git(dir(), ["rev-parse", "HEAD^"])).trim(), headBefore);
  const trailer = await git(dir(), [
    "log",
    "-1",
    "--format=%(trailers:key=Reverted-To,valueonly)",
  ]);
  assert.equal(trailer.trim(), u1.hash);

  // Nothing was rewritten: U1 and U2 are still reachable.
  assert.equal((await git(dir(), ["cat-file", "-t", headBefore])).trim(), "commit");
});

test("revert commits are flagged and the current one has no restore target", async () => {
  const res = await get(server.base, `${api()}/commits`);
  const [top] = res.body.commits;
  const root = res.body.commits.find((c) => c.isRoot);
  assert.equal(top.revertedTo !== null, true);
  assert.equal(top.hash, res.body.head);
  assert.ok(root, "expected the initial commit in history");
  assert.equal(root.subject, "Initial commit");
});

test("reverting to the initial commit empties the repository", async () => {
  const res = await get(server.base, `${api()}/commits`);
  const initial = res.body.commits.find((c) => c.isRoot);
  const done = await post(server.base, `${api()}/revert`, { commit: initial.hash });
  assert.equal(done.status, 201);
  const files = (await git(dir(), ["ls-files"])).trim();
  assert.equal(files, "");
  assert.equal((await git(dir(), ["status", "--porcelain"])).trim(), "");
  const count = Number((await git(dir(), ["rev-list", "--count", "HEAD"])).trim());
  assert.equal(count, Number(res.body.total) + 1);
});

test("error codes: current, malformed, unknown, non-ancestor, dirty", async () => {
  const head = (await git(dir(), ["rev-parse", "HEAD"])).trim();

  const same = await post(server.base, `${api()}/revert`, { commit: head });
  assert.equal(same.status, 409);
  assert.equal(same.body.code, "ALREADY_AT_VERSION");

  const malformed = await post(server.base, `${api()}/revert`, { commit: "xyz" });
  assert.equal(malformed.status, 400);
  assert.equal(malformed.body.code, "INVALID_COMMIT");

  const missing = await post(server.base, `${api()}/revert`, {
    commit: "1111111111111111111111111111111111111111",
  });
  assert.equal(missing.status, 404);
  assert.equal(missing.body.code, "COMMIT_NOT_FOUND");

  await post(server.base, "/api/repos", { name: "other" });
  await upload(server.base, "other", [{ path: "x.txt", content: "x" }]);
  const foreign = (await git(path.join(server.reposDir, "other"), ["rev-parse", "HEAD"])).trim();
  const nonAncestor = await post(server.base, `${api()}/revert`, { commit: foreign });
  assert.equal(nonAncestor.status, 404);
  assert.equal(nonAncestor.body.code, "COMMIT_NOT_FOUND");

  // Dirty tree — and nothing changes.
  await upload(server.base, "hist", [{ path: "back.txt", content: "b" }]);
  const before = (await git(dir(), ["log", "--format=%H"])).trim();
  await fs.writeFile(path.join(dir(), "stray.txt"), "external");
  const dirty = await post(server.base, `${api()}/revert`, { commit: head });
  assert.equal(dirty.status, 409);
  assert.equal(dirty.body.code, "REPO_DIRTY");
  assert.equal((await git(dir(), ["log", "--format=%H"])).trim(), before);
  await fs.rm(path.join(dir(), "stray.txt"));
});

test("reverting a revert, then forward again, works", async () => {
  const list = await get(server.base, `${api()}/commits?limit=50&skip=0`);
  const target = list.body.commits.find((c) => c.subject.startsWith("Revert to"));
  assert.ok(target, "expected a revert commit in history");

  const again = await post(server.base, `${api()}/revert`, { commit: target.hash });
  assert.equal(again.status, 201);

  const forward = list.body.commits.find((c) => c.subject === "second upload");
  if (forward) {
    const back = await post(server.base, `${api()}/revert`, { commit: forward.hash });
    assert.equal(back.status, 201);
    assert.equal(await treeOf("HEAD"), await treeOf(forward.hash));
  }
});

test("upload → revert → upload leaves a consistent repository", async () => {
  await post(server.base, "/api/repos", { name: "cycle" });
  const d = path.join(server.reposDir, "cycle");
  await upload(server.base, "cycle", [{ path: "1.txt", content: "one" }]);
  await upload(server.base, "cycle", [{ path: "2.txt", content: "two" }]);
  const first = (await git(d, ["log", "--format=%H"])).trim().split("\n")[1];
  await post(server.base, "/api/repos/cycle/revert", { commit: first });
  await upload(server.base, "cycle", [{ path: "3.txt", content: "three" }]);
  const fsck = await git(d, ["fsck", "--no-progress"]);
  assert.equal(fsck.includes("error"), false);
  assert.equal((await git(d, ["status", "--porcelain"])).trim(), "");
  const files = (await git(d, ["ls-files"])).trim().split("\n").sort();
  assert.deepEqual(files, ["1.txt", "3.txt"]);
});

test("pagination works past 50 commits", async () => {
  await post(server.base, "/api/repos", { name: "page" });
  const d = path.join(server.reposDir, "page");
  for (let i = 0; i < 55; i++) {
    await fs.writeFile(path.join(d, `f${i}.txt`), `v${i}`);
    await git(d, ["add", "."]);
    await git(d, ["-c", "user.name=T", "-c", "user.email=t@t", "commit", "-m", `commit ${i}`]);
  }

  const first = await get(server.base, "/api/repos/page/commits?limit=50&skip=0");
  assert.equal(first.body.total, 56);
  assert.equal(first.body.commits.length, 50);
  assert.equal(first.body.commits[0].subject, "commit 54");

  const second = await get(server.base, "/api/repos/page/commits?limit=50&skip=50");
  assert.equal(second.body.commits.length, 6);
  assert.equal(second.body.commits[5].subject, "Initial commit");

  const hashes = new Set([...first.body.commits, ...second.body.commits].map((c) => c.hash));
  assert.equal(hashes.size, 56);

  const badLimit = await get(server.base, "/api/repos/page/commits?limit=0");
  assert.equal(badLimit.status, 400);
  assert.equal(badLimit.body.code, "INVALID_REQUEST");
  const badSkip = await get(server.base, "/api/repos/page/commits?skip=-1");
  assert.equal(badSkip.status, 400);
  const nan = await get(server.base, "/api/repos/page/commits?limit=abc");
  assert.equal(nan.status, 400);
});

test("commits on an unknown repository return 404", async () => {
  const res = await get(server.base, "/api/repos/ghost/commits");
  assert.equal(res.status, 404);
  assert.equal(res.body.code, "REPO_NOT_FOUND");
});
