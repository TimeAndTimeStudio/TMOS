import { enhanceSelect } from './custom-select.js';
import { initHorizontalScrollbar } from './hscroll.js';
const $ = (selector) => document.querySelector(selector);
const els = {
  list: $('#diskList'), empty: $('#diskEmpty'), content: $('#diskContent'), title: $('#diskTitle'), subtitle: $('#diskSubtitle'),
  rows: $('#partitionRows'), autoMount: $('#autoMountBtn'), error: $('#actionError'),
  actionModal: $('#actionModal'), actionForm: $('#actionForm'), actionTitle: $('#actionTitle'), actionDescription: $('#actionDescription'),
  actionFields: $('#actionFields'), actionCancel: $('#actionCancel'), actionConfirm: $('#actionConfirm'),
  folderModal: $('#folderModal'), folderPath: $('#folderPath'), folderList: $('#folderList'),
};

const partitionHScroll = initHorizontalScrollbar({
  scroller: $('.partition-table-wrap'),
  rail: $('#partitionHScroll'),
  thumb: $('#partitionHScrollThumb'),
});

let disks = [];
let activeDisk = null;
let activePartition = null;
let homePath = '/';
let pickedFolder = null;
let activeOperation = null;
let finishFolderPick = null;

async function request(url, options = {}) {
  const response = await fetch(url, options);
  const data = await response.json().catch(() => ({}));
  if (!response.ok) throw new Error(data?.error?.message ?? `HTTP ${response.status}`);
  return data;
}

function formatBytes(value) {
  let size = Number(value) || 0;
  const units = ['B', 'KB', 'MB', 'GB', 'TB'];
  let unit = 0;
  while (size >= 1024 && unit < units.length - 1) { size /= 1024; unit += 1; }
  return `${size.toLocaleString(undefined, { maximumFractionDigits: unit ? 1 : 0 })} ${units[unit]}`;
}

function showError(message) {
  if (!els.actionModal.hidden) {
    els.error.textContent = message;
    els.error.hidden = false;
  } else {
    els.list.prepend(make('div', 'disk-error', message));
  }
}

function make(tag, className, text) {
  const element = document.createElement(tag);
  if (className) element.className = className;
  if (text !== undefined) element.textContent = text;
  return element;
}

const FOLDER_ICONS = {
  up: '<svg width="12" height="12" viewBox="0 0 16 16" aria-hidden="true"><path d="M3 10l5-5 5 5" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="butt" stroke-linejoin="miter"/></svg>',
  dir: '<svg width="12" height="12" viewBox="0 0 16 16" aria-hidden="true"><path d="M2 4h4l1.5 1.5H14V13H2z" fill="none" stroke="currentColor" stroke-width="1.4"/></svg>',
};

function makeFolderEntry(icon, text) {
  const button = make('button', 'folder-entry');
  const iconSpan = make('span', 'folder-entry-icon');
  iconSpan.setAttribute('aria-hidden', 'true');
  iconSpan.innerHTML = icon;
  const label = make('span', 'folder-entry-label', text);
  button.append(iconSpan, label);
  return button;
}

function renderDisks() {
  els.list.replaceChildren();
  if (!disks.length) {
    els.list.append(make('div', 'muted disk-empty', 'No manageable disks found'));
    activeDisk = null;
    renderDetails();
    return;
  }
  for (const disk of disks) {
    const button = make('button', 'disk-device');
    button.type = 'button';
    button.setAttribute('aria-selected', String(activeDisk?.path === disk.path));
    const name = make('span', 'disk-device-name', `${disk.model || 'Disk'} · ${disk.path}`);
    const size = make('span', 'disk-device-size', formatBytes(disk.size));
    const meta = make('span', 'disk-device-meta', [disk.transport || (disk.removable ? 'removable' : ''), ...disk.partitions.map((part) => part.mountpoints.length ? part.mountpoints.join(', ') : '').filter(Boolean)].filter(Boolean).join(' · ') || 'No mounted partitions');
    button.append(name, size, meta);
    button.addEventListener('click', () => { activeDisk = disk; activePartition = null; renderDisks(); renderDetails(); });
    els.list.append(button);
  }
}

function renderDetails() {
  const disk = activeDisk;
  els.empty.hidden = Boolean(disk);
  els.content.hidden = !disk;
  if (!disk) return;
  els.title.textContent = `${disk.model || 'Disk'} — ${disk.path}`;
  els.subtitle.textContent = `${formatBytes(disk.size)} · ${disk.transport || 'device'} · Partition table: ${disk.partitionTable || 'unknown'}`;
  els.rows.replaceChildren();
  if (!disk.partitions.length) {
    const row = make('tr');
    const cell = make('td', 'muted', 'No partitions');
    cell.colSpan = 6;
    row.append(cell);
    els.rows.append(row);
  }
  for (const partition of disk.partitions) {
    const row = make('tr');
    row.setAttribute('aria-selected', String(activePartition?.path === partition.path));
    const values = [partition.path, formatBytes(partition.size), filesystemDisplayName(partition), partition.label || '—', partition.mountpoints.join(', ') || '—', partition.autoMount ? 'Enabled' : 'Disabled'];
    for (const value of values) row.append(make('td', '', value));
    row.addEventListener('click', () => { activePartition = partition; renderDetails(); });
    els.rows.append(row);
  }
  const mounted = activePartition?.mountpoints?.[0];
  $('#mountBtn').textContent = mounted ? 'Unmount' : 'Mount';
  $('#mountBtn').disabled = !activePartition || (!mounted && !activePartition.fsType);
  $('#renameBtn').disabled = !activePartition || !activePartition.fsType;
  $('#formatBtn').disabled = !activePartition;
  $('#deletePartitionBtn').disabled = !activePartition;
  const autoMountFilesystems = new Set(['ext2', 'ext3', 'ext4', 'btrfs', 'xfs', 'f2fs', 'vfat', 'fat', 'exfat', 'ntfs', 'ntfs3']);
  const isSystemPartition = activePartition?.mountpoints.some((mountpoint) => ['/', '/boot', '/boot/efi'].includes(mountpoint));
  const unsupportedAutoMount = activePartition && !autoMountFilesystems.has(activePartition.fsType.toLowerCase());
  els.autoMount.disabled = !activePartition || !activePartition.uuid || (Boolean(activePartition.autoMount) ? false : unsupportedAutoMount || isSystemPartition);
  els.autoMount.textContent = activePartition?.autoMount ? 'Disable Auto Mount' : 'Enable Auto Mount';
  const hasMountedPartition = disk.partitions.some((part) => part.mountpoints.length > 0);
  $('#createPartitionBtn').disabled = disk.partitionTable !== 'gpt' || hasMountedPartition;
  $('#createPartitionBtn').title = disk.partitionTable !== 'gpt' ? 'Reset this disk to GPT first'
    : hasMountedPartition ? 'Unmount every partition on this disk before adding a partition'
      : 'Add a partition in the free space after the last partition';
  requestAnimationFrame(() => partitionHScroll.update());
}

function filesystemDisplayName(partition) {
  const type = String(partition.fsType || '').toLowerCase();
  if (type === 'vfat') {
    const version = String(partition.fsVersion || '').toUpperCase();
    if (/^FAT(?:12|16|32)$/.test(version)) return version;
    return 'FAT (vfat)';
  }
  return partition.fsType || '—';
}

async function refresh({ keepSelection = true } = {}) {
  const selectedDiskPath = keepSelection ? activeDisk?.path : null;
  const selectedPartitionPath = keepSelection ? activePartition?.path : null;
  try {
    const result = await request('/api/disks');
    disks = result.disks ?? [];
    activeDisk = disks.find((disk) => disk.path === selectedDiskPath) ?? disks[0] ?? null;
    activePartition = activeDisk?.partitions.find((part) => part.path === selectedPartitionPath) ?? null;
    renderDisks();
    renderDetails();
  } catch (error) {
    els.list.prepend(make('div', 'disk-error', error.message));
  }
}

function field(labelText, input) {
  const wrap = make('label', 'disk-field-label', labelText);
  wrap.append(input);
  els.actionFields.append(wrap);
  return input;
}

function textInput(value = '', placeholder = '') {
  const input = document.createElement('input');
  input.className = 'modal-input';
  input.type = 'text';
  input.spellcheck = false;
  input.value = value;
  input.placeholder = placeholder;
  return input;
}

function openAction({ action, title, description, destructive = false, fields = [] }) {
  els.error.hidden = true;
  activeOperation = { action, device: activePartition?.path ?? activeDisk?.path };
  els.actionTitle.textContent = title;
  els.actionDescription.textContent = description;
  els.actionFields.querySelectorAll('select').forEach((select) => select.destroyCustomDropdown?.());
  els.actionFields.replaceChildren();
  for (const item of fields) {
    if (item.type === 'text') {
      const input = textInput(item.value ?? '', item.placeholder ?? '');
      input.name = item.name;
      field(item.label, input);
    } else if (item.type === 'select') {
      const select = document.createElement('select');
      select.name = item.name;
      select.setAttribute('aria-label', item.label);
      for (const option of item.options) {
        const node = document.createElement('option');
        node.value = option.value;
        node.textContent = option.label;
        select.append(node);
      }
      field(item.label, select);
      enhanceSelect(select);
    }
  }
  els.actionConfirm.classList.toggle('btn-danger', destructive);
  els.actionConfirm.classList.toggle('btn-primary', !destructive);
  els.actionConfirm.disabled = false;
  els.actionCancel.disabled = false;
  els.actionConfirm.textContent = 'Confirm';
  els.actionModal.hidden = false;
  els.actionFields.querySelector('input,.custom-select-trigger')?.focus();
}

function closeAction() { els.actionModal.hidden = true; activeOperation = null; }

async function postAction(body) {
  const result = await request('/api/disks/action', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(body) });
  await refresh();
  return result;
}

function openFolderPicker(initial = homePath) {
  els.folderModal.hidden = false;
  pickedFolder = null;
  void showFolder(initial);
  return new Promise((resolve) => { finishFolderPick = resolve; });
}

async function showFolder(folder) {
  try {
    const result = await request(`/api/fs/list?path=${encodeURIComponent(folder)}`);
    els.folderPath.value = result.path;
    pickedFolder = result.path;
    els.folderList.replaceChildren();
    const up = makeFolderEntry(FOLDER_ICONS.up, 'Parent folder');
    up.type = 'button';
    up.addEventListener('click', () => showFolder(result.parent || '/'));
    els.folderList.append(up);
    const dirs = (result.entries ?? []).filter((entry) => entry.kind === 'dir');
    for (const entry of dirs) {
      const button = makeFolderEntry(FOLDER_ICONS.dir, entry.name);
      button.type = 'button';
      button.addEventListener('click', () => showFolder(`${result.path.replace(/\/$/, '')}/${entry.name}`));
      els.folderList.append(button);
    }
  } catch (error) {
    els.folderList.replaceChildren(make('div', 'muted disk-empty', error.message));
  }
}

$('#refreshBtn').addEventListener('click', () => refresh());

$('#resetDiskBtn').addEventListener('click', () => {
  if (!activeDisk) return;
  activePartition = null;
  openAction({ action: 'reset-disk', title: 'Reset Disk to Defaults', description: `This removes partition and filesystem signatures on ${activeDisk.path}, then creates an empty GPT table. It does not overwrite all file data.`, destructive: true });
});
$('#createPartitionBtn').addEventListener('click', () => {
  if (!activeDisk) return;
  activePartition = null;
  openAction({
    action: 'create-partition', title: 'Add GPT Partition', description: 'Create a partition after the last existing partition. Enter a size in GiB, or leave it blank to use the remaining space.', destructive: true,
    fields: [{ type: 'text', name: 'sizeGiB', label: 'Size (GiB) — leave blank to use remaining space', placeholder: 'For example, 64' }],
  });
});
$('#deletePartitionBtn').addEventListener('click', () => {
  if (!activePartition) return;
  openAction({ action: 'delete-partition', title: 'Delete Partition', description: `Delete partition ${activePartition.path} from ${activeDisk.path}.`, destructive: true });
});
$('#formatBtn').addEventListener('click', () => {
  if (!activePartition) return;
  openAction({
    action: 'format', title: 'Format Partition', description: `Formatting ${activePartition.path} will erase its current filesystem data.`, destructive: true,
    fields: [
      { type: 'select', name: 'fsType', label: 'Filesystem', options: [{ value: 'ext4', label: 'ext4 (Linux)' }, { value: 'fat32', label: 'FAT32 (broad compatibility)' }] },
      { type: 'text', name: 'label', label: 'Volume label', value: activePartition.label || '' },
    ],
  });
});
$('#renameBtn').addEventListener('click', () => {
  if (!activePartition) return;
  openAction({ action: 'rename', title: 'Rename Volume', description: `Change the filesystem label for ${activePartition.path}.`, fields: [{ type: 'text', name: 'label', label: 'New label', value: activePartition.label || '' }] });
});
$('#autoMountBtn').addEventListener('click', async () => {
  if (!activePartition) return;
  try {
    if (activePartition.autoMount) {
      await postAction({ action: 'auto-mount-partition', device: activePartition.path, enabled: false });
      return;
    }
    const pathBox = textInput(`${homePath}/Mounts/${activePartition.label || activePartition.name}`);
    pathBox.name = 'mountPath';
    const row = make('div', 'folder-path-row');
    row.append(pathBox);
    const browse = make('button', 'btn', 'Browse…');
    browse.type = 'button';
    browse.addEventListener('click', async () => {
      const chosen = await openFolderPicker(homePath);
      if (chosen) pathBox.value = chosen;
    });
    row.append(browse);
    activeOperation = { action: 'auto-mount-partition', device: activePartition.path, enabled: true, pathBox };
    els.actionTitle.textContent = 'Enable Auto Mount at Boot';
    els.actionDescription.textContent = 'Add this partition to the system startup mount configuration. Choose an empty folder inside your home folder.';
    els.actionFields.replaceChildren(row);
    els.actionConfirm.classList.remove('btn-danger');
    els.actionConfirm.classList.add('btn-primary');
    els.actionConfirm.disabled = false;
    els.actionCancel.disabled = false;
    els.actionConfirm.textContent = 'Confirm';
    els.error.hidden = true;
    els.actionModal.hidden = false;
    pathBox.focus();
  } catch (error) { showError(error.message); }
});
$('#mountBtn').addEventListener('click', async () => {
  if (!activePartition) return;
  try {
    if (activePartition.mountpoints[0]) {
      await postAction({ action: 'unmount', device: activePartition.path });
      return;
    }
    const pathBox = textInput(`${homePath}/Mounts/${activePartition.label || activePartition.name}`);
    pathBox.name = 'mountPath';
    const row = make('div', 'folder-path-row');
    row.append(pathBox);
    const browse = make('button', 'btn', 'Browse…');
    browse.type = 'button';
    browse.addEventListener('click', async () => {
      const chosen = await openFolderPicker(homePath);
      if (chosen) pathBox.value = chosen;
    });
    row.append(browse);
    activeOperation = { action: 'mount', device: activePartition.path, pathBox };
    els.actionTitle.textContent = 'Mount Partition';
    els.actionDescription.textContent = 'Choose an empty folder inside your home folder as the mount point.';
    els.actionFields.replaceChildren(row);
    els.actionConfirm.classList.remove('btn-danger');
    els.actionConfirm.classList.add('btn-primary');
    els.actionConfirm.disabled = false;
    els.actionCancel.disabled = false;
    els.actionConfirm.textContent = 'Confirm';
    els.error.hidden = true;
    els.actionModal.hidden = false;
    pathBox.focus();
  } catch (error) { showError(error.message); }
});

els.actionForm.addEventListener('submit', async (event) => {
  event.preventDefault();
  if (!activeOperation) return;
  const body = { ...activeOperation };
  delete body.pathBox;
  for (const input of els.actionFields.querySelectorAll('[name]')) body[input.name] = input.value;
  const confirmText = els.actionConfirm.textContent;
  els.error.hidden = true;
  els.actionConfirm.disabled = true;
  els.actionCancel.disabled = true;
  els.actionConfirm.textContent = 'Working…';
  try {
    await postAction(body);
    closeAction();
  } catch (error) {
    showError(error.message);
    els.actionConfirm.disabled = false;
    els.actionCancel.disabled = false;
    els.actionConfirm.textContent = confirmText;
  }
});
els.actionCancel.addEventListener('click', closeAction);
els.actionModal.addEventListener('click', (event) => { if (event.target === els.actionModal && !els.actionCancel.disabled) closeAction(); });
$('#folderGo').addEventListener('click', () => showFolder(els.folderPath.value.trim()));
els.folderPath.addEventListener('keydown', (event) => { if (event.key === 'Enter') { event.preventDefault(); showFolder(els.folderPath.value.trim()); } });
$('#folderSelect').addEventListener('click', () => { pickedFolder = els.folderPath.value.trim(); els.folderModal.hidden = true; finishFolderPick?.(pickedFolder); finishFolderPick = null; });
$('#folderCancel').addEventListener('click', () => { pickedFolder = null; els.folderModal.hidden = true; finishFolderPick?.(null); finishFolderPick = null; });
els.folderModal.addEventListener('click', (event) => { if (event.target === els.folderModal) { pickedFolder = null; els.folderModal.hidden = true; finishFolderPick?.(null); finishFolderPick = null; } });

try {
  const config = await request('/api/config');
  homePath = config.home || '/';
} catch (error) {
  showError(error.message);
}
await refresh({ keepSelection: false });
