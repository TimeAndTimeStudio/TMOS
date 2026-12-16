import test from 'node:test';
import assert from 'node:assert/strict';
import fsp from 'node:fs/promises';
import os from 'node:os';
import path from 'node:path';
import { installBundledInstances } from '../../src/instance/bundled.js';
import { createInstanceManager } from '../../src/instance/manager.js';

test('bundled client and server install once without replacing user data or deleted instances', async (t) => {
  const root = await fsp.mkdtemp(path.join(os.tmpdir(), 'tml-bundled-test-'));
  t.after(() => fsp.rm(root, { recursive: true, force: true }));
  const bundledDir = path.join(root, 'bundles');
  const dataDir = path.join(root, 'user');
  const instancesDir = path.join(dataDir, 'instances');
  const options = { bundledDir, dataDir, instancesDir };
  for (const type of ['client', 'server']) {
    const template = path.join(bundledDir, type);
    await fsp.mkdir(path.join(template, 'minecraft', 'mods'), { recursive: true });
    await fsp.writeFile(path.join(template, 'instance.json'), JSON.stringify({
      name: 'Main', type, minecraftVersion: '26.2', loader: 'fabric', fabricLoaderVersion: '0.20.1',
    }));
    await fsp.writeFile(path.join(template, 'minecraft', 'mods', 'test.jar'), type);
  }
  const ids = await installBundledInstances(options);
  assert.equal(ids.length, 2);
  const manager = createInstanceManager({ instancesDir });
  const instances = await manager.list();
  assert.deepEqual(instances.map((meta) => meta.type).sort(), ['client', 'server']);
  const client = instances.find((meta) => meta.type === 'client');
  const server = instances.find((meta) => meta.type === 'server');
  const serverMod = path.join(manager.paths(server.id).gameDir, 'mods', 'test.jar');
  assert.equal(await fsp.readFile(serverMod, 'utf8'), 'server');
  await fsp.writeFile(serverMod, 'user modified');
  await fsp.rm(manager.paths(client.id).dir, { recursive: true });
  assert.deepEqual(await installBundledInstances(options), []);
  assert.equal(await fsp.readFile(serverMod, 'utf8'), 'user modified');
  assert.deepEqual((await manager.list()).map((meta) => meta.id), [server.id]);

  // An existing matching Main is retained even if the first-run marker is lost.
  await fsp.rm(path.join(dataDir, 'bundled-instances.json'));
  assert.equal((await installBundledInstances(options)).length, 1);
  assert.equal(await fsp.readFile(serverMod, 'utf8'), 'user modified');
});

test('a failed bundled copy does not publish a partial instance', async (t) => {
  const root = await fsp.mkdtemp(path.join(os.tmpdir(), 'tml-bundled-failed-'));
  t.after(() => fsp.rm(root, { recursive: true, force: true }));
  const bundledDir = path.join(root, 'bundles');
  const source = path.join(bundledDir, 'broken');
  await fsp.mkdir(source, { recursive: true });
  await fsp.writeFile(path.join(source, 'instance.json'), JSON.stringify({
    name: 'Broken', type: 'client', minecraftVersion: '26.2', loader: 'fabric', fabricLoaderVersion: '0.20.1',
  }));
  await fsp.writeFile(path.join(source, 'minecraft'), 'not a directory');
  const instancesDir = path.join(root, 'instances');
  await assert.rejects(installBundledInstances({ bundledDir, dataDir: root, instancesDir }));
  assert.deepEqual(await fsp.readdir(instancesDir), []);
});

