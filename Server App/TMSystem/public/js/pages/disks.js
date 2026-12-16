// TMSystem — Disks Management Page (Non-System Disks)

import { api } from '../api.js';
import { el, fill, toast, dialog, errorState } from '../ui.js';

function formatBytes(bytes) {
  const n = Number(bytes) || 0;
  if (n < 1024) return `${n} B`;
  const units = ['KiB', 'MiB', 'GiB', 'TiB', 'PiB'];
  let val = n;
  let idx = -1;
  while (val >= 1024 && idx < units.length - 1) {
    val /= 1024;
    idx += 1;
  }
  return `${val.toFixed(val >= 100 ? 0 : val >= 10 ? 1 : 2)} ${units[idx]}`;
}

export async function renderDisksPage(container) {
  let selectedPath = null;
  let state = { disks: [], mountRoot: '/var/lib/tmos/tmsystem' };

  async function refresh() {
    try {
      state = await api('GET', '/api/disks');
      if (!selectedPath || !state.disks.some((d) => d.path === selectedPath)) {
        selectedPath = state.disks[0]?.path || null;
      }
      paint();
    } catch (err) {
      fill(container, errorState(`Failed to load disks: ${err.message}`, refresh));
    }
  }

  async function execAction(payload, successFallback = 'Done') {
    try {
      const res = await api('POST', '/api/disks/action', payload);
      toast(res.message || successFallback, 'success');
      await refresh();
    } catch (err) {
      toast(err.message || 'Disk action failed', 'error');
    }
  }

  function openMountDialog(part) {
    const defaultName = (part.label || part.name || 'disk').replace(/[^A-Za-z0-9._-]/g, '_');
    const base = (state.mountRoot || '/var/lib/tmos/tmsystem').replace(/\/$/, '');
    const input = el('input', {
      class: 'input',
      type: 'text',
      value: `${base}/mounts/${defaultName}`,
      style: 'width: 100%; margin-top: 8px;',
    });
    const body = el('div', {}, [
      el('p', { class: 'hint' }, [`Mount ${part.path} (${part.fsType || 'unknown'}) to folder:`]),
      input,
    ]);
    dialog({
      title: `Mount ${part.path}`,
      body,
      confirmText: 'Mount',
      onConfirm: async () => {
        const mountPath = input.value.trim();
        if (!mountPath) { toast('Enter a mount folder path', 'error'); return false; }
        await execAction({ action: 'mount', device: part.path, mountPath });
      },
    });
  }

  function openFormatDialog(part) {
    const fsSelect = el('select', { class: 'input', style: 'width: 100%; margin-top: 8px;' }, [
      el('option', { value: 'ext4' }, ['ext4 (Linux)']),
      el('option', { value: 'fat32' }, ['FAT32']),
      el('option', { value: 'exfat' }, ['exFAT']),
    ]);
    const labelInput = el('input', {
      class: 'input',
      type: 'text',
      placeholder: 'Optional volume label',
      value: part.label || '',
      style: 'width: 100%; margin-top: 8px;',
    });
    const body = el('div', {}, [
      el('p', { class: 'hint', style: 'color: var(--danger, #ff6b6b);' }, [
        `All data on ${part.path} (${formatBytes(part.size)}) will be permanently erased.`,
      ]),
      el('label', { class: 'field-label', style: 'display:block; margin-top:12px;' }, ['Filesystem']),
      fsSelect,
      el('label', { class: 'field-label', style: 'display:block; margin-top:12px;' }, ['Label']),
      labelInput,
    ]);
    dialog({
      title: `Format ${part.path}`,
      body,
      confirmText: 'Format',
      danger: true,
      onConfirm: async () => {
        await execAction({
          action: 'format',
          device: part.path,
          fsType: fsSelect.value,
          label: labelInput.value.trim(),
        });
      },
    });
  }

  function openRenameDialog(part) {
    const input = el('input', {
      class: 'input',
      type: 'text',
      value: part.label || '',
      placeholder: 'New volume label',
      style: 'width: 100%; margin-top: 8px;',
    });
    const body = el('div', {}, [
      el('p', { class: 'hint' }, [`Rename label for ${part.path} (${part.fsType}):`]),
      input,
    ]);
    dialog({
      title: `Rename ${part.path}`,
      body,
      confirmText: 'Rename',
      onConfirm: async () => {
        await execAction({ action: 'rename', device: part.path, label: input.value.trim() });
      },
    });
  }

  function openCreatePartitionDialog(disk) {
    const fsSelect = el('select', { class: 'input', style: 'width: 100%; margin-top: 8px;' }, [
      el('option', { value: 'ext4' }, ['ext4 (Linux)']),
      el('option', { value: 'fat32' }, ['FAT32']),
      el('option', { value: 'exfat' }, ['exFAT']),
    ]);
    const labelInput = el('input', {
      class: 'input',
      type: 'text',
      placeholder: 'Optional volume label',
      style: 'width: 100%; margin-top: 8px;',
    });
    const body = el('div', {}, [
      el('p', { class: 'hint' }, [`Create a new partition on ${disk.path} (${formatBytes(disk.size)}) and format it:`]),
      el('label', { class: 'field-label', style: 'display:block; margin-top:12px;' }, ['Filesystem']),
      fsSelect,
      el('label', { class: 'field-label', style: 'display:block; margin-top:12px;' }, ['Label']),
      labelInput,
    ]);
    dialog({
      title: `Create Partition on ${disk.path}`,
      body,
      confirmText: 'Create',
      onConfirm: async () => {
        await execAction({
          action: 'create-partition',
          device: disk.path,
          fsType: fsSelect.value,
          label: labelInput.value.trim(),
        });
      },
    });
  }

  function openResetDiskDialog(disk) {
    const body = el('div', {}, [
      el('p', { class: 'hint', style: 'color: var(--danger, #ff6b6b);' }, [
        `Resetting ${disk.path} (${disk.model || 'Disk'}, ${formatBytes(disk.size)}) will wipe all partitions and create a fresh GPT table. All data will be lost.`,
      ]),
    ]);
    dialog({
      title: `Reset Disk ${disk.path}`,
      body,
      confirmText: 'Reset Disk',
      danger: true,
      onConfirm: async () => {
        await execAction({ action: 'reset-disk', device: disk.path });
      },
    });
  }

  function openDeletePartitionDialog(part) {
    const body = el('div', {}, [
      el('p', { class: 'hint', style: 'color: var(--danger, #ff6b6b);' }, [
        `Delete partition ${part.path} (${formatBytes(part.size)})? All data on this partition will be lost.`,
      ]),
    ]);
    dialog({
      title: `Delete ${part.path}`,
      body,
      confirmText: 'Delete',
      danger: true,
      onConfirm: async () => {
        await execAction({ action: 'delete-partition', device: part.path });
      },
    });
  }

  function toggleAutoMount(part) {
    if (part.autoMount) {
      execAction({ action: 'auto-mount-partition', device: part.path, enabled: false });
      return;
    }
    if (part.mountpoints && part.mountpoints.length > 0) {
      execAction({
        action: 'auto-mount-partition',
        device: part.path,
        enabled: true,
        mountPath: part.mountpoints[0],
      });
      return;
    }
    const defaultName = (part.label || part.name || 'disk').replace(/[^A-Za-z0-9._-]/g, '_');
    const base = (state.mountRoot || '/var/lib/tmos/tmsystem').replace(/\/$/, '');
    const input = el('input', {
      class: 'input',
      type: 'text',
      value: `${base}/mounts/${defaultName}`,
      style: 'width: 100%; margin-top: 8px;',
    });
    dialog({
      title: `Enable Auto-Mount for ${part.path}`,
      body: el('div', {}, [
        el('p', { class: 'hint' }, ['Mount folder on boot (/etc/fstab):']),
        input,
      ]),
      confirmText: 'Enable',
      onConfirm: async () => {
        const mountPath = input.value.trim();
        if (!mountPath) { toast('Enter a mount folder path', 'error'); return false; }
        await execAction({
          action: 'auto-mount-partition',
          device: part.path,
          enabled: true,
          mountPath,
        });
      },
    });
  }

  function paint() {
    const selected = state.disks.find((d) => d.path === selectedPath) || null;

    const header = el('div', { class: 'page-head', style: 'display:flex; justify-content:space-between; align-items:flex-end; flex-wrap:wrap; gap:12px;' }, [
      el('div', {}, [
        el('div', { class: 'eyebrow' }, ['Storage']),
        el('h1', { class: 'page-title' }, ['Disks']),
        el('p', { class: 'page-desc' }, ['Manage non-system disks: mount, auto-mount on boot, format, and partition. System disks are hidden for safety.']),
      ]),
      el('button', { class: 'btn secondary', type: 'button', onClick: refresh }, ['Refresh']),
    ]);

    if (state.disks.length === 0) {
      fill(container, el('div', { class: 'page' }, [
        header,
        el('div', { class: 'output-box', style: 'margin-top:20px; text-align:center; padding:40px 16px;' }, [
          el('h2', { style: 'margin-bottom:8px;' }, ['No external or secondary disks found']),
          el('p', { class: 'hint' }, ['Connect a USB drive, SD card, or secondary disk and click Refresh. System disks are excluded.']),
        ]),
      ]));
      return;
    }

    const diskRows = el('div', { class: 'rows', style: 'margin-top: 16px;' }, state.disks.map((disk) => {
      const active = disk.path === selectedPath;
      return el('div', {
        class: `item${active ? ' active' : ''}`,
        style: `cursor:pointer; border-left: 3px solid ${active ? 'var(--accent, #ff8a1e)' : 'transparent'};`,
        onClick: () => { selectedPath = disk.path; paint(); },
      }, [
        el('div', { class: 'item-main' }, [
          el('div', { style: 'display:flex; align-items:center; gap:8px; flex-wrap:wrap;' }, [
            el('span', { class: 'mono-hash', style: 'font-weight:600;' }, [disk.path]),
            el('span', { class: 'item-title' }, [disk.model || 'Storage Disk']),
            el('span', { class: 'badge muted' }, [formatBytes(disk.size)]),
            disk.transport ? el('span', { class: 'badge muted' }, [disk.transport.toUpperCase()]) : null,
            disk.partitionTable ? el('span', { class: 'badge muted' }, [disk.partitionTable.toUpperCase()]) : null,
          ].filter(Boolean)),
          el('div', { class: 'item-meta', style: 'margin-top:4px; font-size:12px; color:var(--muted);' }, [
            `${disk.partitions.length} partition(s)`,
          ]),
        ]),
      ]);
    }));

    const detailNodes = [];
    if (selected) {
      const diskActions = el('div', { style: 'display:flex; justify-content:space-between; align-items:center; flex-wrap:wrap; gap:10px; margin-top:24px; margin-bottom:12px;' }, [
        el('div', {}, [
          el('h2', { style: 'margin:0;' }, [`${selected.path} — ${selected.model || 'Disk'}`]),
          el('span', { class: 'hint' }, [`${formatBytes(selected.size)} · ${selected.partitionTable ? selected.partitionTable.toUpperCase() : 'No partition table'}`]),
        ]),
        el('div', { style: 'display:flex; gap:8px; flex-wrap:wrap;' }, [
          el('button', { class: 'btn primary btn-sm', type: 'button', onClick: () => openCreatePartitionDialog(selected) }, ['Create Partition']),
          el('button', { class: 'btn danger btn-sm', type: 'button', onClick: () => openResetDiskDialog(selected) }, ['Reset Disk (GPT)']),
        ]),
      ]);
      detailNodes.push(diskActions);

      if (selected.partitions.length === 0) {
        detailNodes.push(el('div', { class: 'output-box', style: 'padding:24px; text-align:center;' }, [
          el('p', { class: 'hint' }, ['No partitions on this disk. Click "Create Partition" to initialize and format it.']),
        ]));
      } else {
        const partList = el('div', { class: 'rows' }, selected.partitions.map((part) => {
          const mounted = part.mountpoints && part.mountpoints.length > 0;
          const mp = mounted ? part.mountpoints[0] : null;
          return el('div', { class: 'item', style: 'flex-direction:column; align-items:stretch; gap:10px;' }, [
            el('div', { style: 'display:flex; justify-content:space-between; align-items:center; flex-wrap:wrap; gap:8px;' }, [
              el('div', { style: 'display:flex; align-items:center; gap:8px; flex-wrap:wrap;' }, [
                el('span', { class: 'mono-hash', style: 'font-weight:600;' }, [part.path]),
                el('span', { class: 'badge muted' }, [formatBytes(part.size)]),
                el('span', { class: 'badge muted' }, [part.fsType || 'unformatted']),
                part.label ? el('span', { class: 'badge muted' }, [part.label]) : null,
                el('span', { class: `badge ${part.autoMount ? 'ok' : 'muted'}` }, [`Auto-mount: ${part.autoMount ? 'ON' : 'OFF'}`]),
              ].filter(Boolean)),
              el('div', { style: 'font-size:12px; color:var(--muted);' }, [
                mp
                  ? el('a', { href: `#files/${encodeURIComponent(mp)}`, style: 'color:var(--accent, #ff8a1e); text-decoration:none;' }, [`Mounted: ${mp}`])
                  : 'Not mounted',
              ]),
            ]),
            el('div', { style: 'display:flex; gap:8px; flex-wrap:wrap;' }, [
              mounted
                ? el('button', { class: 'btn secondary btn-sm', type: 'button', onClick: () => execAction({ action: 'unmount', device: part.path }) }, ['Unmount'])
                : el('button', { class: 'btn primary btn-sm', type: 'button', onClick: () => openMountDialog(part), disabled: !part.fsType }, ['Mount']),
              el('button', { class: 'btn secondary btn-sm', type: 'button', onClick: () => toggleAutoMount(part), disabled: !part.uuid }, [
                part.autoMount ? 'Disable Auto-Mount' : 'Enable Auto-Mount',
              ]),
              el('button', { class: 'btn secondary btn-sm', type: 'button', onClick: () => openRenameDialog(part), disabled: mounted || !part.fsType }, ['Rename']),
              el('button', { class: 'btn secondary btn-sm', type: 'button', onClick: () => openFormatDialog(part), disabled: mounted }, ['Format']),
              el('button', { class: 'btn danger btn-sm', type: 'button', onClick: () => openDeletePartitionDialog(part), disabled: mounted }, ['Delete']),
            ]),
          ]);
        }));
        detailNodes.push(partList);
      }
    }

    fill(container, el('div', { class: 'page' }, [
      header,
      diskRows,
      ...detailNodes,
    ]));
  }

  fill(container, el('div', { class: 'page' }, [
    el('div', { class: 'empty', style: 'padding:40px 16px; color:var(--muted);' }, ['Loading disks...']),
  ]));
  await refresh();
}
