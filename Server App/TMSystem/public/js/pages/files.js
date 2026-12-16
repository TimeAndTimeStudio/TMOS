// TMSystem — File Manager Page
// Styled to match TMGit with unified path box, compact rows, vertically centered dates, and hidden native file inputs.

import { api, uploadFileXHR } from '../api.js';
import {
  el,
  fill,
  clear,
  toast,
  dialog,
  formatBytes,
  formatDate,
  errorState,
  svgIcon,
} from '../ui.js';

// Helper to extract all files recursively from a directory handle (File System Access API)
async function getFilesFromDirectoryHandle(dirHandle, basePath = '') {
  const currentPath = basePath ? `${basePath}/${dirHandle.name}` : dirHandle.name;
  const entries = [];
  let hasChildren = false;

  for await (const [name, handle] of dirHandle.entries()) {
    hasChildren = true;
    if (handle.kind === 'file') {
      const file = await handle.getFile();
      entries.push({
        file,
        path: `${currentPath}/${name}`,
      });
    } else if (handle.kind === 'directory') {
      const subEntries = await getFilesFromDirectoryHandle(handle, currentPath);
      entries.push(...subEntries);
    }
  }

  // If this directory has no files or subdirectories, record it as an empty directory
  if (!hasChildren) {
    entries.push({
      isEmptyDir: true,
      path: currentPath,
    });
  }

  return entries;
}

export async function renderFilesPage(container, relPath = '') {
  const decodedPath = relPath ? decodeURIComponent(relPath).replace(/^\/+/, '') : '';
  const currentDisplayPath = decodedPath ? `/${decodedPath}` : '/';

  // Native file inputs kept hidden in DOM so all browser engines recognize attributes
  const fileInput = document.createElement('input');
  fileInput.type = 'file';
  fileInput.multiple = true;
  fileInput.style.cssText = 'display: none;';
  fileInput.onchange = (e) => {
    const files = Array.from(e.target.files).map(f => ({ file: f, path: f.name }));
    if (files.length > 0) startUpload(files, decodedPath, container);
    e.target.value = '';
  };

  const folderInput = document.createElement('input');
  folderInput.type = 'file';
  folderInput.setAttribute('webkitdirectory', '');
  folderInput.setAttribute('directory', '');
  folderInput.setAttribute('multiple', '');
  folderInput.webkitdirectory = true;
  folderInput.style.cssText = 'display: none;';
  folderInput.onchange = (e) => {
    const rawFiles = Array.from(e.target.files);
    const files = rawFiles.map((f) => {
      // In webkitdirectory, f.webkitRelativePath starts with the chosen folder name
      const rel = f.webkitRelativePath || f.name;
      return { file: f, path: rel };
    });
    if (files.length > 0) startUpload(files, decodedPath, container);
    e.target.value = '';
  };

  async function pickFolder() {
    if (typeof window.showDirectoryPicker === 'function') {
      try {
        const dirHandle = await window.showDirectoryPicker();
        const files = await getFilesFromDirectoryHandle(dirHandle);
        if (files.length > 0) {
          startUpload(files, decodedPath, container);
        }
        return;
      } catch (err) {
        if (err.name === 'AbortError') return;
      }
    }
    folderInput.click();
  }

  // 1. Unified Path Box (Stretched full width, press Enter to jump)
  const pathInput = el('input', {
    type: 'text',
    class: 'input form-control-mono path-bar-input',
    placeholder: 'Path (e.g. /home/timeandtime, /etc, /var/log)...',
    value: currentDisplayPath,
  });

  const pathControls = [];
  if (decodedPath) {
    const parentRel = decodedPath.includes('/') ? decodedPath.slice(0, decodedPath.lastIndexOf('/')) : '';
    const parentHash = parentRel ? `#files/${encodeURIComponent(parentRel)}` : '#files';
    pathControls.push(el('a', {
      href: parentHash,
      class: 'btn secondary path-bar-btn',
      title: 'Go to parent folder',
      onClick: (e) => {
        e.preventDefault();
        window.location.hash = parentHash;
      },
    }, [
      svgIcon('arrow-left', 14),
      el('span', { text: 'Up' }),
    ]));
  }

  pathControls.push(pathInput);

  const unifiedPathBar = el('form', {
    class: 'path-bar',
    onSubmit: (e) => {
      e.preventDefault();
      const val = pathInput.value.trim().replace(/^\/+/, '');
      window.location.hash = val ? `#files/${encodeURIComponent(val)}` : '#files';
    },
  }, pathControls);

  // 2. Action Buttons (Industrial Dark square buttons — spaced out)
  const actionsBar = el('div', {
    class: 'file-actions-bar',
  }, [
    el('button', {
      type: 'button',
      class: 'btn primary',
      onClick: () => handleCustomFileInput(decodedPath, itemsWrap, container),
    }, ['+ New file']),
    el('button', {
      type: 'button',
      class: 'btn secondary',
      onClick: () => handleCreateFolder(decodedPath, itemsWrap, container),
    }, ['+ New folder']),
    el('button', {
      type: 'button',
      class: 'btn secondary',
      onClick: () => fileInput.click(),
    }, [svgIcon('download', 14), el('span', { text: 'Upload files' })]),
    el('button', {
      type: 'button',
      class: 'btn secondary',
      onClick: () => folderInput.click(),
    }, [svgIcon('folder', 14), el('span', { text: 'Upload folder' })]),
  ]);

  // Upload Progress Box
  const progressBox = el('div', {
    id: 'upload-progress-box',
    style: 'display: none; margin-bottom: 16px;',
  });

  // Items wrapper (.rows list)
  const itemsWrap = el('div', { class: 'rows' }, [
    el('div', { class: 'empty' }, [
      el('h2', { text: 'Loading files' }),
    ]),
  ]);

  const hiddenInputs = el('div', {
    style: 'display: none;',
    'aria-hidden': 'true',
  }, [fileInput, folderInput]);

  const page = el('div', {}, [
    el('div', { class: 'page-head', style: 'margin-bottom: 24px;' }, [
      el('div', { class: 'eyebrow' }, ['File System']),
      el('h1', { class: 'page-title' }, ['Files']),
    ]),
    unifiedPathBar,
    actionsBar,
    progressBox,
    itemsWrap,
    hiddenInputs,
  ]);

  fill(container, page);

  // Load directory entries
  await loadEntries(decodedPath, itemsWrap, container);
}

async function loadEntries(dirPath, itemsWrap, container) {
  try {
    const data = await api('GET', `/api/files?path=${encodeURIComponent(dirPath)}`);
    renderItems(data, dirPath, itemsWrap, container);
  } catch (err) {
    fill(itemsWrap, errorState(`Failed to list files in '/${dirPath}': ${err.message}`, () => {
      loadEntries(dirPath, itemsWrap, container);
    }));
  }
}

function renderItems(data, dirPath, itemsWrap, container) {
  const entries = data.entries || [];

  if (entries.length === 0) {
    fill(itemsWrap, el('div', { class: 'empty' }, [
      el('h2', { text: 'This folder is empty' }),
      el('p', { class: 'hint', text: 'Create files or upload folder using the buttons above.' }),
    ]));
    return;
  }

  const nodes = entries.map((entry) => {
    const isDir = entry.type === 'dir';
    const isLink = entry.type === 'symlink';
    const fullRelPath = dirPath ? `${dirPath}/${entry.name}` : entry.name;
    const absDisplayPath = '/' + fullRelPath;

    const row = el('div', { class: 'item' });

    // Left Column: Icon + Name
    const icon = svgIcon(isDir ? 'folder' : (isLink ? 'arrow-left' : 'file'), 14);

    let nameLink;
    if (isDir) {
      nameLink = el('a', {
        href: `#files/${encodeURIComponent(fullRelPath)}`,
        class: 'item-title',
        title: `Open folder /${fullRelPath}`,
        onClick: (e) => {
          e.preventDefault();
          window.location.hash = `#files/${encodeURIComponent(fullRelPath)}`;
        },
      }, [entry.name]);
    } else {
      nameLink = el('span', {
        class: 'item-title',
        title: `/${fullRelPath}`,
      }, [entry.name]);
    }

    const left = el('div', { class: 'item-left' }, [
      icon,
      nameLink,
    ]);

    // Middle Column: Size + Date (Vertically centered along y-axis, NO comma, NO 'directory' text, blank size for folder)
    const mid = el('div', { class: 'item-mid mono' }, [
      el('span', { class: 'item-size', text: isDir ? '' : formatBytes(entry.size) }),
      el('span', { class: 'item-date', text: formatDate(entry.mtime) }),
    ]);

    // Right Column: Action Buttons (Compact, vertically centered)
    const sideActions = [];

    if (isDir) {
      // Open folder button
      sideActions.push(el('button', {
        type: 'button',
        class: 'btn secondary',
        title: 'Open folder',
        onClick: () => {
          window.location.hash = `#files/${encodeURIComponent(fullRelPath)}`;
        },
      }, [
        svgIcon('folder', 12),
        el('span', { text: 'Open' }),
      ]));
    } else {
      // Download file button
      sideActions.push(el('a', {
        class: 'btn secondary',
        href: `/api/files/download?path=${encodeURIComponent(fullRelPath)}`,
        download: entry.name,
        title: 'Download file',
      }, [
        svgIcon('download', 12),
        el('span', { text: 'Download' }),
      ]));
    }

    // Copy path button (available for both files and folders)
    sideActions.push(el('button', {
      type: 'button',
      class: 'btn secondary',
      title: 'Copy absolute path',
      onClick: async () => {
        try {
          await navigator.clipboard.writeText(absDisplayPath);
          toast(`Copied path: ${absDisplayPath}`);
        } catch {
          toast(absDisplayPath);
        }
      },
    }, [
      svgIcon('copy', 12),
      el('span', { text: 'Copy path' }),
    ]));

    // Rename button
    sideActions.push(el('button', {
      type: 'button',
      class: 'btn secondary',
      title: 'Rename entry',
      onClick: () => handleRename(fullRelPath, entry.name, dirPath, itemsWrap, container),
    }, [
      svgIcon('edit', 12),
      el('span', { text: 'Rename' }),
    ]));

    // Delete button
    sideActions.push(el('button', {
      type: 'button',
      class: 'btn danger',
      title: 'Delete entry',
      onClick: () => handleDelete(fullRelPath, entry.name, isDir, dirPath, itemsWrap, container),
    }, [
      svgIcon('trash', 12),
      el('span', { text: 'Delete' }),
    ]));

    const side = el('div', { class: 'item-side' }, sideActions);

    row.append(left, mid, side);
    return row;
  });

  fill(itemsWrap, ...nodes);
}

// Custom Input File Handler
async function handleCustomFileInput(dirPath, itemsWrap, container) {
  const nameInput = el('input', {
    type: 'text',
    class: 'input form-control-mono',
    placeholder: 'filename (e.g. config.json, script.sh)',
  });

  const contentArea = el('textarea', {
    class: 'input form-control-mono',
    rows: '8',
    placeholder: 'Enter file contents here...',
    style: 'min-height: 140px; margin-top: 8px;',
  });

  const body = el('div', { class: 'dialog-body' }, [
    el('p', { class: 'hint', text: `Create new file in /${dirPath || ''}` }),
    el('div', { class: 'form-group' }, [
      el('label', { class: 'form-label', text: 'File Name' }),
      nameInput,
    ]),
    el('div', { class: 'form-group', style: 'margin-top: 12px;' }, [
      el('label', { class: 'form-label', text: 'File Content (Optional)' }),
      contentArea,
    ]),
  ]);

  const dialogElem = document.getElementById('app-dialog');
  const dialogContent = document.getElementById('dialog-content');
  if (!dialogElem || !dialogContent) return;

  const onCancel = () => dialogElem.close();

  const onConfirm = async () => {
    const filename = nameInput.value.trim();
    if (!filename) {
      toast('Filename is required', 'error');
      return;
    }

    const filePath = dirPath ? `${dirPath}/${filename}` : filename;
    const content = contentArea.value;

    try {
      await api('POST', '/api/files/create', { path: filePath, content });
      dialogElem.close();
      toast(`Created file '/${filePath}'`);
      await loadEntries(dirPath, itemsWrap, container);
    } catch (err) {
      toast(err.message, 'error');
    }
  };

  const modal = el('div', {}, [
    el('h3', { class: 'dialog-title', text: 'Create New File' }),
    body,
    el('div', { class: 'dialog-actions' }, [
      el('button', { type: 'button', class: 'btn secondary', onClick: onCancel }, ['Cancel']),
      el('button', { type: 'button', class: 'btn primary', onClick: onConfirm }, ['Create File']),
    ]),
  ]);

  fill(dialogContent, modal);
  dialogElem.showModal();
  nameInput.focus();
}

// Create Folder Handler
async function handleCreateFolder(dirPath, itemsWrap, container) {
  const newName = await dialog({
    title: 'Create New Folder',
    body: `Enter directory name inside /${dirPath || ''}:`,
    confirmText: 'Create Folder',
    input: { placeholder: 'Folder name' },
  });

  if (!newName) return;

  const targetPath = dirPath ? `${dirPath}/${newName}` : newName;
  try {
    await api('POST', '/api/files/mkdir', { path: targetPath });
    toast(`Created directory '/${targetPath}'`);
    await loadEntries(dirPath, itemsWrap, container);
  } catch (err) {
    toast(err.message, 'error');
  }
}

// Rename Handler
async function handleRename(oldPath, oldName, dirPath, itemsWrap, container) {
  const newName = await dialog({
    title: 'Rename',
    body: `Enter new name for '${oldName}':`,
    confirmText: 'Rename',
    input: { value: oldName, placeholder: 'New entry name' },
  });

  if (!newName || newName === oldName) return;

  try {
    await api('POST', '/api/files/rename', { path: oldPath, newName });
    toast(`Renamed '${oldName}' to '${newName}'`);
    await loadEntries(dirPath, itemsWrap, container);
  } catch (err) {
    toast(err.message, 'error');
  }
}

// Delete Handler
async function handleDelete(targetPath, name, isDir, dirPath, itemsWrap, container) {
  const confirmed = await dialog({
    title: isDir ? 'Delete Folder?' : 'Delete File?',
    body: `Are you sure you want to permanently delete '${name}'? This action cannot be undone.`,
    confirmText: 'Delete Permanently',
    isDanger: true,
  });

  if (!confirmed) return;

  try {
    await api('DELETE', `/api/files?path=${encodeURIComponent(targetPath)}`);
    toast(`Deleted '${name}'`);
    await loadEntries(dirPath, itemsWrap, container);
  } catch (err) {
    toast(err.message, 'error');
  }
}

// Upload Execution
async function startUpload(fileEntries, currentDirPath, container) {
  if (!fileEntries || fileEntries.length === 0) return;

  // 1. Check if an existing folder in the destination conflicts with the uploaded folder
  const firstRel = fileEntries[0].path || fileEntries[0].file?.name || '';
  const isFolderUpload = firstRel.includes('/');
  let autoOverwrite = false;

  if (isFolderUpload) {
    const topFolderName = firstRel.split('/')[0];
    try {
      const existingList = await api('GET', `/api/files?path=${encodeURIComponent(currentDirPath || '')}`);
      const existingEntry = (existingList && existingList.entries) ? existingList.entries.find(e => e.name === topFolderName) : null;
      if (existingEntry) {
        const choice = await dialog({
          title: 'Folder already exists',
          body: `A folder or item named '${topFolderName}' already exists in /${currentDirPath || ''}. Do you want to merge / overwrite into it?`,
          confirmText: 'Overwrite / Merge',
          cancelText: 'Cancel',
          isDanger: true,
        });
        if (!choice) {
          toast('Upload cancelled (folder already exists)');
          return;
        }
        autoOverwrite = true;
      }
    } catch {}
  }

  const progressBox = document.getElementById('upload-progress-box');
  if (!progressBox) return;

  progressBox.style.display = 'block';
  clear(progressBox);

  const statusLabel = el('div', { class: 'form-label', text: `Uploading ${fileEntries.length} file(s)...` });
  const progressBar = el('div', { class: 'progress-bar' });
  const progressFill = el('div', { class: 'progress-fill' });
  progressBar.append(progressFill);

  const cancelBtn = el('button', {
    type: 'button',
    class: 'btn secondary btn-sm',
    style: 'margin-top: 8px;',
    text: 'Cancel Upload',
  });

  progressBox.append(statusLabel, progressBar, cancelBtn);

  const abortController = new AbortController();
  let aborted = false;
  let activeUpload = null;
  let currentSessionId = null;

  cancelBtn.onclick = async () => {
    if (aborted) return;
    aborted = true;
    abortController.abort();
    if (activeUpload && typeof activeUpload.abort === 'function') {
      try { activeUpload.abort(); } catch {}
    }
    statusLabel.textContent = 'Cancelling upload...';
    if (currentSessionId) {
      try {
        await api('DELETE', `/api/uploads/${currentSessionId}`);
      } catch {}
    }
    toast('Upload cancelled');
    progressBox.style.display = 'none';
  };

  try {
    const sessionRes = await api('POST', '/api/uploads', { path: currentDirPath || '' });
    currentSessionId = sessionRes.id;
    const sessionId = sessionRes.id;

    let uploadedCount = 0;
    let hasActualFiles = false;
    const totalFiles = fileEntries.length;

    for (let i = 0; i < totalFiles; i++) {
      if (aborted) break;

      const entry = fileEntries[i];
      if (entry.isEmptyDir) {
        try {
          await api('POST', '/api/files/mkdir', { path: currentDirPath ? `${currentDirPath}/${entry.path}` : entry.path });
          uploadedCount++;
        } catch (err) {
          console.warn('Directory creation note:', err);
        }
        continue;
      }

      hasActualFiles = true;
      const { file, path: entryPath } = entry;
      const cleanRel = (entryPath || file.name).replace(/^\/+/, '');

      statusLabel.textContent = `Uploading (${i + 1}/${totalFiles}): ${file.name}`;
      const pct = Math.round(((i) / totalFiles) * 100);
      progressFill.style.width = `${pct}%`;

      const uploadUrl = `/api/uploads/${sessionId}/files?path=${encodeURIComponent(cleanRel)}`;

      activeUpload = uploadFileXHR(
        uploadUrl,
        file,
        (loaded, total) => {
          if (total > 0) {
            const filePct = loaded / total;
            const totalPct = Math.round(((i + filePct) / totalFiles) * 100);
            progressFill.style.width = `${totalPct}%`;
          }
        },
        abortController.signal
      );

      await activeUpload;
      activeUpload = null;
      uploadedCount++;
    }

    if (!aborted) {
      statusLabel.textContent = 'Finalizing files...';
      progressFill.style.width = '100%';

      if (hasActualFiles) {
        try {
          const commitUrl = autoOverwrite ? `/api/uploads/${sessionId}/commit?overwrite=1` : `/api/uploads/${sessionId}/commit`;
          await api('POST', commitUrl);
        } catch (commitErr) {
          if (commitErr.status === 409) {
            const overwrite = await dialog({
              title: 'Files already exist',
              body: commitErr.message || 'Some files already exist in this directory. Do you want to overwrite them?',
              confirmText: 'Overwrite',
              cancelText: 'Cancel',
              isDanger: true,
            });
            if (overwrite) {
              await api('POST', `/api/uploads/${sessionId}/commit?overwrite=1`);
            } else {
              await api('DELETE', `/api/uploads/${sessionId}`).catch(() => {});
              toast('Upload cancelled (files already exist)');
              progressBox.style.display = 'none';
              return;
            }
          } else {
            throw commitErr;
          }
        }
      } else {
        await api('DELETE', `/api/uploads/${sessionId}`).catch(() => {});
      }
      toast(`Successfully uploaded ${uploadedCount} item(s)`);
      progressBox.style.display = 'none';

      // Refresh view
      const itemsWrap = container.querySelector('.rows');
      if (itemsWrap) await loadEntries(currentDirPath, itemsWrap, container);
    }
  } catch (err) {
    if (!aborted && err.name !== 'AbortError') {
      let msg = err.message || 'Unknown error';
      if (err.status === 403 || (err.message && (err.message.includes('EACCES') || err.message.includes('permission denied')))) {
        msg = `Permission denied in '/${currentDirPath || ''}'. Navigate to a writable directory like /home/timeandtime or /tmp to upload.`;
      }
      toast(`Upload failed: ${msg}`, 'error');
    }
    progressBox.style.display = 'none';
  }
}
