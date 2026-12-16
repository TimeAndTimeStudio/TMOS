// TMGit — entry point: check Git, prepare data dirs, listen.
import fs from "node:fs";
import path from "node:path";
import config from "./config.js";
import { assertGitAvailable } from "./git.js";
import { createServer } from "./app.js";

async function main() {
  // 1. Git must exist and be new enough.
  let gitInfo;
  try {
    gitInfo = await assertGitAvailable();
  } catch (err) {
    console.error(`TMGit cannot start: ${err.message}`);
    process.exit(1);
  }

  // 2. Data directories; empty the staging area left by a crash and remove unused hooks directories.
  const reposDir = path.join(config.dataDir, "repos");
  const tmpDir = config.tmpDir;
  fs.mkdirSync(reposDir, { recursive: true });
  fs.mkdirSync(tmpDir, { recursive: true });
  fs.rmSync(path.join(config.dataDir, "no-hooks"), { recursive: true, force: true });
  for (const repoEntry of fs.readdirSync(reposDir)) {
    fs.rmSync(path.join(reposDir, repoEntry, ".git", "hooks"), { recursive: true, force: true });
  }
  for (const entry of fs.readdirSync(tmpDir)) {
    fs.rmSync(path.join(tmpDir, entry), { recursive: true, force: true });
  }

  // 3. Listen (loopback by default — SPEC §12).
  const server = createServer();
  server.listen(config.port, config.host, () => {
    const shown = config.host === "0.0.0.0" ? "127.0.0.1" : config.host;
    console.log(`TMGit running at http://${shown}:${config.port}`);
    console.log(`Git ${gitInfo.text} · data directory ${config.dataDir}`);
  });
  server.requestTimeout = 15 * 60 * 1000;
  server.headersTimeout = 16 * 60 * 1000;
  server.keepAliveTimeout = 65 * 1000;

  const shutdown = () => {
    server.close(() => process.exit(0));
    setTimeout(() => process.exit(0), 3000).unref();
  };
  process.on("SIGINT", shutdown);
  process.on("SIGTERM", shutdown);
}

main().catch((err) => {
  console.error("TMGit failed to start:", err);
  process.exit(1);
});
