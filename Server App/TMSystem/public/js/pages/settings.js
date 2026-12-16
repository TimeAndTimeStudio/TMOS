// TMSystem — Settings Page (Scheduled Shutdown & UTC+7 Asia/Bangkok Time Sync)

import { api } from '../api.js';
import { el, fill, toast, dialog } from '../ui.js';

function formatBangkokTime(iso) {
  if (!iso) return '--';
  const d = new Date(iso);
  if (isNaN(d.getTime())) return iso;
  try {
    return new Intl.DateTimeFormat('en-GB', {
      timeZone: 'Asia/Bangkok',
      year: 'numeric',
      month: '2-digit',
      day: '2-digit',
      hour: '2-digit',
      minute: '2-digit',
      second: '2-digit',
      hour12: false,
    }).format(d) + ' (UTC+7)';
  } catch {
    return d.toLocaleString();
  }
}

function formatRemaining(sec) {
  if (!sec || sec <= 0) return 'Less than 1 min';
  const h = Math.floor(sec / 3600);
  const m = Math.floor((sec % 3600) / 60);
  const s = sec % 60;
  if (h > 0) return `${h}h ${m}m`;
  if (m > 0) return `${m}m ${s}s`;
  return `${s}s`;
}

export async function renderSettingsPage(container) {
  const timeInfoEl = el('div', { class: 'stack', style: 'gap: 6px;' }, [
    el('p', { class: 'hint' }, ['Loading time status...']),
  ]);
  const shutdownStatusEl = el('div', { class: 'stack', style: 'gap: 8px;' }, [
    el('p', { class: 'hint' }, ['Checking scheduled shutdown...']),
  ]);

  const minutesInput = el('input', {
    class: 'input mono',
    type: 'number',
    min: '1',
    max: '10080',
    placeholder: 'Minutes (e.g. 30)',
    'aria-label': 'Shutdown after minutes',
  });
  const timeInput = el('input', {
    class: 'input mono',
    type: 'time',
    'aria-label': 'Shutdown at specific time (HH:MM)',
  });

  const syncBtn = el('button', {
    type: 'button',
    class: 'btn primary',
    onClick: async () => {
      syncBtn.disabled = true;
      try {
        const data = await api('POST', '/api/settings/time/sync', {});
        renderStatus(data);
        toast('Time synced to Asia/Bangkok (UTC+7).', false);
      } catch (err) {
        toast(err.message || 'Failed to sync time.', true);
      } finally {
        syncBtn.disabled = false;
      }
    },
  }, ['Sync Time (UTC+7 Bangkok)']);

  async function doSchedule(payload, label) {
    const res = await dialog({
      title: 'Schedule Shutdown?',
      body: `The server will power off ${label}. You can cancel it anytime before it runs.`,
      confirmText: 'Schedule Shutdown',
      isDanger: true,
    });
    if (!res || !res.confirmed) return;
    try {
      const data = await api('POST', '/api/settings/shutdown', payload);
      renderStatus(data);
      toast(`Shutdown scheduled (${label}).`, false);
    } catch (err) {
      toast(err.message || 'Failed to schedule shutdown.', true);
    }
  }

  function renderStatus(data) {
    if (!data) return;

    const ntpText = data.ntpSynced === true
      ? 'Synchronized'
      : data.ntpEnabled === true
        ? 'Enabled (syncing)'
        : data.ntpEnabled === false
          ? 'Disabled'
          : 'Unknown';

    fill(
      timeInfoEl,
      el('div', { class: 'item' }, [
        el('div', { class: 'item-left' }, [
          el('span', { class: 'item-title' }, ['Server Time']),
        ]),
        el('div', { class: 'item-side' }, [
          el('span', { class: 'mono' }, [formatBangkokTime(data.nowIso)]),
        ]),
      ]),
      el('div', { class: 'item' }, [
        el('div', { class: 'item-left' }, [
          el('span', { class: 'item-title' }, ['Timezone']),
        ]),
        el('div', { class: 'item-side' }, [
          el('span', { class: 'badge muted' }, [data.timezone || 'UTC']),
        ]),
      ]),
      el('div', { class: 'item' }, [
        el('div', { class: 'item-left' }, [
          el('span', { class: 'item-title' }, ['NTP Sync']),
        ]),
        el('div', { class: 'item-side' }, [
          el('span', { class: 'badge muted' }, [ntpText]),
        ]),
      ]),
    );

    const sd = data.shutdown || { scheduled: false };
    if (sd.scheduled) {
      const cancelBtn = el('button', {
        type: 'button',
        class: 'btn danger',
        onClick: async () => {
          cancelBtn.disabled = true;
          try {
            const next = await api('DELETE', '/api/settings/shutdown');
            renderStatus(next);
            toast('Scheduled shutdown cancelled.', false);
          } catch (err) {
            cancelBtn.disabled = false;
            toast(err.message || 'Failed to cancel shutdown.', true);
          }
        },
      }, ['Cancel Shutdown']);

      fill(
        shutdownStatusEl,
        el('div', { class: 'item' }, [
          el('div', { class: 'item-left' }, [
            el('span', { class: 'item-title' }, [`Scheduled ${sd.mode || 'poweroff'}`]),
          ]),
          el('div', { class: 'item-mid' }, [
            el('span', { class: 'mono' }, [formatBangkokTime(sd.atIso)]),
            el('span', { class: 'badge danger' }, [formatRemaining(sd.remainingSeconds)]),
          ]),
          el('div', { class: 'item-side' }, [cancelBtn]),
        ]),
      );
    } else {
      fill(shutdownStatusEl, el('div', { class: 'notice' }, ['No shutdown is currently scheduled.']));
    }
  }

  const presetBar = el('div', { class: 'file-actions-bar', style: 'margin-bottom: 12px !important;' }, [
    el('button', { type: 'button', class: 'btn secondary', onClick: () => doSchedule({ minutes: 15 }, 'in 15 minutes') }, ['In 15 min']),
    el('button', { type: 'button', class: 'btn secondary', onClick: () => doSchedule({ minutes: 30 }, 'in 30 minutes') }, ['In 30 min']),
    el('button', { type: 'button', class: 'btn secondary', onClick: () => doSchedule({ minutes: 60 }, 'in 1 hour') }, ['In 1 hour']),
    el('button', { type: 'button', class: 'btn secondary', onClick: () => doSchedule({ minutes: 120 }, 'in 2 hours') }, ['In 2 hours']),
  ]);

  const customForm = el('form', {
    class: 'form-inline',
    onSubmit: async (ev) => {
      ev.preventDefault();
      const tVal = timeInput.value.trim();
      const mVal = minutesInput.value.trim();
      if (tVal) {
        await doSchedule({ time: tVal }, `at ${tVal}`);
        timeInput.value = '';
      } else if (mVal) {
        const mins = Number(mVal);
        if (!Number.isInteger(mins) || mins < 1 || mins > 10080) {
          toast('Enter minutes between 1 and 10080.', true);
          return;
        }
        await doSchedule({ minutes: mins }, `in ${mins} minutes`);
        minutesInput.value = '';
      } else {
        toast('Enter minutes or choose a specific time.', true);
      }
    },
  }, [
    el('div', { class: 'form-group', style: 'flex: 1 1 160px;' }, [
      el('label', { class: 'form-label' }, ['After minutes']),
      minutesInput,
    ]),
    el('div', { class: 'form-group', style: 'flex: 1 1 160px;' }, [
      el('label', { class: 'form-label' }, ['Or at time (24h)']),
      timeInput,
    ]),
    el('button', { type: 'submit', class: 'btn primary' }, ['Schedule Shutdown']),
  ]);

  const page = el('div', { class: 'page' }, [
    el('div', { class: 'page-head' }, [
      el('a', { href: '#', class: 'eyebrow', style: 'display: inline-block; margin-bottom: 4px;' }, ['< Back to Overview']),
      el('h1', { class: 'page-title' }, ['Settings']),
      el('p', { class: 'page-desc' }, ['Sync system clock to UTC+7 (Asia/Bangkok) and schedule automatic shutdown.']),
    ]),
    el('div', { class: 'stack lg' }, [
      el('section', { class: 'output-box stack' }, [
        el('div', { style: 'display: flex; justify-content: space-between; align-items: center; flex-wrap: wrap; gap: 12px;' }, [
          el('div', {}, [
            el('h2', {}, ['Time & Timezone']),
            el('p', { class: 'hint' }, ['Set timezone to Asia/Bangkok (UTC+7) and synchronize via NTP.']),
          ]),
          syncBtn,
        ]),
        timeInfoEl,
      ]),
      el('section', { class: 'output-box stack' }, [
        el('div', {}, [
          el('h2', {}, ['Scheduled Shutdown']),
          el('p', { class: 'hint' }, ['Schedule the server to power off after a delay or at a specific time.']),
        ]),
        shutdownStatusEl,
        presetBar,
        customForm,
      ]),
    ]),
  ]);

  fill(container, page);

  try {
    const data = await api('GET', '/api/settings/system');
    renderStatus(data);
  } catch (err) {
    toast(err.message || 'Failed to load settings.', true);
  }
}
