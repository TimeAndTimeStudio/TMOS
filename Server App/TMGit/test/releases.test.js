import test from "node:test";
import assert from "node:assert/strict";
import { startServer, post, get, del, upload } from "./helpers.js";

let server;

test.before(async () => {
  server = await startServer();
});

test.after(async () => {
  if (server) await server.stop();
});

async function uploadAsset(repoName, tag, filename, content = "asset binary payload") {
  const fd = new FormData();
  const bytes = typeof content === "string" ? Buffer.from(content) : content;
  fd.append("file", new Blob([bytes]), filename);
  const res = await fetch(
    `${server.base}/api/repos/${encodeURIComponent(repoName)}/releases/${encodeURIComponent(tag)}/assets`,
    {
      method: "POST",
      headers: { Accept: "application/json", "X-TMGit-Request": "1" },
      body: fd,
    },
  );
  const text = await res.text();
  let body = null;
  try {
    body = text ? JSON.parse(text) : null;
  } catch {
    body = text;
  }
  return { status: res.status, body };
}

test("releases: create, list, view, update, and delete flow with Git tags", async () => {
  // 1. Create repo and upload files
  const createRepo = await post(server.base, "/api/repos", { name: "releases-test" });
  assert.equal(createRepo.status, 201);

  await upload(server.base, "releases-test", [
    { path: "index.js", content: "console.log('v1');" },
  ]);

  // Initial releases list is empty
  const initial = await get(server.base, "/api/repos/releases-test/releases");
  assert.equal(initial.status, 200);
  assert.deepEqual(initial.body.releases, []);

  // 2. Create release v1.0.0
  const rel1 = await post(server.base, "/api/repos/releases-test/releases", {
    tag: "v1.0.0",
    title: "Version 1.0.0",
    notes: "- Initial production release\n- Added index.js",
    prerelease: false,
  });
  assert.equal(rel1.status, 201);
  assert.equal(rel1.body.release.tag, "v1.0.0");
  assert.equal(rel1.body.release.title, "Version 1.0.0");
  assert.equal(rel1.body.release.prerelease, false);

  // 3. List releases — v1.0.0 is latest
  const list1 = await get(server.base, "/api/repos/releases-test/releases");
  assert.equal(list1.status, 200);
  assert.equal(list1.body.releases.length, 1);
  assert.equal(list1.body.releases[0].tag, "v1.0.0");
  assert.equal(list1.body.releases[0].isLatest, true);

  // 4. Get single release
  const single = await get(server.base, "/api/repos/releases-test/releases/v1.0.0");
  assert.equal(single.status, 200);
  assert.equal(single.body.release.tag, "v1.0.0");
  assert.equal(single.body.release.title, "Version 1.0.0");
  assert.equal(single.body.release.notes.includes("Initial production release"), true);

  // 5. Update release
  const updated = await post(server.base, "/api/repos/releases-test/releases/v1.0.0", {
    title: "Version 1.0.0 Final",
    notes: "Updated notes",
  });
  assert.equal(updated.status, 200);
  assert.equal(updated.body.release.title, "Version 1.0.0 Final");
  assert.equal(updated.body.release.notes, "Updated notes");

  // 6. Add a commit and create pre-release v2.0.0-beta
  await upload(server.base, "releases-test", [
    { path: "feature.js", content: "console.log('beta feature');" },
  ]);

  const beta = await post(server.base, "/api/repos/releases-test/releases", {
    tag: "v2.0.0-beta",
    title: "Version 2.0.0 Beta",
    notes: "Testing new feature",
    prerelease: true,
  });
  assert.equal(beta.status, 201);

  // List releases: v2.0.0-beta is newest, but v1.0.0 remains isLatest because v2 is prerelease
  const list2 = await get(server.base, "/api/repos/releases-test/releases");
  assert.equal(list2.status, 200);
  assert.equal(list2.body.releases.length, 2);
  const betaItem = list2.body.releases.find((r) => r.tag === "v2.0.0-beta");
  const v1Item = list2.body.releases.find((r) => r.tag === "v1.0.0");
  assert.equal(betaItem.prerelease, true);
  assert.equal(betaItem.isLatest, false);
  assert.equal(v1Item.isLatest, true);

  // 7. Delete pre-release
  const delBeta = await del(server.base, "/api/repos/releases-test/releases/v2.0.0-beta");
  assert.equal(delBeta.status, 200);
  assert.equal(delBeta.body.deleted, true);

  const listAfterDel = await get(server.base, "/api/repos/releases-test/releases");
  assert.equal(listAfterDel.body.releases.length, 1);
  assert.equal(listAfterDel.body.releases[0].tag, "v1.0.0");
});

test("releases: validation and rejection of invalid tags or duplicate releases", async () => {
  // Invalid tags
  for (const badTag of ["../escape", "tag..dots", ".hidden", "-flag", "has space", "tag/"]) {
    const res = await post(server.base, "/api/repos/releases-test/releases", {
      tag: badTag,
    });
    assert.equal(res.status, 400, `Expected 400 for bad tag "${badTag}"`);
    assert.equal(res.body.code, "INVALID_TAG_NAME");
  }

  // Duplicate tag v1.0.0
  const dup = await post(server.base, "/api/repos/releases-test/releases", {
    tag: "v1.0.0",
  });
  assert.equal(dup.status, 409);
  assert.equal(dup.body.code, "TAG_EXISTS");

  // Non-existent release
  const notFound = await get(server.base, "/api/repos/releases-test/releases/v99.9.9");
  assert.equal(notFound.status, 404);
  assert.equal(notFound.body.code, "RELEASE_NOT_FOUND");
});

test("releases: stream source archives (zip and tar.gz)", async () => {
  // Download zip archive
  const zipRes = await fetch(`${server.base}/api/repos/releases-test/releases/v1.0.0/archive?format=zip`);
  assert.equal(zipRes.status, 200);
  assert.equal(zipRes.headers.get("content-type"), "application/zip");
  assert.match(zipRes.headers.get("content-disposition"), /attachment; filename="releases-test-v1\.0\.0\.zip"/);
  const zipBuffer = Buffer.from(await zipRes.arrayBuffer());
  assert.equal(zipBuffer.length > 50, true);
  // Zip magic header PK (0x50, 0x4b)
  assert.equal(zipBuffer[0], 0x50);
  assert.equal(zipBuffer[1], 0x4b);

  // Download tar.gz archive
  const tarRes = await fetch(`${server.base}/api/repos/releases-test/releases/v1.0.0/archive?format=tar.gz`);
  assert.equal(tarRes.status, 200);
  assert.equal(tarRes.headers.get("content-type"), "application/gzip");
  assert.match(tarRes.headers.get("content-disposition"), /attachment; filename="releases-test-v1\.0\.0\.tar\.gz"/);
  const tarBuffer = Buffer.from(await tarRes.arrayBuffer());
  assert.equal(tarBuffer.length > 50, true);
  // Gzip magic header (0x1f, 0x8b)
  assert.equal(tarBuffer[0], 0x1f);
  assert.equal(tarBuffer[1], 0x8b);
});

test("releases: upload, download, and delete binary assets", async () => {
  // 1. Upload asset
  const upRes = await uploadAsset("releases-test", "v1.0.0", "app-bundle.tar.gz", "fake compressed binary 12345");
  assert.equal(upRes.status, 201);
  assert.equal(upRes.body.asset.name, "app-bundle.tar.gz");
  assert.equal(upRes.body.asset.size, 28);

  // Verify release info reflects the asset
  const relInfo = await get(server.base, "/api/repos/releases-test/releases/v1.0.0");
  assert.equal(relInfo.status, 200);
  assert.equal(relInfo.body.release.assets.length, 1);
  assert.equal(relInfo.body.release.assets[0].name, "app-bundle.tar.gz");

  // 2. Download asset
  const dlRes = await fetch(`${server.base}/api/repos/releases-test/releases/v1.0.0/assets/app-bundle.tar.gz`);
  assert.equal(dlRes.status, 200);
  assert.equal(dlRes.headers.get("content-type"), "application/octet-stream");
  const dlText = await dlRes.text();
  assert.equal(dlText, "fake compressed binary 12345");

  // 3. Upload duplicate asset name -> ASSET_EXISTS
  const dupAsset = await uploadAsset("releases-test", "v1.0.0", "app-bundle.tar.gz", "new content");
  assert.equal(dupAsset.status, 409);
  assert.equal(dupAsset.body.code, "ASSET_EXISTS");

  // 4. Delete asset
  const delRes = await del(server.base, "/api/repos/releases-test/releases/v1.0.0/assets/app-bundle.tar.gz");
  assert.equal(delRes.status, 200);
  assert.equal(delRes.body.deleted, true);

  // 5. Download after delete -> 404
  const dlAfter = await fetch(`${server.base}/api/repos/releases-test/releases/v1.0.0/assets/app-bundle.tar.gz`);
  assert.equal(dlAfter.status, 404);
});

test("releases: restore repository to a release version", async () => {
  const createRes = await post(server.base, "/api/repos", { name: "restore-rel-demo" });
  assert.equal(createRes.status, 201);

  // 1. Version 1 upload
  await upload(server.base, "restore-rel-demo", [
    { path: "v1.txt", content: "Version 1 file" },
  ]);

  const rel1 = await post(server.base, "/api/repos/restore-rel-demo/releases", {
    tag: "v1.0.0",
    title: "Version 1.0.0",
  });
  assert.equal(rel1.status, 201);

  // 2. Version 2 upload
  await upload(server.base, "restore-rel-demo", [
    { path: "v2.txt", content: "Version 2 file" },
  ]);

  const filesV2 = await get(server.base, "/api/repos/restore-rel-demo/files");
  assert.equal(filesV2.body.files.length, 2);

  // 3. Restore to release v1.0.0 commit
  const restoreRes = await post(server.base, "/api/repos/restore-rel-demo/revert", {
    commit: rel1.body.release.commit,
  });
  assert.equal(restoreRes.status, 201);

  // 4. Verify files now only contain v1.txt
  const filesAfterRestore = await get(server.base, "/api/repos/restore-rel-demo/files");
  assert.equal(filesAfterRestore.body.files.length, 1);
  assert.equal(filesAfterRestore.body.files[0].path, "v1.txt");
});

