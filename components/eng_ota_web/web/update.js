/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 *
 * Administration -> Update: installed firmware, online update, install from file.
 */
Engine.onPage('update', (root) => {
  'use strict';
  const { api, el, t, toast } = Engine;
  const q = (selector) => root.querySelector(selector);
  let data = null;
  let timer = null;
  let uploading = false;
  let restarting = false;
  const BUSY = ['checking', 'downloading', 'receiving', 'restarting'];

  function kib(bytes) {
    return `${Math.round(bytes / 1024)} KiB`;
  }

  function age(seconds) {
    if (seconds < 90) return t('just now');
    if (seconds < 5400) return t('{n} minutes ago', { n: Math.round(seconds / 60) });
    if (seconds < 129600) return t('{n} hours ago', { n: Math.round(seconds / 3600) });
    return t('{n} days ago', { n: Math.round(seconds / 86400) });
  }

  function showBusy(title, done, total) {
    q('.ota-busy').hidden = false;
    q('.ota-busy-title').textContent = title;
    const bar = q('.ota-bar');
    if (total > 0) {
      const percent = Math.min(100, Math.round((done / total) * 100));
      bar.value = percent;
      q('.ota-percent').textContent = `${percent} % (${kib(done)} / ${kib(total)})`;
    } else {
      bar.removeAttribute('value');
      q('.ota-percent').textContent = '';
    }
  }

  function showMessage(text, error) {
    const box = q('.ota-message');
    box.hidden = !text;
    box.textContent = text ? t(text) : '';
    box.classList.toggle('error', !!error);
  }

  function render() {
    const d = data;
    q('.ota-facts').replaceChildren(...[
      ['Version', d.version],
      ['Project', d.project],
      ['Built', d.built],
      ['App slot', d.slot],
      ['Largest firmware', kib(d.slotSize)],
      ['Rollback protection', d.rollback ? t('on') : t('off')],
      ['Update generation', String(d.generation || 1)],
    ].flatMap(([label, value]) => [el('dt', { text: t(label) }), el('dd', { text: value })]));

    const banner = q('.ota-banner');
    if (d.rejected) {
      banner.textContent = t('Version {version} did not start correctly and was replaced by the previous firmware.', { version: d.rejected });
    } else if (d.pendingVerify) {
      banner.textContent = t('New firmware: it is confirmed as soon as the device runs stably.');
    } else if (!d.rollback) {
      banner.textContent = t('Rollback protection is off: a faulty firmware cannot be replaced automatically.');
    }
    banner.hidden = !(d.rejected || d.pendingVerify || !d.rollback);

    const busy = BUSY.includes(d.phase);
    q('.ota-unconfigured').hidden = d.configured;
    q('.ota-online').hidden = !d.configured;
    q('.ota-check').disabled = !d.configured || busy || uploading;
    let last = t('Not checked yet.');
    if (d.lastCheck >= 0) last = t('Last check: {when}', { when: age(d.lastCheck) });
    if (d.lastCheck >= 0 && d.phase === 'idle' && !d.available && d.message) last += ` – ${t(d.message)}`;
    if (d.phase === 'checking') last = t('Checking…');
    q('.ota-last').textContent = last;

    q('.ota-latest').hidden = !d.available;
    q('.ota-install-row').hidden = !d.available;
    q('.ota-install').disabled = busy || uploading;
    if (d.available) {
      q('.ota-latest-title').textContent = t('Version {version} is available ({size}).', { version: d.latest, size: kib(d.size) });
      q('.ota-notes').textContent = d.notes;
    }

    /* A later generation: only announced, installed completely over USB. */
    q('.ota-usb').hidden = !d.usbOnly;
    if (d.usbOnly) {
      q('.ota-usb-title').textContent = t('Version {version} is available for a complete installation over USB.', { version: d.usbVersion });
      const notes = d.available ? '' : d.notes;
      q('.ota-usb-notes').hidden = !notes;
      q('.ota-usb-notes').textContent = notes;
      const link = /^https:\/\//.test(d.installUrl || '') ? d.installUrl : '';
      q('.ota-usb-row').hidden = !link;
      if (link) q('.ota-usb-link').href = link;
      else q('.ota-usb-link').removeAttribute('href');
    }

    q('.ota-upload-card').hidden = !d.upload;
    q('.ota-upload').disabled = busy || uploading || !q('.ota-file-input').files.length;

    if (d.phase === 'downloading') showBusy(t('Downloading update…'), d.done, d.total);
    else if (d.phase === 'restarting') {
      showBusy(t('Restarting…'), 0, 0);
      q('.ota-bar').value = 100;
    }
    else if (!uploading) q('.ota-busy').hidden = true;

    if (!uploading) {
      /* Check results are shown in the online card; the box is for errors. */
      showMessage(d.phase === 'failed' ? d.message : '', true);
    }
    if (d.phase === 'restarting' && !restarting) {
      restarting = true;
      stopTimer();
      Engine.waitForDevice();
    }
  }

  async function load() {
    try {
      data = await api('GET', '/api/ota');
      render();
      const busy = data.phase === 'checking' || data.phase === 'downloading';
      if (busy || uploading) startTimer(1000);
      else startTimer(10000);
    } catch (error) {
      if (error.status && error.status !== 401) toast(error.message, 'error');
    }
  }

  function startTimer(ms) {
    stopTimer();
    if (!restarting) timer = setTimeout(() => { if (root.offsetParent !== null) load(); else startTimer(ms); }, ms);
  }

  function stopTimer() {
    if (timer) clearTimeout(timer);
    timer = null;
  }

  q('.ota-check').addEventListener('click', async () => {
    try {
      await api('POST', '/api/ota/check');
      await load();
    } catch (error) {
      if (error.status !== 401) toast(error.message, 'error');
    }
  });

  q('.ota-install').addEventListener('click', async () => {
    if (!data || !data.available) return;
    if (!confirm(t('Install version {version} and restart the device?', { version: data.latest }))) return;
    try {
      await api('POST', '/api/ota/install', { version: data.latest });
      await load();
    } catch (error) {
      if (error.status !== 401) toast(error.message, 'error');
    }
  });

  q('.ota-file-input').addEventListener('change', () => {
    if (data) render();
  });

  function sendFile(file) {
    return new Promise((resolve, reject) => {
      const xhr = new XMLHttpRequest();
      xhr.open('POST', '/api/ota/upload');
      xhr.setRequestHeader('X-Requested-With', 'eng-web');
      xhr.setRequestHeader('Content-Type', 'application/octet-stream');
      xhr.upload.onprogress = (event) => {
        if (event.lengthComputable) showBusy(t('Installing {name}…', { name: file.name }), event.loaded, event.total);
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

  q('.ota-upload').addEventListener('click', async () => {
    const file = q('.ota-file-input').files[0];
    if (!file) return;
    if (data && file.size > data.slotSize) {
      showMessage('The firmware is too large for the update slot.', true);
      return;
    }
    if (!confirm(t('Install "{name}" and restart the device?', { name: file.name }))) return;
    uploading = true;
    showMessage('', false);
    stopTimer();
    render();
    showBusy(t('Installing {name}…', { name: file.name }), 0, file.size);
    try {
      await Engine.whileBusy(sendFile(file));
      uploading = false;
      q('.ota-file-input').value = '';
      await load();
    } catch (error) {
      uploading = false;
      q('.ota-busy').hidden = true;
      if (error.status === 401) return;
      showMessage(error.message, true);
      await load();
    }
  });

  load();
});
