/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 *
 * Formatting, shown inside the Storage card of the settings page.
 */
Engine.onPage('storage-settings', (root) => {
  'use strict';
  const { api, el, t, toast } = Engine;
  const visible = () => !root.closest('[hidden]');
  let status = null;

  function formatBytes(bytes) {
    const units = ['B', 'KiB', 'MiB', 'GiB'];
    let value = bytes;
    let unit = 0;
    while (value >= 1024 && unit < units.length - 1) {
      value /= 1024;
      unit += 1;
    }
    return unit === 0 ? `${value} B` : `${value.toFixed(1)} ${units[unit]}`;
  }


  function describe(m) {
    if (m.formatting) return t('Formatting… This can take a while for large cards.');
    if (m.mounted && m.total != null) return t('{used} of {total} used', { used: formatBytes(m.used), total: formatBytes(m.total) });
    return t(m.message);
  }

  function render() {
    const media = status.media.filter((m) => m.configured);
    root.querySelector('.storage-media').replaceChildren(...media.map((m) => {
      const possible = !m.formatting && (m.mounted || m.needsFormat);
      return el('div', { class: 'storage-medium' },
        el('div', {}, el('span', { class: 'name', text: t(m.title) }), el('small', { text: describe(m) })),
        el('button', {
          type: 'button',
          class: 'btn btn-danger-outline btn-small',
          disabled: !possible,
          text: m.formatting ? t('Formatting…') : t(m.id === 'sd' ? 'Format SD card' : 'Format internal memory'),
          onclick: () => format(m),
        }));
    }));
  }

  async function load() {
    try {
      status = await api('GET', '/api/storage');
      render();
    } catch (error) {
      if (error.status && error.status !== 401) toast(error.message, 'error');
    }
  }

  async function format(m) {
    const question = m.id === 'sd'
      ? 'Format the SD card? All files on it are deleted.'
      : 'Format the internal memory? All files on it are deleted.';
    if (!confirm(t(question))) return;
    if (prompt(t('Type FORMAT to confirm.')) !== 'FORMAT') return;
    try {
      await api('POST', '/api/storage/format', { m: m.id, confirm: true });
      toast(t('Formatting started'));
      load();
    } catch (error) {
      if (error.status !== 401) toast(error.message, 'error');
    }
  }

  load();
  /* Card inserted or removed, formatting progress. */
  setInterval(() => { if (visible()) load(); }, 3000);
});
