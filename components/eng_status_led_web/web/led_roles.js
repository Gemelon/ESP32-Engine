/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 *
 * LED list in the Status LED card of the settings page: role per LED,
 * add or remove LEDs. Changes are saved at once.
 */
Engine.onPage('led-roles', (root) => {
  'use strict';
  const { api, el, t, toast } = Engine;
  let state = null;
  let busy = false;

  function render() {
    const list = root.querySelector('.led-roles');
    list.replaceChildren(...state.roles.map((role, index) => {
      const select = el('select', { 'aria-label': t('LED {n}', { n: index + 1 }), disabled: busy },
        ...state.functions.map((f) => el('option', { value: f.id, text: t(f.title), selected: f.id === role })));
      select.addEventListener('change', () => {
        const roles = [...state.roles];
        roles[index] = select.value;
        save(state.roles.length, roles);
      });
      return el('label', { class: 'led-role' }, el('span', { text: t('LED {n}', { n: index + 1 }) }), select);
    }));
    root.querySelector('.led-add').disabled = busy || state.roles.length >= state.max;
    root.querySelector('.led-remove').disabled = busy || state.roles.length <= 1;
  }

  async function load() {
    try {
      state = await api('GET', '/api/led/roles');
      render();
    } catch (error) {
      if (error.status && error.status !== 401) toast(error.message, 'error');
    }
  }

  async function save(count, roles) {
    busy = true;
    render();
    try {
      state = await api('POST', '/api/led/roles', { count, roles });
      toast(t('Saved.'));
    } catch (error) {
      toast(error.message, 'error');
    } finally {
      busy = false;
      render();
    }
  }

  root.querySelector('.led-add').addEventListener('click', () => {
    save(state.roles.length + 1, [...state.roles, 'off']);
  });
  root.querySelector('.led-remove').addEventListener('click', () => {
    save(state.roles.length - 1, state.roles.slice(0, -1));
  });

  load();
});
