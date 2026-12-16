// External launches reveal files in their containing folders, never viewers.
export function groupLaunchEntries(entries) {
  const folders = new Map();
  for (const entry of entries) {
    const folder = entry.isDir ? entry.path : entry.path.slice(0, entry.path.lastIndexOf('/')) || '/';
    if (!folders.has(folder)) folders.set(folder, []);
    if (!entry.isDir && !folders.get(folder).includes(entry.path)) folders.get(folder).push(entry.path);
  }
  return [...folders].map(([folder, paths]) => ({ folder, paths }));
}

export function revealFiles(paths, { entries, materialize, select, element }) {
  const wanted = new Set(paths);
  const indices = entries.flatMap((entry, i) => wanted.has(entry.path) ? [i] : []);
  if (!indices.length) return;
  materialize(Math.max(...indices));
  indices.forEach((i, n) => {
    select(i, { toggle: n > 0, suppressPreview: true });
    element(i)?.classList.add('is-revealed');
  });
  const first = element(indices[0]);
  first?.focus({ preventScroll: true });
  first?.scrollIntoView({ block: 'center', inline: 'nearest' });
}
