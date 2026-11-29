/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 *
 * File manager page (Administration -> Files).
 */
Engine.onPage('files', (root) => {
  'use strict';
  const { api, el, t, toast } = Engine;
  const q = (selector) => root.querySelector(selector);
  const state = { status: null, medium: null, path: '', listedFor: null, busy: false };

  const join = (dir, name) => (dir ? `${dir}/${name}` : name);
  const visible = () => !root.closest('[hidden]');

  function formatBytes(bytes) {
    if (bytes == null) return '';
    const units = ['B', 'KiB', 'MiB', 'GiB'];
    let value = bytes;
    let unit = 0;
    while (value >= 1024 && unit < units.length - 1) {
      value /= 1024;
      unit += 1;
    }
    return unit === 0 ? `${value} B` : `${value.toFixed(1)} ${units[unit]}`;
  }

  function formatTime(seconds) {
    /* Files written before the clock was set carry 1980 (FAT) or 1970. */
    return seconds && seconds > 946684800 ? new Date(seconds * 1000).toLocaleString() : '';
  }


  function current() {
    return state.status && state.status.media.find((m) => m.id === state.medium);
  }

  /* ---- status and media selection ---------------------------------- */

  function renderStatus() {
    const media = state.status.media.filter((m) => m.configured);
    if (!media.some((m) => m.id === state.medium)) {
      const ready = media.find((m) => m.mounted) || media[0];
      state.medium = ready ? ready.id : null;
      state.path = '';
    }
    q('.files-media').replaceChildren(...media.map((m) => el('button', {
      type: 'button',
      'aria-pressed': String(m.id === state.medium),
      text: t(m.title),
      onclick: () => {
        if (state.medium === m.id) return;
        state.medium = m.id;
        state.path = '';
        state.listedFor = null;
        renderStatus();
      },
    })));

    const m = current();
    const banner = q('.files-state');
    const browser = q('.files-browser');
    if (!m) {
      banner.textContent = t('No storage is available. Check the partition table and the SD card settings.');
      banner.hidden = false;
      browser.hidden = true;
      q('.files-usage').textContent = '';
      return;
    }
    q('.files-usage').textContent = m.mounted && m.total != null
      ? t('{used} of {total} used', { used: formatBytes(m.used), total: formatBytes(m.total) })
      : '';
    if (m.formatting) {
      banner.replaceChildren(t('Formatting… This can take a while for large cards.'));
    } else if (!m.mounted && m.needsFormat && state.status.formatAllowed) {
      banner.replaceChildren(el('span', {}, `${t(m.message)} ${t('You can format it under')} `,
        el('a', { href: '#settings', text: t('Settings → Storage') }), ` (${t('Show advanced settings')}).`));
    } else {
      banner.replaceChildren(m.mounted ? '' : t(m.message));
    }
    banner.hidden = m.mounted && !m.formatting;
    browser.hidden = !m.mounted || m.formatting;

    const key = `${m.id}:${m.mounted}`;
    if (m.mounted && !m.formatting && state.listedFor !== key) {
      state.listedFor = key;
      list();
    } else if (!m.mounted) {
      state.listedFor = key;
    }
  }

  async function loadStatus() {
    try {
      state.status = await api('GET', '/api/storage');
      renderStatus();
    } catch (error) {
      if (error.status && error.status !== 401) toast(error.message, 'error');
    }
  }

  /* ---- listing -------------------------------------------------------------- */

  function renderCrumbs() {
    const parts = state.path ? state.path.split('/') : [];
    const crumbs = [el('button', {
      type: 'button', text: t(current().title), disabled: parts.length === 0,
      onclick: () => open(''),
    })];
    parts.forEach((part, index) => {
      const target = parts.slice(0, index + 1).join('/');
      crumbs.push(el('span', { class: 'muted', text: '/' }));
      crumbs.push(el('button', {
        type: 'button', text: part, disabled: index === parts.length - 1,
        onclick: () => open(target),
      }));
    });
    q('.files-crumbs').replaceChildren(...crumbs);
  }

  function row(entry) {
    const path = join(state.path, entry.name);
    const name = entry.dir
      ? el('button', { type: 'button', class: 'link', onclick: () => open(path) },
        el('span', { class: 'icon', 'aria-hidden': 'true', text: '▸' }), entry.name)
      : el('a', {
        href: `/api/storage/download?m=${encodeURIComponent(state.medium)}&path=${encodeURIComponent(path)}`,
        download: entry.name,
      }, el('span', { class: 'icon', 'aria-hidden': 'true', text: '·' }), entry.name);
    return el('tr', {},
      el('td', {}, name),
      el('td', { class: 'num', text: entry.dir ? '' : formatBytes(entry.size) }),
      el('td', { class: 'when', text: formatTime(entry.mtime) }),
      el('td', { class: 'ops' },
        el('button', { type: 'button', text: t('Rename'), onclick: () => rename(entry) }),
        el('button', { type: 'button', class: 'danger', text: t('Delete'), onclick: () => remove(entry) })));
  }

  async function list() {
    renderCrumbs();
    try {
      const data = await api('GET',
        `/api/storage/list?m=${encodeURIComponent(state.medium)}&path=${encodeURIComponent(state.path)}`);
      q('.files-table tbody').replaceChildren(...data.entries.map(row));
      q('.files-empty').hidden = data.entries.length > 0;
      q('.files-table').hidden = data.entries.length === 0;
      if (data.truncated) toast(t('Only the first 500 entries are shown.'));
    } catch (error) {
      if (error.status === 404 && state.path) {
        open('');
      } else if (error.status && error.status !== 401) {
        toast(error.message, 'error');
      }
    }
  }

  function open(path) {
    state.path = path;
    list();
  }

  /* ---- actions ---------------------------------------------------------------- */

  async function run(action, success) {
    try {
      await action();
      if (success) toast(success);
    } catch (error) {
      if (error.status !== 401) toast(error.message, 'error');
    }
    await list();
    loadStatus();
  }

  function askName(message, value) {
    const name = prompt(message, value || '');
    if (name === null) return null;
    const trimmed = name.trim();
    if (!trimmed || trimmed.includes('/') || trimmed === '.' || trimmed === '..') {
      toast(t('Enter a name without "/".'), 'error');
      return null;
    }
    return trimmed;
  }

  function mkdir() {
    const name = askName(t('Name of the new folder:'));
    if (name) run(() => api('POST', '/api/storage/mkdir', { m: state.medium, path: join(state.path, name) }), t('Folder created'));
  }

  function rename(entry) {
    const name = askName(t('New name:'), entry.name);
    if (!name || name === entry.name) return;
    run(() => api('POST', '/api/storage/rename', {
      m: state.medium, from: join(state.path, entry.name), to: join(state.path, name),
    }), t('Renamed'));
  }

  function remove(entry) {
    const question = entry.dir
      ? t('Delete the folder "{name}"? Only empty folders can be deleted.', { name: entry.name })
      : t('Delete "{name}"?', { name: entry.name });
    if (!confirm(question)) return;
    run(() => api('POST', '/api/storage/delete', { m: state.medium, path: join(state.path, entry.name) }), t('Deleted'));
  }

  function sendFile(file, overwrite) {
    return new Promise((resolve, reject) => {
      const params = new URLSearchParams({ m: state.medium, path: state.path, name: file.name });
      if (overwrite) params.set('overwrite', '1');
      const xhr = new XMLHttpRequest();
      xhr.open('POST', `/api/storage/upload?${params}`);
      xhr.setRequestHeader('X-Requested-With', 'eng-web');
      xhr.upload.onprogress = (event) => {
        if (event.lengthComputable) {
          q('.files-progress').textContent =
            t('Uploading {name}: {percent} %', { name: file.name, percent: Math.round((event.loaded / event.total) * 100) });
        }
      };
      xhr.onload = () => {
        if (xhr.status >= 200 && xhr.status < 300) {
          resolve();
          return;
        }
        let message = 'Upload failed.';
        try { message = JSON.parse(xhr.responseText).error || message; } catch (_) { /* keep default */ }
        const error = new Error(t(message));
        error.status = xhr.status;
        reject(error);
      };
      xhr.onerror = () => reject(new Error(t('Upload failed.')));
      xhr.send(file);
    });
  }

  async function upload(files) {
    if (!files.length || state.busy) return;
    state.busy = true;
    const progress = q('.files-progress');
    progress.hidden = false;
    let done = 0;
    for (const file of files) {
      try {
        try {
          await Engine.whileBusy(sendFile(file, false));
        } catch (error) {
          if (error.status !== 409 || !confirm(t('"{name}" already exists. Replace it?', { name: file.name }))) throw error;
          await Engine.whileBusy(sendFile(file, true));
        }
        done += 1;
      } catch (error) {
        toast(`${file.name}: ${error.message}`, 'error');
      }
    }
    progress.hidden = true;
    state.busy = false;
    if (done) toast(done === 1 ? t('File uploaded') : t('{count} files uploaded', { count: done }));
    await list();
    loadStatus();
  }

  q('[data-action="refresh"]').addEventListener('click', () => { list(); loadStatus(); });
  q('[data-action="mkdir"]').addEventListener('click', mkdir);
  const input = q('.files-upload input');
  input.addEventListener('change', () => {
    const files = [...input.files];
    input.value = '';
    upload(files);
  });

  loadStatus();
  /* Card inserted or removed, formatting progress. */
  setInterval(() => { if (visible() && !state.busy) loadStatus(); }, 3000);
  new MutationObserver(() => { if (visible()) loadStatus(); })
    .observe(root.closest('section') || root, { attributes: true, attributeFilter: ['hidden'] });
});
