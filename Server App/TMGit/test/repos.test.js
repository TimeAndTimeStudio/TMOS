// TMGit — Phase 2 tests: create repository, names, listing.
import test, { before, after } from "node:test";
import assert from "node:assert/strict";
import fs from "node:fs/promises";
import path from "node:path";
import { startServer, get, post, git, exists } from "./helpers.js";

let server;

before(async () => {
  server = await startServer();
});

after(async () => {
  await server.stop();
});

test("valid name creates a real repository on main with one initial commit", async () => {
  const res = await post(server.base, "/api/repos", { name: "demo" });
  assert.equal(res.status, 201);
  assert.equal(res.body.repo.name, "demo");
  assert.equal(res.body.repo.commitCount, 1);
  assert.equal(res.body.repo.lastCommit.subject, "Initial commit");

  const dir = path.join(server.reposDir, "demo");
  assert.equal(await exists(path.join(dir, ".git")), true);

  const log = (await git(dir, ["log", "--format=%s"])).trim().split("\n");
  assert.deepEqual(log, ["Initial commit"]);

  const branch = (await git(dir, ["branch", "--show-current"])).trim();
  assert.equal(branch, "main");

  const autocrlf = (await git(dir, ["config", "--get", "core.autocrlf"])).trim();
  assert.equal(autocrlf, "false");

  const status = await git(dir, ["status", "--porcelain"]);
  assert.equal(status.trim(), "");
});

test("invalid names are rejected and create nothing", async () => {
  const invalid = [
    "",
    "a b",
    "../x",
    ".hidden",
    "-lead",
    "con",
    "x.git",
    "name.",
    "a/b",
    "a\\b",
    "x".repeat(65),
    "ชื่อไทย",
  ];
  for (const name of invalid) {
    const res = await post(server.base, "/api/repos", { name });
    assert.equal(res.status, 400, `name: ${JSON.stringify(name)}`);
    assert.equal(res.body.code, "INVALID_REPO_NAME", `name: ${JSON.stringify(name)}`);
  }
  const entries = await fs.readdir(server.reposDir);
  assert.deepEqual(entries.sort(), ["demo"]);
});

test("duplicate names are rejected case-insensitively", async () => {
  const res = await post(server.base, "/api/repos", { name: "Demo" });
  assert.equal(res.status, 409);
  assert.equal(res.body.code, "REPO_EXISTS");
});

test("a failed git init leaves no directory behind", async () => {
  // Exercise the service directly with a Git binary that always fails.
  const dataDir = await fs.mkdtemp(path.join(process.env.TMPDIR || "/tmp", "tmgit-fail-"));
  const childEnv = { ...process.env, GIT_BIN: "/bin/false", DATA_DIR: dataDir };
  const prev = { ...process.env };
  Object.assign(process.env, childEnv);
  try {
    const { createRepo } = await import(`../server/repos.js?fail=${Date.now()}`);
    await assert.rejects(() => createRepo("broken"), (err) => err.code === "GIT_FAILED");
    const entries = await fs.readdir(path.join(dataDir, "repos")).catch(() => []);
    assert.deepEqual(entries, []);
  } finally {
    for (const key of Object.keys(process.env)) delete process.env[key];
    Object.assign(process.env, prev);
    await fs.rm(dataDir, { recursive: true, force: true }).catch(() => {});
  }
});

test("list returns repositories with counts, sorted by last activity", async () => {
  await post(server.base, "/api/repos", { name: "second" });
  // Commit into "second" with a clearly newer date so the order is deterministic.
  const secondDir = path.join(server.reposDir, "second");
  await fs.writeFile(path.join(secondDir, "note.txt"), "hello");
  await git(secondDir, ["add", "."]);
  await git(
    secondDir,
    ["-c", "user.name=T", "-c", "user.email=t@t", "commit", "-m", "Add note"],
    {
      GIT_AUTHOR_DATE: "2030-01-01T10:00:00+00:00",
      GIT_COMMITTER_DATE: "2030-01-01T10:00:00+00:00",
    },
  );

  const res = await get(server.base, "/api/repos");
  assert.equal(res.status, 200);
  const names = res.body.repos.map((r) => r.name);
  assert.deepEqual(names.sort(), ["demo", "second"]);
  assert.equal(res.body.repos[0].name, "second");
  assert.equal(res.body.repos[0].commitCount, 2);
  assert.equal(res.body.repos[0].lastCommit.subject, "Add note");
  assert.ok(res.body.repos.every((r) => typeof r.lastCommit.date === "string"));
});

test("folders that are not repositories are skipped", async () => {
  await fs.mkdir(path.join(server.reposDir, "not-a-repo"), { recursive: true });
  const res = await get(server.base, "/api/repos");
  assert.equal(res.status, 200);
  assert.deepEqual(res.body.repos.map((r) => r.name).sort(), ["demo", "second"]);
});

test("the list survives a server restart (state is only the filesystem)", async () => {
  await server.stop({ keepData: true });
  const dataDir = server.dataDir;
  server = await startServer({ dataDir });
  const res = await get(server.base, "/api/repos");
  assert.equal(res.status, 200);
  assert.deepEqual(res.body.repos.map((r) => r.name).sort(), ["demo", "second"]);
  await fs.rm(dataDir, { recursive: true, force: true }).catch(() => {});
});

test("unknown repository returns 404 REPO_NOT_FOUND", async () => {
  const res = await get(server.base, "/api/repos/nope");
  assert.equal(res.status, 404);
  assert.equal(res.body.code, "REPO_NOT_FOUND");
});
