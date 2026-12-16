export function isStreamActive(state) {
  return state === 'starting' || state === 'live' || state === 'stopping';
}
export function streamView(status) {
  const state = status?.state ?? 'idle';
  const active = isStreamActive(state);
  return { state, active, stats: active ? status?.stats ?? null : null, target: active ? status?.target ?? null : null, uptimeMs: active ? status?.uptimeMs ?? 0 : 0 };
}
