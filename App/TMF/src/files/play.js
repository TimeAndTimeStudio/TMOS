// Owner: Time And Time Studio
// Date: 2026-10-11 22:15 +0700

import { spawn } from 'node:child_process';
import path from 'node:path';
import { randomUUID } from 'node:crypto';

// TMA ปิด media pipeline — Web Audio ไม่ออกเสียง
// แก้โดยให้ server spawn ffplay เล่นผ่านระบบเสียงโดยตรง
// รองรับเล่นหลายไฟล์พร้อมกัน — เก็บ Map<id, { proc, path }>

const tracks = new Map(); // id → { proc, path }

export function playAudio(filePath, { start = 0, id = null, windowId = null } = {}) {
  const abs = path.resolve(filePath);

  // ถ้าส่ง id มาและมีอยู่แล้ว → stop เก่าก่อน restart
  if (id && tracks.has(id)) {
    stopAudio(id);
  }

  const trackId = id || randomUUID();
  const args = [
    '-nodisp',
    '-autoexit',
    '-loglevel', 'quiet',
    '-ss', String(Math.max(0, start)),
    abs,
  ];
  const proc = spawn('ffplay', args, { stdio: 'ignore', detached: false });

  const entry = { proc, path: abs, windowId };
  tracks.set(trackId, entry);

  proc.on('exit', () => {
    if (tracks.get(trackId)?.proc === proc) tracks.delete(trackId);
  });
  proc.on('error', () => {
    if (tracks.get(trackId)?.proc === proc) tracks.delete(trackId);
  });

  return { playing: true, path: abs, id: trackId, count: tracks.size };
}

export function stopAudio(id = null) {
  if (id) {
    const entry = tracks.get(id);
    if (entry?.proc) {
      try { entry.proc.kill('SIGTERM'); } catch { /* ignore */ }
      tracks.delete(id);
    }
    return { playing: false, id, count: tracks.size };
  }
  // ไม่ส่ง id → stop ทั้งหมด
  for (const [, entry] of tracks) {
    try { entry.proc.kill('SIGTERM'); } catch { /* ignore */ }
  }
  tracks.clear();
  return { playing: false, count: 0 };
}

export function audioStatus(id = null) {
  if (id) {
    const entry = tracks.get(id);
    return {
      playing: Boolean(entry?.proc),
      id,
      path: entry?.path ?? null,
      count: tracks.size,
    };
  }
  const list = [];
  for (const [tid, entry] of tracks) {
    list.push({ id: tid, path: entry.path });
  }
  return { playing: tracks.size > 0, count: tracks.size, tracks: list };
}

// Only handles created by this server are signalled; other apps are untouched.
export function stopWindowAudio(windowId) {
  for (const [id, entry] of tracks) {
    if (entry.windowId === windowId) stopAudio(id);
  }
}
