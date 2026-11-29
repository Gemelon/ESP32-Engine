/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 *
 * Default language, shown in the Language card of the settings page.
 */
Engine.onPage('language-settings', async (root) => {
  'use strict';
  const { api, el, t, toast } = Engine;
  const select = root.querySelector('.lang-default');

  async function load() {
    try {
      const data = await api('GET', '/api/i18n/languages');
      select.replaceChildren(...data.languages.map((l) =>
        el('option', { value: l.code, text: l.name === l.code ? l.code : `${l.name} (${l.code})` })));
      select.value = data.default;
      const files = data.languages.filter((l) => l.file).map((l) => l.code);
      const note = root.querySelector('.lang-files');
      note.textContent = files.length ? t('Language files: {list}', { list: files.join(', ') }) : '';
      note.hidden = !files.length;
    } catch (error) {
      if (error.status && error.status !== 401) toast(error.message, 'error');
    }
  }

  root.querySelector('.lang-save').addEventListener('click', async () => {
    try {
      await api('POST', '/api/i18n/default', { lang: select.value });
      toast(t('Saved.'));
    } catch (error) {
      if (error.status !== 401) toast(error.message, 'error');
    }
  });

  load();
});
