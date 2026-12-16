import test from "node:test";
import assert from "node:assert/strict";
import fs from "node:fs/promises";
import os from "node:os";
import path from "node:path";
import { startServer, get, post } from "./helpers.js";

async function reqJson(base, method, urlPath, body) {
  const headers = { "X-TMGit-Request": "1" };
  if (body !== undefined) headers["Content-Type"] = "application/json";
  const res = await fetch(`${base}${urlPath}`, {
    method,
    headers,
    body: body !== undefined ? JSON.stringify(body) : undefined,
  });
  const json = await res.json().catch(() => null);
  return { status: res.status, json };
}

test("Settings API: get/update storage location and delete repository", async () => {
  const prevNoSave = process.env.TMGIT_NO_SAVE_CONFIG;
  process.env.TMGIT_NO_SAVE_CONFIG = "1";
  const srv = await startServer();
  const nextDataDir = await fs.mkdtemp(path.join(os.tmpdir(), "tmgit-next-data-"));

  try {
    // 1. Create a repo and verify it exists
    const createRes = await post(srv.base, "/api/repos", { name: "demo-repo" });
    assert.equal(createRes.status, 201);

    // 2. Delete the repo
    const delRes = await reqJson(srv.base, "DELETE", "/api/repos/demo-repo");
    assert.equal(delRes.status, 200);
    assert.equal(delRes.json.deleted, "demo-repo");

    // 3. Deleting again returns 404
    const delMissing = await reqJson(srv.base, "DELETE", "/api/repos/demo-repo");
    assert.equal(delMissing.status, 404);

    // 4. GET /api/settings returns current dataDir
    const getRes = await reqJson(srv.base, "GET", "/api/settings");
    assert.equal(getRes.status, 200);
    assert.equal(getRes.json.dataDir, srv.dataDir);
    assert.equal(getRes.json.reposRoot, path.join(srv.dataDir, "repos"));

    // 5. PUT /api/settings switches storage directory and creates repos/ + tmp/
    const putRes = await reqJson(srv.base, "PUT", "/api/settings", { dataDir: nextDataDir });
    assert.equal(putRes.status, 200);
    assert.equal(putRes.json.dataDir, nextDataDir);
    assert.equal(putRes.json.reposRoot, path.join(nextDataDir, "repos"));

    const reposStat = await fs.stat(path.join(nextDataDir, "repos"));
    assert.equal(reposStat.isDirectory(), true);

    // 6. Creating a repo now writes into the new storage location
    const createInNew = await post(srv.base, "/api/repos", { name: "in-new-dir" });
    assert.equal(createInNew.status, 201);
    const gitStat = await fs.stat(path.join(nextDataDir, "repos", "in-new-dir", ".git"));
    assert.equal(gitStat.isDirectory(), true);

    // 7. Reject empty dataDir
    const badRes = await reqJson(srv.base, "PUT", "/api/settings", { dataDir: "   " });
    assert.equal(badRes.status, 400);
  } finally {
    if (prevNoSave === undefined) delete process.env.TMGIT_NO_SAVE_CONFIG;
    else process.env.TMGIT_NO_SAVE_CONFIG = prevNoSave;
    await srv.stop();
    await fs.rm(nextDataDir, { recursive: true, force: true });
  }
});
