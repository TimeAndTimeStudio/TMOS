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

test("files: list, download, rename and delete flow", async () => {
  // 1. Create a repo
  const createRes = await post(server.base, "/api/repos", { name: "file-demo" });
  assert.equal(createRes.status, 201);

  // Initial list is empty (no user files in initial commit)
  const initialFiles = await get(server.base, "/api/repos/file-demo/files");
  assert.equal(initialFiles.status, 200);
  assert.deepEqual(initialFiles.body.files, []);

  // 2. Upload files
  const upRes = await upload(server.base, "file-demo", [
    { path: "hello.txt", content: "Hello world!" },
    { path: "sub/test.json", content: '{"status":"ok"}' },
  ]);
  assert.equal(upRes.status, 201);
  assert.equal(upRes.body.committed, true);

  // 3. List files
  const listRes = await get(server.base, "/api/repos/file-demo/files");
  assert.equal(listRes.status, 200);
  assert.equal(listRes.body.files.length, 2);
  assert.equal(listRes.body.files[0].path, "hello.txt");
  assert.equal(listRes.body.files[0].size, 12);
  assert.equal(listRes.body.files[1].path, "sub/test.json");

  // 4. Download file (as attachment)
  const dlRes = await fetch(`${server.base}/api/repos/file-demo/file?path=hello.txt`);
  assert.equal(dlRes.status, 200);
  assert.equal(dlRes.headers.get("content-type"), "application/octet-stream");
  assert.match(dlRes.headers.get("content-disposition"), /attachment;/);
  const dlText = await dlRes.text();
  assert.equal(dlText, "Hello world!");

  // 5. Rename file
  const renameRes = await post(server.base, "/api/repos/file-demo/rename", {
    from: "hello.txt",
    to: "greeting.txt",
  });
  assert.equal(renameRes.status, 200);
  assert.equal(renameRes.body.committed, true);

  const afterRename = await get(server.base, "/api/repos/file-demo/files");
  assert.equal(afterRename.body.files.map((f) => f.path).includes("greeting.txt"), true);
  assert.equal(afterRename.body.files.map((f) => f.path).includes("hello.txt"), false);

  // 7. Delete file
  const delRes = await del(server.base, "/api/repos/file-demo/file", {
    path: "greeting.txt",
  });
  assert.equal(delRes.status, 200);
  assert.equal(delRes.body.committed, true);

  const afterDelete = await get(server.base, "/api/repos/file-demo/files");
  assert.equal(afterDelete.body.files.length, 1);
  assert.equal(afterDelete.body.files[0].path, "sub/test.json");

  // 8. Delete unknown file -> 404
  const delUnknown = await del(server.base, "/api/repos/file-demo/file", {
    path: "non-existent.txt",
  });
  assert.equal(delUnknown.status, 404);
  assert.equal(delUnknown.body.code, "FILE_NOT_FOUND");

  // 9. Create folder
  const createFolderRes = await post(server.base, "/api/repos/file-demo/folder", {
    path: "my-docs",
  });
  assert.equal(createFolderRes.status, 201);
  assert.equal(createFolderRes.body.committed, true);

  const afterFolder = await get(server.base, "/api/repos/file-demo/files");
  assert.equal(afterFolder.body.files.some((f) => f.path.startsWith("my-docs/")), true);

  // 10. Rename folder
  await post(server.base, "/api/repos/file-demo/folder", { path: "alpha" });
  const renameFolderRes = await post(server.base, "/api/repos/file-demo/rename-folder", {
    from: "alpha",
    to: "beta",
  });
  assert.equal(renameFolderRes.status, 200);
  assert.equal(renameFolderRes.body.committed, true);

  const afterRenameFolder = await get(server.base, "/api/repos/file-demo/files");
  assert.equal(afterRenameFolder.body.files.some((f) => f.path.startsWith("beta/")), true);
  assert.equal(afterRenameFolder.body.files.some((f) => f.path.startsWith("alpha/")), false);

  // 11. Delete folder
  const delFolderRes = await del(server.base, "/api/repos/file-demo/folder", {
    path: "beta",
  });
  assert.equal(delFolderRes.status, 200);
  assert.equal(delFolderRes.body.committed, true);

  const afterDelFolder = await get(server.base, "/api/repos/file-demo/files");
  assert.equal(afterDelFolder.body.files.some((f) => f.path.startsWith("beta/")), false);
});
