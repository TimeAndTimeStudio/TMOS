// Owner: Time And Time Studio
// Date: 2026-10-16 11:00 +0700
//
// A stand-in for the ffmpeg child process: real stdio-shaped objects, no
// encoding, and `close` fired whenever `kill` is called.

import { EventEmitter } from 'node:events';

export function makeChild() {
  const events = new EventEmitter();

  const stream = () => {
    const target = new EventEmitter();
    target.destroyed = false;
    target.writableLength = 0;
    target.chunks = [];
    target.ended = false;
    target.write = function write(chunk) {
      this.chunks.push(Buffer.from(chunk));
      return true;
    };
    target.end = function end() {
      this.ended = true;
    };
    return target;
  };

  const stdin = stream();
  const audio = stream();
  const stderr = stream();

  return Object.assign(events, {
    stdin,
    stderr,
    stdio: [stdin, null, stderr, audio],
    audio,
    exitCode: null,
    signalCode: null,
    killedWith: null,
    kill(signal) {
      this.killedWith = signal;
      this.exitCode = 0;
      queueMicrotask(() => events.emit('close', 0, signal));
      return true;
    },
  });
}

export function fakeSpawn() {
  const spawned = [];
  const children = [];
  const spawnFn = (path, args, options) => {
    const child = makeChild();
    spawned.push({ path, args, options, child });
    children.push(child);
    return child;
  };
  return { spawnFn, spawned, children };
}
