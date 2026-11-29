/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 *
 * Skin choice, shown in the Design card of the settings page.
 */
Engine.onPage('skin-settings', (root) => {
  'use strict';
  const { api, el, t, toast } = Engine;
  const select = root.querySelector('.skin-select');
  const note = root.querySelector('.skin-note');
  let data = null;

  function selected() {
    return data && data.skins.find((s) => s.name === select.value);
  }

  function updateNote() {
    const skin = selected();
    if (!skin) return;
    if (!skin.complete) note.textContent = t('This skin has no theme.css.');
    else if (!skin.compatible) note.textContent = t('This skin needs a newer firmware.');
    else if (skin.name === data.active) note.textContent = t('Active');
    else note.textContent = '';
    const usable = skin.complete && skin.compatible;
    root.querySelector('.skin-activate').disabled = !usable || skin.name === data.active;
    root.querySelector('.skin-preview').disabled = !usable;
  }

  async function load() {
    try {
      data = await api('GET', '/api/skins');
      select.replaceChildren(...data.skins.map((s) => el('option', {
        value: s.name,
        text: s.builtin ? t(s.title) : `${s.title} (${s.name})`,
      })));
      select.value = data.active;
      root.querySelector('.skin-help').hidden = !data.files;
      updateNote();
    } catch (error) {
      if (error.status && error.status !== 401) toast(error.message, 'error');
    }
  }

  select.addEventListener('change', updateNote);

  root.querySelector('.skin-preview').addEventListener('click', () => {
    /* Preview in a new tab; nothing is saved. */
    window.open(`/?skin=${encodeURIComponent(select.value)}#overview`, '_blank', 'noopener');
  });

  root.querySelector('.skin-activate').addEventListener('click', async () => {
    try {
      await api('POST', '/api/skins/active', { name: select.value });
      toast(t('Skin activated'));
      Engine.applySkin(null);
      await load();
    } catch (error) {
      if (error.status !== 401) toast(error.message, 'error');
    }
  });

  load();
});
