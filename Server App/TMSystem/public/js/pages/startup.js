// TMSystem — Startup Commands Page
// Date: 2026-11-16

import { api } from '../api.js';
import { el, fill, toast, dialog, errorState } from '../ui.js';
import { getPrefillParams } from '../main.js';

export async function renderStartupPage(container) {
  const prefill = getPrefillParams();

  // Add Form
  const nameInput = el('input', {
    type: 'text',
    class: 'input form-control',
    placeholder: 'e.g. minecraft',
    value: (prefill && prefill.name) || '',
  });

  const folderInput = el('input', {
    type: 'text',
    class: 'input form-control-mono',
    placeholder: 'e.g. servers/minecraft',
    value: (prefill && prefill.cwd) || '',
  });

  const cmdInput = el('input', {
    type: 'text',
    class: 'input form-control-mono',
    placeholder: 'e.g. ./start.sh',
    value: (prefill && prefill.command) || '',
  });

  const formErr = el('div', { class: 'form-err', style: 'display: none;' });

  const addForm = el('form', {
    class: 'output-box',
    style: 'padding: 24px; margin-bottom: 28px;',
    onSubmit: async (e) => {
      e.preventDefault();
      formErr.style.display = 'none';

      const name = nameInput.value.trim();
      const cwd = folderInput.value.trim();
      const command = cmdInput.value.trim();

      if (!name || !command) {
        formErr.textContent = 'Name and Command are required';
        formErr.style.display = 'block';
        return;
      }

      try {
        await api('POST', '/api/startup', { name, cwd, command });
        toast(`Added startup command '${name}'`);
        nameInput.value = '';
        folderInput.value = '';
        cmdInput.value = '';
        await loadStartupEntries(entriesList, container);
      } catch (err) {
        formErr.textContent = err.message;
        formErr.style.display = 'block';
      }
    },
  }, [
    el('div', { class: 'eyebrow', style: 'margin-bottom: 16px;' }, ['Add Startup Command']),
    el('div', { class: 'form-inline', style: 'gap: 16px;' }, [
      el('div', { style: 'flex: 1; min-width: 140px;' }, [
        el('label', { class: 'form-label' }, ['Name']),
        nameInput,
      ]),
      el('div', { style: 'flex: 1.5; min-width: 180px;' }, [
        el('label', { class: 'form-label' }, ['Folder']),
        folderInput,
      ]),
      el('div', { style: 'flex: 2; min-width: 220px;' }, [
        el('label', { class: 'form-label' }, ['Command']),
        cmdInput,
      ]),
      el('button', { type: 'submit', class: 'btn primary' }, ['Add']),
    ]),
    formErr,
  ]);

  const entriesList = el('div', { id: 'startup-entries-list', style: 'display: flex; flex-direction: column; gap: 24px; margin-top: 28px;' }, [
    el('div', { style: 'padding: 24px; color: var(--muted);' }, ['Loading startup commands']),
  ]);

  const page = el('div', {}, [
    el('div', { class: 'page-head', style: 'margin-bottom: 32px;' }, [
      el('div', { class: 'eyebrow' }, ['Startup']),
      el('h1', { class: 'page-title' }, ['Startup Commands']),
      el('p', { class: 'page-desc' }, ['Run when the machine boots, each in its own terminal session.']),
    ]),
    addForm,
    entriesList,
  ]);

  fill(container, page);
  await loadStartupEntries(entriesList, container);
}

async function loadStartupEntries(listContainer, mainContainer) {
  try {
    const data = await api('GET', '/api/startup');
    renderEntries(data.entries || [], listContainer, mainContainer);
  } catch (err) {
    fill(listContainer, errorState(`Failed to load startup commands: ${err.message}`, () => {
      loadStartupEntries(listContainer, mainContainer);
    }));
  }
}

function renderEntries(entries, listContainer, mainContainer) {
  if (entries.length === 0) {
    fill(listContainer, el('div', {
      class: 'output-box empty',
      style: 'text-align: center; padding: 48px 24px; color: var(--muted);',
    }, [
      el('h2', { text: 'No startup commands configured yet' }),
      el('p', { class: 'hint', text: 'Add commands using the form above.' }),
    ]));
    return;
  }

  const items = entries.map((entry) => {
    const isRunning = entry.running;
    const isEnabled = entry.enabled;

    const badges = el('div', { style: 'display: flex; gap: 8px; align-items: center;' }, [
      el('button', {
        type: 'button',
        class: `badge ${isEnabled ? 'accent' : 'muted'}`,
        style: 'cursor: pointer;',
        title: isEnabled ? 'Click to disable' : 'Click to enable',
        onClick: async () => {
          try {
            await api('PATCH', `/api/startup/${entry.id}`, { enabled: !isEnabled });
            toast(`Command '${entry.name}' ${!isEnabled ? 'enabled' : 'disabled'}`);
            await loadStartupEntries(listContainer, mainContainer);
          } catch (err) {
            toast(err.message, true);
          }
        },
      }, [isEnabled ? 'ON' : 'OFF']),
      el('span', {
        class: `badge ${isRunning ? 'accent' : 'muted'}`,
      }, [isRunning ? 'RUNNING' : 'STOPPED']),
    ]);

    const headerLine = el('div', {
      style: 'display: flex; justify-content: space-between; align-items: center; margin-bottom: 12px; flex-wrap: wrap; gap: 8px;',
    }, [
      el('div', { style: 'display: flex; align-items: center; gap: 12px;' }, [
        el('strong', { style: 'font-size: 16px; font-weight: 600;' }, [entry.name]),
        badges,
      ]),
      el('span', { class: 'mono', style: 'color: var(--muted);' }, [
        entry.cwd ? `cd: ${entry.cwd}` : '',
      ]),
    ]);

    const commandLine = el('div', {
      class: 'mono',
      style: 'color: var(--text); background: var(--bg); padding: 12px 14px; border: 1px solid var(--line); margin-bottom: 16px;',
    }, [entry.command]);

    // Snapshot box toggle
    const snapshotBox = el('div', {
      class: 'output-box',
      style: 'display: none; margin-top: 16px; background: var(--surface-2);',
    });

    const outputToggleBtn = el('button', {
      type: 'button',
      class: 'btn secondary btn-sm',
      onClick: async () => {
        if (snapshotBox.style.display === 'none') {
          snapshotBox.style.display = 'block';
          outputToggleBtn.textContent = 'Output ▴';
          await loadOutput(entry.id, snapshotBox);
        } else {
          snapshotBox.style.display = 'none';
          outputToggleBtn.textContent = 'Output ▾';
        }
      },
    }, ['Output ▾']);

    // Terminal URL
    const terminalUrl = `/terminal?cwd=${encodeURIComponent(entry.cwd || '')}&command=${encodeURIComponent(entry.attachCommand)}`;

    const openTerminalLink = el('a', {
      href: terminalUrl,
      target: '_blank',
      rel: 'noopener noreferrer',
      class: 'btn secondary btn-sm',
    }, ['Open in terminal ↗']);

    // Run now button
    const runBtn = el('button', {
      type: 'button',
      class: 'btn secondary btn-sm',
      disabled: isRunning ? 'true' : null,
      onClick: async () => {
        try {
          await api('POST', `/api/startup/${entry.id}/run`);
          toast(`Started session for '${entry.name}'`);
          await loadStartupEntries(listContainer, mainContainer);
        } catch (err) {
          if (err.code === 'ALREADY_RUNNING') toast('Already running');
          else toast(err.message, true);
        }
      },
    }, ['Run now']);

    // Stop button
    const stopBtn = el('button', {
      type: 'button',
      class: 'btn secondary btn-sm',
      disabled: !isRunning ? 'true' : null,
      onClick: async () => {
        const confirmed = await dialog({
          title: `Stop '${entry.name}'?`,
          body: 'The program running in it will be terminated.',
          confirmText: 'Stop',
          isDanger: true,
        });
        if (!confirmed) return;

        try {
          await api('POST', `/api/startup/${entry.id}/stop`);
          toast(`Stopped session for '${entry.name}'`);
          await loadStartupEntries(listContainer, mainContainer);
        } catch (err) {
          toast(err.message, true);
        }
      },
    }, ['Stop']);

    // Remove button
    const removeBtn = el('button', {
      type: 'button',
      class: 'btn danger btn-sm',
      onClick: async () => {
        const confirmed = await dialog({
          title: `Remove '${entry.name}' from startup?`,
          body: 'A session that is already running is not stopped.',
          confirmText: 'Remove',
          isDanger: true,
        });
        if (!confirmed) return;

        try {
          await api('DELETE', `/api/startup/${entry.id}`);
          toast(`Removed '${entry.name}'`);
          await loadStartupEntries(listContainer, mainContainer);
        } catch (err) {
          toast(err.message, true);
        }
      },
    }, ['Remove']);

    // Actions row
    const actionsRow = el('div', {
      style: 'display: flex; gap: 10px; align-items: center; flex-wrap: wrap;',
    }, [
      outputToggleBtn,
      openTerminalLink,
      runBtn,
      stopBtn,
      removeBtn,
    ]);

    // Attach command chip
    const attachChip = el('div', {
      class: 'mono',
      style: 'margin-top: 14px; font-size: 12px; color: var(--muted); display: flex; align-items: center; gap: 8px; flex-wrap: wrap;',
    }, [
      'Attach from any terminal:',
      el('span', {
        style: 'background: var(--bg); padding: 4px 8px; border: 1px solid var(--line); display: inline-flex; align-items: center; gap: 8px;',
      }, [
        el('span', {}, [entry.attachCommand]),
        el('button', {
          type: 'button',
          class: 'btn secondary btn-sm',
          style: 'padding: 0 8px; height: 26px; min-height: 26px;',
          onClick: () => {
            navigator.clipboard.writeText(entry.attachCommand).then(() => {
              toast('Copied attach command to clipboard');
            }).catch(() => {
              toast('Failed to copy to clipboard', true);
            });
          },
        }, ['Copy']),
      ]),
    ]);

    return el('div', {
      class: 'output-box',
      style: 'padding: 24px; margin-bottom: 20px;',
    }, [
      headerLine,
      commandLine,
      actionsRow,
      snapshotBox,
      attachChip,
    ]);
  });

  fill(listContainer, ...items);
}

async function loadOutput(id, snapshotBox) {
  fill(snapshotBox, el('div', { style: 'color: var(--muted); font-size: 12px;' }, ['Fetching output snapshot...']));

  try {
    const data = await api('GET', `/api/startup/${id}/output`);
    const pre = el('pre', {
      class: 'mono',
      style: 'margin: 0; white-space: pre-wrap; word-break: break-all; max-height: 300px; overflow: auto; padding: 12px; background: var(--bg); border: 1px solid var(--line);',
    }, [data.text || '(empty output)']);

    const header = el('div', {
      style: 'display: flex; justify-content: space-between; align-items: center; margin-bottom: 10px;',
    }, [
      el('span', { class: 'mono', style: 'color: var(--muted); text-transform: uppercase;' }, [
        'Output snapshot (last 200 lines, read-only)',
      ]),
      el('button', {
        type: 'button',
        class: 'btn secondary btn-sm',
        onClick: () => loadOutput(id, snapshotBox),
      }, ['Refresh']),
    ]);

    fill(snapshotBox, header, pre);
  } catch (err) {
    if (err.code === 'NOT_RUNNING') {
      fill(snapshotBox, el('div', { style: 'color: var(--muted); font-size: 12px;' }, ['Session is not currently running.']));
    } else {
      fill(snapshotBox, el('div', { style: 'color: var(--danger); font-size: 12px;' }, [`Error: ${err.message}`]));
    }
  }
}
