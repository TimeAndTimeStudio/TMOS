// Pending XDG file chooser requests, bridged between the portal backend and TMF UI.
import { randomUUID } from 'node:crypto';

const requests = new Map();
const chooserWindowAssignments = [];
const claimedChooserWindows = new Set();

export function createChooserRequest({ mode = 'open', title = '', multiple = false, directory = false, currentFolder = '/', currentName = '', filters = [], currentFilter = null, separateWindow = false } = {}) {
  const id = randomUUID();
  let resolve;
  const result = new Promise((done) => { resolve = done; });
  const request = {
    id, mode, title, multiple, directory,
    currentFolder: typeof currentFolder === 'string' && currentFolder.startsWith('/') ? currentFolder : '/',
    currentName: typeof currentName === 'string' ? currentName : '',
    filters: Array.isArray(filters) ? filters : [], currentFilter, separateWindow: Boolean(separateWindow),
    createdAt: Date.now(), result, resolve, done: false,
  };
  requests.set(id, request);
  return request;
}

export function listChooserRequests({ includeSeparate = false } = {}) {
  return [...requests.values()].filter((request) => !request.done && (includeSeparate || !request.separateWindow)).map(({ id, mode, title, multiple, directory, currentFolder, currentName, filters, currentFilter, separateWindow }) =>
    ({ id, mode, title, multiple, directory, currentFolder, currentName, filters, currentFilter, separateWindow }));
}

export function assignChooserWindow(id) {
  if (requests.has(id) && !chooserWindowAssignments.includes(id)) chooserWindowAssignments.push(id);
}

export function claimChooserWindow() {
  while (chooserWindowAssignments.length) {
    const id = chooserWindowAssignments.shift();
    const request = requests.get(id);
    if (request && !request.done) {
      claimedChooserWindows.add(id);
      return id;
    }
  }
  return null;
}

export function chooserWindowWasClaimed(id) {
  return claimedChooserWindows.has(id);
}

export function completeChooserRequest(id, result) {
  const request = requests.get(id);
  if (!request || request.done) return false;
  request.done = true;
  request.resolve(result);
  return true;
}

export function chooserResult(id) {
  const request = requests.get(id);
  if (!request) return Promise.resolve({ cancelled: true });
  return request.result;
}

export async function waitForChooserResult(request, timeoutMs = 10 * 60 * 1000) {
  const timer = setTimeout(() => completeChooserRequest(request.id, { cancelled: true }), timeoutMs);
  try {
    const result = await request.result;
    requests.delete(request.id);
    return result;
  }
  finally { clearTimeout(timer); }
}
