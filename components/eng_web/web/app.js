/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 *
 * ESP32 Engine base web interface. Data from the device is always inserted
 * as text, never as HTML.
 */
(() => {
  'use strict';

  const $ = (id) => document.getElementById(id);
  const ADMIN = 'admin';
  const BUILTIN_PAGES = [
    { id: 'overview', title: 'Overview', order: 0, section: ADMIN, builtin: true },
    { id: 'settings', title: 'Settings', order: 100, section: ADMIN, builtin: true },
    { id: 'system', title: 'System', order: 200, section: ADMIN, builtin: true },
  ];
  const state = {
    session: null,
    hardware: { mode: 'fixed', active: true },
    navStyle: 'tabs',
    sections: [],
    nav: [],
    lastPage: {},
    currentSection: null,
    pages: [],
    pageHandlers: {},
    pageRoots: {},
    pageLoaded: {},
    current: null,
    statusTimer: null,
    settings: null,
  };

  /* ---- languages ------------------------------------------------------ */
  /*
   * Translations map the English text to the target language. Missing
   * entries stay English. Everything shown goes through t(), including text
   * from the device (titles, labels, messages).
   */
  const i18n = { lang: 'en', catalog: {}, languages: [], available: false };

  function t(text, vars) {
    if (text === undefined || text === null) return '';
    const source = String(text);
    let out = Object.prototype.hasOwnProperty.call(i18n.catalog, source) ? i18n.catalog[source] : source;
    if (typeof out !== 'string') out = source;
    if (vars) out = out.replace(/\{(\w+)\}/g, (match, key) => (key in vars ? String(vars[key]) : match));
    return out;
  }

  /* Translates static text marked with data-t / data-t-placeholder. */
  function translateTree(rootNode) {
    for (const node of rootNode.querySelectorAll('[data-t]')) {
      if (node.dataset.tSrc === undefined) node.dataset.tSrc = node.textContent.trim();
      node.textContent = t(node.dataset.tSrc);
    }
    for (const node of rootNode.querySelectorAll('[data-t-placeholder]')) {
      node.placeholder = t(node.dataset.tPlaceholder);
    }
  }

  function storedLanguage() {
    try {
      return localStorage.getItem('eng.lang') || '';
    } catch (_) {
      return '';
    }
  }

  function storeLanguage(code) {
    try {
      localStorage.setItem('eng.lang', code);
    } catch (_) { /* private mode: the choice lasts for this page only */ }
  }

  async function initLanguage() {
    let info;
    try {
      const response = await fetch('/api/i18n/languages', { credentials: 'same-origin', cache: 'no-store' });
      if (!response.ok) return; /* no language module in this firmware */
      info = await response.json();
    } catch (_) {
      return;
    }
    i18n.available = true;
    i18n.languages = info.languages || [];
    const wanted = storedLanguage();
    const known = (code) => i18n.languages.some((l) => l.code === code);
    i18n.lang = known(wanted) ? wanted : (info.default || 'en');
    try {
      const response = await fetch(`/api/i18n/catalog?lang=${encodeURIComponent(i18n.lang)}`,
        { credentials: 'same-origin', cache: 'no-store' });
      const data = await response.json();
      i18n.catalog = Object.assign({}, ...(data.parts || []));
    } catch (_) {
      i18n.catalog = {};
    }
    document.documentElement.lang = i18n.lang.split('-')[0];
    const picker = $('lang-picker');
    picker.replaceChildren(...i18n.languages.map((l) =>
      el('option', { value: l.code, text: l.name === l.code ? l.code : l.name })));
    picker.value = i18n.lang;
    picker.hidden = i18n.languages.length < 2;
    picker.addEventListener('change', () => {
      storeLanguage(picker.value);
      location.reload();
    });
    translateTree(document);
  }

  /* ---- skin ------------------------------------------------------------- */

  /* null: the device's active skin. A name: preview that skin in this tab
   * (from /?skin=NAME). "default" previews the base design. */
  function applySkin(name) {
    const link = $('skin-css');
    if (!link) return;
    if (name === 'default') link.href = 'data:text/css,';
    else if (name) link.href = `/skins/${encodeURIComponent(name)}/theme.css`;
    else link.href = `/skin.css?v=${Date.now()}`;
  }

  const previewSkin = new URLSearchParams(location.search).get('skin');
  if (previewSkin && /^[a-z0-9_-]{1,24}$/.test(previewSkin)) applySkin(previewSkin);

  /* ---- helpers ---------------------------------------------------------- */

  function el(tag, attrs, ...children) {
    const node = document.createElement(tag);
    for (const [key, value] of Object.entries(attrs || {})) {
      if (value === undefined || value === null || value === false) continue;
      if (key === 'class') node.className = value;
      else if (key === 'text') node.textContent = value;
      else if (key.startsWith('on')) node.addEventListener(key.slice(2), value);
      else if (value === true) node.setAttribute(key, '');
      else node.setAttribute(key, String(value));
    }
    for (const child of children.flat(Infinity)) {
      if (child === undefined || child === null || child === false) continue;
      node.append(child instanceof Node ? child : document.createTextNode(String(child)));
    }
    return node;
  }

  async function api(method, url, body) {
    const options = {
      method,
      credentials: 'same-origin',
      headers: { 'X-Requested-With': 'eng-web' },
    };
    if (body !== undefined) {
      options.headers['Content-Type'] = 'application/json';
      options.body = JSON.stringify(body);
    }
    let response;
    try {
      response = await fetch(url, options);
    } catch (_) {
      setConnected(false);
      const error = new Error(t('Device not reachable.'));
      error.status = 0; /* shown by the footer, not as a toast */
      throw error;
    }
    setConnected(true);
    let data = null;
    try {
      data = await response.json();
    } catch (_) {
      data = null;
    }
    if (response.status === 401 && url !== '/api/login') {
      showLogin();
    }
    if (!response.ok) {
      const error = new Error(t((data && data.error) || response.statusText || 'Request failed'));
      error.status = response.status;
      error.data = data;
      throw error;
    }
    return data;
  }

  let toastTimer = null;
  function toast(message, kind) {
    const node = $('toast');
    node.textContent = message;
    node.className = 'toast' + (kind === 'error' ? ' error' : '');
    node.hidden = false;
    clearTimeout(toastTimer);
    toastTimer = setTimeout(() => { node.hidden = true; }, 3500);
  }

  function formatUptime(seconds) {
    const d = Math.floor(seconds / 86400);
    const h = Math.floor((seconds % 86400) / 3600);
    const m = Math.floor((seconds % 3600) / 60);
    const s = Math.floor(seconds % 60);
    if (d) return t('{d} d {h} h {m} min', { d, h, m });
    if (h) return t('{h} h {m} min', { h, m });
    if (m) return t('{m} min {s} s', { m, s });
    return t('{s} s', { s });
  }

  function formatBytes(bytes) {
    return bytes >= 1024 ? `${(bytes / 1024).toFixed(1)} KiB` : `${bytes} B`;
  }

  function facts(pairs) {
    return pairs.flatMap(([label, value]) => [el('dt', { text: t(label) }), el('dd', { text: t(value) })]);
  }

  /* ---- login ------------------------------------------------------------ */

  function showLogin() {
    stopStatusTimer();
    for (const view of document.querySelectorAll('.view')) view.hidden = true;
    $('tabs').hidden = true;
    $('subnav').hidden = true;
    closeMenu();
    $('logout').hidden = true;
    $('view-login').hidden = false;
    $('footer-version').textContent = '';
    $('login-password').value = '';
    $('login-password').focus();
  }

  $('login-form').addEventListener('submit', async (event) => {
    event.preventDefault();
    const button = event.submitter;
    if (button) button.disabled = true;
    $('login-message').textContent = '';
    try {
      await api('POST', '/api/login', { password: $('login-password').value });
      await boot();
    } catch (error) {
      $('login-message').textContent = error.message;
    } finally {
      if (button) button.disabled = false;
    }
  });

  $('logout').addEventListener('click', async () => {
    try {
      await api('POST', '/api/logout');
    } catch (_) { /* session is gone either way */ }
    showLogin();
  });

  /* ---- navigation ------------------------------------------------------ */
  /*
   * Two levels: sections ("menus") and their pages. The same data is shown
   * either as sections with tabs (navStyle "tabs") or as sections with
   * drop-down menus (navStyle "menus"), chosen in sdkconfig.
   */

  function viewFor(id) {
    return $('view-' + id) || $('ext-view-' + id);
  }

  function byOrder(a, b) {
    return a.order - b.order || a.title.localeCompare(b.title);
  }

  function buildNav() {
    const sections = state.sections.map((section) => ({ ...section, pages: [] }));
    const byId = Object.fromEntries(sections.map((section) => [section.id, section]));
    const builtin = state.hardware.mode === 'maker'
      ? [...BUILTIN_PAGES, { id: 'hardware', title: 'Hardware', order: 150, section: ADMIN, builtin: true }]
      : BUILTIN_PAGES;
    const pages = [...builtin, ...state.pages.filter((page) => page.placement === 'tab')];
    for (const page of pages) {
      const section = byId[page.section] || byId[ADMIN];
      if (section) section.pages.push(page);
    }
    state.nav = sections.filter((section) => section.pages.length).sort(byOrder);
    for (const section of state.nav) section.pages.sort(byOrder);
    document.body.dataset.nav = state.navStyle;

    const nav = $('tabs');
    nav.replaceChildren(...state.nav.map((section) => {
      const menu = state.navStyle === 'menus' && section.pages.length > 1;
      const button = el('button', {
        type: 'button',
        'data-section': section.id,
        'aria-haspopup': menu ? 'menu' : null,
        'aria-expanded': menu ? 'false' : null,
      }, t(section.title), menu ? el('span', { class: 'caret', 'aria-hidden': 'true' }) : null);
      button.addEventListener('click', (event) => {
        if (menu) {
          event.stopPropagation();
          toggleMenu(section, button);
        } else {
          selectPage(state.lastPage[section.id] || section.pages[0].id);
        }
      });
      return button;
    }));
    nav.hidden = false;
  }

  function findPage(id) {
    for (const section of state.nav) {
      const page = section.pages.find((p) => p.id === id);
      if (page) return { section, page };
    }
    return null;
  }

  function renderSubnav(section) {
    const subnav = $('subnav');
    if (state.navStyle !== 'tabs' || section.pages.length < 2) {
      subnav.hidden = true;
      return;
    }
    subnav.replaceChildren(...section.pages.map((page) => {
      const button = el('button', { type: 'button', 'data-page': page.id, text: t(page.title),
        onclick: () => selectPage(page.id) });
      if (page.id === state.current) button.setAttribute('aria-current', 'page');
      return button;
    }));
    subnav.hidden = false;
  }

  /* ---- drop-down menus (navStyle "menus") ---- */

  let openSection = null;

  function closeMenu() {
    const pop = $('menu-pop');
    pop.hidden = true;
    openSection = null;
    for (const button of $('tabs').children) {
      if (button.hasAttribute('aria-expanded')) button.setAttribute('aria-expanded', 'false');
    }
  }

  function toggleMenu(section, button) {
    if (openSection === section.id) {
      closeMenu();
      return;
    }
    closeMenu();
    const pop = $('menu-pop');
    pop.replaceChildren(...section.pages.map((page) => {
      const item = el('button', { type: 'button', role: 'menuitem', text: t(page.title),
        onclick: () => { closeMenu(); selectPage(page.id); } });
      if (page.id === state.current) item.setAttribute('aria-current', 'page');
      return item;
    }));
    pop.hidden = false;
    const rect = button.getBoundingClientRect();
    const width = pop.offsetWidth;
    const left = Math.max(8, Math.min(rect.left, document.documentElement.clientWidth - width - 8));
    pop.style.left = `${left + window.scrollX}px`;
    pop.style.top = `${rect.bottom + window.scrollY}px`;
    button.setAttribute('aria-expanded', 'true');
    openSection = section.id;
    const first = pop.querySelector('button');
    if (first) first.focus({ preventScroll: true });
  }

  document.addEventListener('click', (event) => {
    if (openSection && !$('menu-pop').contains(event.target)) closeMenu();
  });
  document.addEventListener('keydown', (event) => {
    if (event.key === 'Escape' && openSection) closeMenu();
  });
  window.addEventListener('resize', closeMenu);

  /* ---- page selection ---- */

  function selectPage(id) {
    let found = findPage(id);
    if (!found) {
      const first = state.nav[0];
      if (!first) return;
      found = { section: first, page: first.pages[0] };
    }
    const { section, page } = found;
    id = page.id;
    state.current = id;
    state.currentSection = section.id;
    state.lastPage[section.id] = id;

    for (const view of document.querySelectorAll('.view')) view.hidden = true;
    const view = viewFor(id);
    if (view) view.hidden = false;
    for (const button of $('tabs').children) {
      if (button.dataset.section === section.id) button.setAttribute('aria-current', 'page');
      else button.removeAttribute('aria-current');
    }
    renderSubnav(section);
    if (location.hash !== '#' + id) history.replaceState(null, '', '#' + id);

    stopStatusTimer();
    if (id === 'system') loadTimeSource();
    if (id === 'hardware') loadHardware();
    if (id === 'overview') {
      loadStatus();
      state.statusTimer = setInterval(loadStatus, 5000);
    } else if (id === 'settings') {
      loadSettings();
      for (const p of state.pages) {
        if (p.placement === 'settings') loadPage(p);
      }
    } else if (!page.builtin) {
      loadPage(page);
    }
  }

  function stopStatusTimer() {
    if (state.statusTimer) clearInterval(state.statusTimer);
    state.statusTimer = null;
  }

  /* ---- overview --------------------------------------------------------- */

  async function loadStatus() {
    let data;
    try {
      data = await api('GET', '/api/status');
    } catch (error) {
      if (error.status && error.status !== 401) toast(error.message, 'error');
      return;
    }
    const d = data.device;
    $('device-name').textContent = d.name;
    document.title = d.name;
    $('device-info').replaceChildren(...facts([
      ['Project', d.project],
      ['Firmware', d.version],
      ['ESP32 Engine', d.engineGit && d.engineGit !== 'v' + d.engine ? `${d.engine} (${d.engineGit})` : d.engine],
      ['ESP-IDF', d.idf],
      ['Chip', t('{chip} (rev. {rev})', { chip: d.chip, rev: d.revision })],
      ['Device ID', d.id],
      ['Uptime', formatUptime(d.uptime)],
      ['Free memory', t('{free} (lowest {min})', { free: formatBytes(d.heapFree), min: formatBytes(d.heapMin) })],
    ]));
    $('module-cards').replaceChildren(...data.modules.map((m) => {
      const items = m.items.map((item) => [item.label, item.value]);
      if (m.error) items.push(['Error', m.error]);
      return el('div', { class: 'card' },
        el('div', { class: 'card-head' },
          el('h2', { text: t(m.title) }),
          el('span', { class: `badge badge-${m.state}`, text: t(m.state) })),
        items.length ? el('dl', { class: 'facts' }, facts(items)) : null);
    }));
  }

  /* ---- settings ------------------------------------------------------- */

  function settingInput(group, setting) {
    const id = `set-${group.module}-${setting.key}`;
    const disabled = setting.readOnly === true;
    let input;
    if (setting.type === 'bool') {
      input = el('input', { id, type: 'checkbox', disabled });
      input.checked = setting.value === true;
    } else if (setting.type === 'int') {
      input = el('input', { id, type: 'number', min: setting.min, max: setting.max, step: 1, disabled });
      input.value = String(setting.value);
    } else if (setting.type === 'enum') {
      input = el('select', { id, disabled },
        setting.options.map((option) => el('option', { value: option, text: t(option) })));
      input.value = setting.value;
    } else if (setting.secret) {
      input = el('input', {
        id, type: 'password', autocomplete: 'new-password', disabled,
        maxlength: setting.maxLength,
        placeholder: setting.isSet ? t('Unchanged') : t('Not set'),
      });
    } else {
      input = el('input', { id, type: 'text', maxlength: setting.maxLength, disabled });
      input.value = setting.value;
    }
    input.dataset.module = group.module;
    input.dataset.key = setting.key;
    return input;
  }

  function settingField(group, setting) {
    const input = settingInput(group, setting);
    const notes = [];
    if (setting.help) notes.push(t(setting.help));
    if (setting.reboot) notes.push(t('Takes effect after a restart.'));
    const help = notes.length ? el('small', { text: notes.join(' ') }) : null;
    const error = el('small', { class: 'error', hidden: true });
    const label = el('span', { text: t(setting.label) });
    const field = setting.type === 'bool'
      ? el('div', { class: 'field' }, el('label', { class: 'field-inline', for: input.id }, input, label), help, error)
      : el('label', { class: 'field', for: input.id }, label, input, help, error);
    field.dataset.advanced = setting.advanced ? '1' : '';
    return { field, input, error, setting };
  }

  function currentValue(entry) {
    const { input, setting } = entry;
    if (setting.type === 'bool') return input.checked;
    if (setting.type === 'int') return input.value === '' ? NaN : Number(input.value);
    return input.value;
  }

  function changedEntries(entries) {
    return entries.filter((entry) => {
      if (entry.setting.readOnly) return false;
      const value = currentValue(entry);
      if (entry.setting.secret) return value !== '';
      return value !== entry.setting.value;
    });
  }

  function settingsCard(group) {
    const entries = group.settings.map((setting) => settingField(group, setting));
    const save = el('button', { class: 'btn btn-primary', type: 'submit', text: t('Save') });
    const form = el('form', { class: 'card', 'data-module': group.module },
      el('h2', { text: t(group.title) }),
      entries.map((entry) => entry.field),
      el('div', { class: 'actions' }, save));
    form.addEventListener('submit', async (event) => {
      event.preventDefault();
      for (const entry of entries) {
        entry.field.classList.remove('field-error');
        entry.error.hidden = true;
      }
      const changed = changedEntries(entries);
      if (!changed.length) {
        toast(t('Nothing to save.'));
        return;
      }
      save.disabled = true;
      try {
        const result = await api('POST', '/api/settings', {
          changes: changed.map((entry) => ({
            module: group.module,
            key: entry.setting.key,
            value: currentValue(entry),
          })),
        });
        toast(t('Saved.'));
        if (result.reboot) $('reboot-banner').hidden = false;
        await loadSettings();
      } catch (error) {
        const problems = (error.data && error.data.errors) || [];
        for (const problem of problems) {
          const entry = entries.find((e) => e.setting.key === problem.key);
          if (entry) {
            entry.field.classList.add('field-error');
            entry.error.textContent = t(problem.message);
            entry.error.hidden = false;
          }
        }
        if (error.status !== 401) toast(problems.length ? t('Please check the marked fields.') : error.message, 'error');
      } finally {
        save.disabled = false;
      }
    });
    return form;
  }

  function applyAdvancedFilter() {
    const show = $('show-advanced').checked;
    for (const form of $('settings-groups').children) {
      let visible = 0;
      for (const field of form.querySelectorAll('.field')) {
        const hide = field.dataset.advanced === '1' && !show;
        field.hidden = hide;
        if (!hide) visible += 1;
      }
      for (const ext of form.querySelectorAll('[data-page-root]')) {
        const hide = ext.dataset.advanced === '1' && !show;
        ext.hidden = hide;
        if (!hide) visible += 1;
      }
      form.hidden = visible === 0;
    }
    for (const ext of $('settings-extensions').querySelectorAll('[data-page-root][data-advanced="1"]')) {
      ext.hidden = !show;
    }
  }

  async function loadSettings() {
    try {
      state.settings = await api('GET', '/api/settings');
    } catch (error) {
      if (error.status && error.status !== 401) toast(error.message, 'error');
      return;
    }
    $('settings-groups').replaceChildren(...state.settings.groups.map(settingsCard));
    placeSettingsExtensions();
    applyAdvancedFilter();
    const system = state.settings.groups.find((g) => g.module === 'system');
    const name = system && system.settings.find((s) => s.key === 'name');
    if (name) {
      $('device-name').textContent = name.value;
      document.title = name.value;
    }
  }

  $('show-advanced').addEventListener('change', applyAdvancedFilter);

  /* ---- system --------------------------------------------------------- */

  async function waitForDevice() {
    await new Promise((resolve) => setTimeout(resolve, 4000));
    for (let attempt = 0; attempt < 30; attempt += 1) {
      try {
        await api('GET', '/api/session');
        location.reload();
        return;
      } catch (_) {
        await new Promise((resolve) => setTimeout(resolve, 2000));
      }
    }
    toast(t('The device did not come back. Check its network connection.'), 'error');
  }

  async function restart() {
    if (!confirm(t('Restart the device now?'))) return;
    try {
      await api('POST', '/api/system/restart');
      toast(t('Restarting…'));
      waitForDevice();
    } catch (error) {
      toast(error.message, 'error');
    }
  }

  $('restart').addEventListener('click', restart);

  /* ---- hardware (maker mode) ---------------------------------------------- */

  let hardwareEntries = [];

  function pinName(module, label) {
    return t('{module}: {label}', { module: t(module), label: t(label) });
  }

  function problemText(p) {
    const pin = pinName(p.module, p.label);
    switch (p.kind) {
      case 'missing': return t('{pin} is required.', { pin });
      case 'invalid': return t('GPIO {gpio} ({pin}) does not exist on this chip.', { gpio: p.gpio, pin });
      case 'reserved': return t('GPIO {gpio} ({pin}) is reserved for flash, PSRAM, USB or the console.', { gpio: p.gpio, pin });
      default: return t('GPIO {gpio} is used twice: {pin} and {other}.', { gpio: p.gpio, pin, other: pinName(p.otherModule, p.otherLabel) });
    }
  }

  function showProblems(problems) {
    const list = $('hardware-problems');
    list.replaceChildren(...(problems || []).map((p) => el('li', { text: problemText(p) })));
    list.hidden = !list.children.length;
  }

  async function loadHardware() {
    let data;
    try {
      data = await api('GET', '/api/hardware');
    } catch (error) {
      if (error.status && error.status !== 401) toast(error.message, 'error');
      return;
    }
    hardwareEntries = [];
    $('hardware-groups').replaceChildren(...data.groups.map((group) => {
      const entries = group.settings.map((setting) => settingField(group, setting));
      for (const entry of entries) entry.group = group.module;
      hardwareEntries.push(...entries);
      return el('fieldset', { class: 'hardware-group' },
        el('legend', { text: t(group.title) }),
        el('div', { class: 'hardware-fields' }, entries.map((entry) => entry.field)));
    }));
    $('hardware-active').checked = data.active;
    /* Problems of an active configuration are shown at once; an inactive one
     * is still being edited. */
    showProblems(data.active ? data.problems : []);
  }

  $('hardware-form').addEventListener('submit', async (event) => {
    event.preventDefault();
    for (const entry of hardwareEntries) {
      entry.field.classList.remove('field-error');
      entry.error.hidden = true;
    }
    const active = $('hardware-active').checked;
    if (!confirm(t(active ? 'Save, activate the hardware and restart?' : 'Save and restart?'))) return;
    const save = $('hardware-save');
    save.disabled = true;
    try {
      await api('POST', '/api/hardware', {
        active,
        changes: changedEntries(hardwareEntries).map((entry) => ({
          module: entry.group, key: entry.setting.key, value: currentValue(entry),
        })),
      });
      toast(t('Restarting…'));
      waitForDevice();
    } catch (error) {
      const data = error.data || {};
      for (const problem of data.errors || []) {
        const entry = hardwareEntries.find((e) => e.group === problem.module && e.setting.key === problem.key);
        if (entry) {
          entry.field.classList.add('field-error');
          entry.error.textContent = t(problem.message);
          entry.error.hidden = false;
        }
      }
      showProblems(data.problems);
      if (data.problems && data.problems.length) {
        $('hardware-active').checked = false;
        toast(t('Saved, but not activated: please fix the GPIOs.'), 'error');
      } else if (error.status !== 401) {
        toast((data.errors || []).length ? t('Please check the marked fields.') : error.message, 'error');
      }
    } finally {
      save.disabled = false;
    }
  });
  $('identify').addEventListener('click', async () => {
    try {
      await api('POST', '/api/system/identify');
      toast(t('The status LED flashes for 10 seconds.'));
    } catch (error) {
      toast(error.message, 'error');
    }
  });
  $('reboot-now').addEventListener('click', restart);

  $('factory-reset').addEventListener('click', async () => {
    if (!confirm(t('Erase ALL settings and restart? Wi-Fi credentials and the admin password are lost.'))) return;
    try {
      await api('POST', '/api/system/factory-reset', { confirm: true });
      toast(t('Factory reset. Connect to the setup access point after the restart.'));
    } catch (error) {
      toast(error.message, 'error');
    }
  });

  /* ---- extensions ------------------------------------------------------- */

  /* Runs a page's handler exactly once per page root, however the script
   * and the HTML arrive (two instances would each react to every click). */
  function startPage(id) {
    const handler = state.pageHandlers[id];
    const root = state.pageRoots[id];
    if (!handler || !root || root.dataset.ready !== '1' || root.dataset.started === '1') return;
    root.dataset.started = '1';
    handler(root);
  }

  function onPage(id, handler) {
    if (state.pageHandlers[id]) return; /* first registration wins */
    state.pageHandlers[id] = handler;
    startPage(id);
  }

  function pageRoot(page) {
    let root = state.pageRoots[page.id];
    if (root) return root;
    if (page.placement === 'header') {
      root = el('div', { class: 'header-item', 'data-page-root': page.id });
      $('header-ext').append(root);
      $('header-ext').hidden = false;
    } else if (page.placement === 'settings' && page.group) {
      /* Part of a module's settings card; placed by placeSettingsExtensions(). */
      root = el('div', { class: 'settings-ext', 'data-page-root': page.id });
      $('settings-extensions').append(root);
    } else if (page.placement === 'settings') {
      root = el('div', { class: 'card', 'data-page-root': page.id }, el('h2', { text: t(page.title) }));
      $('settings-extensions').append(root);
    } else {
      root = el('section', { class: 'view', id: 'ext-view-' + page.id, 'data-page-root': page.id, hidden: true });
      $('extension-views').append(root);
    }
    if (page.advanced) root.dataset.advanced = '1';
    state.pageRoots[page.id] = root;
    return root;
  }

  /* Moves extensions that belong to a module into that module's settings
   * card. The cards are rebuilt on every load, the extension roots are kept. */
  function placeSettingsExtensions() {
    for (const page of state.pages) {
      if (page.placement !== 'settings' || !page.group) continue;
      const root = state.pageRoots[page.id];
      const form = $('settings-groups').querySelector(`form[data-module="${CSS.escape(page.group)}"]`);
      if (form) {
        form.append(root);
        root.classList.remove('card');
      } else {
        /* Module has no settings card: show the extension as its own card. */
        if (!root.classList.contains('card')) {
          root.classList.add('card');
          root.prepend(el('h2', { text: t(page.title) }));
        }
        $('settings-extensions').append(root);
      }
    }
  }

  async function loadPage(page) {
    if (state.pageLoaded[page.id]) return;
    state.pageLoaded[page.id] = true;
    const root = pageRoot(page);
    try {
      if (page.html) {
        const response = await fetch(`/ext/${encodeURIComponent(page.id)}.html`, { credentials: 'same-origin' });
        const holder = el('div');
        holder.innerHTML = await response.text(); /* trusted: embedded in the firmware */
        translateTree(holder);
        root.append(...holder.childNodes);
      }
      root.dataset.ready = '1';
      if (page.js) {
        await new Promise((resolve, reject) => {
          const script = el('script', { src: `/ext/${encodeURIComponent(page.id)}.js` });
          script.onload = resolve;
          script.onerror = reject;
          document.body.append(script);
        });
      }
      startPage(page.id);
    } catch (_) {
      state.pageLoaded[page.id] = false;
      toast(t('Cannot load {page}.', { page: t(page.title) }), 'error');
    }
  }

  /* ---- footer and connection state ----------------------------------- */

  let connectionTimer = null;
  let transfers = 0;

  /* Long uploads keep the device's web server busy; the connection check
   * pauses until `promise` settles instead of reporting "not connected". */
  function whileBusy(promise) {
    transfers += 1;
    return Promise.resolve(promise).finally(() => { transfers -= 1; });
  }

  function setConnected(connected) {
    $('footer-connection').classList.toggle('offline', !connected);
    $('footer-connection-text').textContent = connected ? t('Connected') : t('Not connected');
    document.querySelector('.brand').classList.toggle('offline', !connected);
  }

  /* ---- clock ---------------------------------------------------------- */

  /* Device time from /api/session, interpolated in the browser between polls. */
  const clock = { enabled: false, utc: 0, at: 0, timer: null };

  function clockSync(session, fromSession = true) {
    if (!session || session.utc === undefined) return;
    if (fromSession) clock.enabled = true;
    clock.utc = session.utc;
    clock.at = performance.now();
    if (!clock.timer) clock.timer = setInterval(clockTick, 1000);
    clockTick();
  }

  function clockNow() {
    return clock.utc > 0 ? new Date(clock.utc * 1000 + (performance.now() - clock.at)) : null;
  }

  function clockTick() {
    const now = clockNow();
    const locale = document.documentElement.lang || undefined;
    $('clock').hidden = !clock.enabled;
    $('clock').title = now ? '' : t('The device does not know the time yet.');
    $('clock').querySelector('.clock-time').textContent = now
      ? now.toLocaleTimeString(locale, { hour: '2-digit', minute: '2-digit' }) : '--:--';
    $('clock').querySelector('.clock-date').textContent = now
      ? now.toLocaleDateString(locale, { day: '2-digit', month: '2-digit', year: 'numeric' }) : '';
    if (!$('view-system').hidden) {
      $('time-now').textContent = now ? now.toLocaleString(locale) : t('not set');
    }
  }

  async function loadTimeSource() {
    try {
      const time = await api('GET', '/api/time');
      const names = { ntp: t('Time server (NTP)'), rtc: t('RTC chip'), browser: t('Browser') };
      $('time-source').textContent = time.source ? (names[time.source] || time.source) : t('not set');
      clockSync(time, false);
    } catch (_) {
      /* shown by the footer */
    }
  }

  $('time-set').addEventListener('click', async () => {
    try {
      await api('POST', '/api/time', { utc: Math.round(Date.now() / 1000) });
      toast(t('Device time set'));
      await loadTimeSource();
    } catch (error) {
      toast(error.message, 'error');
    }
  });

  function renderFooter(session) {
    clockSync(session);
    const footer = (session && session.footer) || {};
    $('footer-copyright').textContent = footer.copyright || '';
    $('footer-version').textContent = footer.version ? t('Firmware {version}', { version: footer.version }) : '';
    $('footer-connection').hidden = !footer.connection;
    $('footer').hidden = !footer.copyright && !footer.version && !footer.connection;
    setConnected(true);
    if (!connectionTimer) connectionTimer = setInterval(checkConnection, 5000);
  }

  async function checkConnection() {
    if (transfers > 0) return;
    const controller = new AbortController();
    const timeout = setTimeout(() => controller.abort(), 4000);
    try {
      const response = await fetch('/api/session', {
        credentials: 'same-origin',
        cache: 'no-store',
        signal: controller.signal,
      });
      setConnected(response.ok);
      if (response.ok) clockSync(await response.json());
    } catch (_) {
      setConnected(false);
    } finally {
      clearTimeout(timeout);
    }
  }

  /* ---- top bar: logo and activity ---------------------------------------- */

  /* Shows an image left of the device name, e.g. a project logo. */
  function setLogo(src, alt = '') {
    const logo = $('brand-logo');
    if (!src) {
      logo.hidden = true;
      logo.removeAttribute('src');
      return;
    }
    logo.alt = alt;
    logo.src = src;
    logo.hidden = false;
  }

  /* Flashes the dot in the top bar briefly, e.g. when the device received
   * a message. Calls in quick succession restart the flash. */
  let activityTimer = null;
  function activity() {
    const dot = document.querySelector('.brand-dot');
    dot.classList.remove('activity');
    void dot.offsetWidth; /* restart the transition */
    dot.classList.add('activity');
    clearTimeout(activityTimer);
    activityTimer = setTimeout(() => dot.classList.remove('activity'), 150);
  }

  window.Engine = Object.freeze({ api, el, t, toast, onPage, applySkin, waitForDevice, whileBusy, setLogo, activity });

  /* ---- start ------------------------------------------------------------ */

  let languageReady = null;

  async function boot() {
    if (!languageReady) languageReady = initLanguage();
    await languageReady;
    try {
      state.session = await api('GET', '/api/session');
    } catch (error) {
      toast(t('Device not reachable.'), 'error');
      setConnected(false);
      return;
    }
    renderFooter(state.session);
    $('device-name').textContent = state.session.device;
    document.title = state.session.device;
    if (state.session.loginRequired && !state.session.authenticated) {
      showLogin();
      return;
    }
    $('view-login').hidden = true;
    $('logout').hidden = !state.session.loginRequired;
    try {
      const ui = await api('GET', '/api/ui');
      state.pages = ui.pages || [];
      state.sections = ui.sections || [];
      state.navStyle = ui.navStyle === 'menus' ? 'menus' : 'tabs';
      state.startPage = ui.startPage || '';
      state.hardware = ui.hardware || state.hardware;
      $('identify-card').hidden = !ui.identify;
      $('hardware-banner').hidden = !(state.hardware.mode === 'maker' && !state.hardware.active);
    } catch (_) {
      state.pages = [];
      state.sections = [];
    }
    if (!state.sections.some((section) => section.id === ADMIN)) {
      state.sections.push({ id: ADMIN, title: 'Administration', order: 1000 });
    }
    for (const page of state.pages) pageRoot(page);
    for (const page of state.pages) {
      if (page.placement === 'header') loadPage(page);
    }
    buildNav();
    /* A page in the address (bookmark) wins over the configured start page;
     * selectPage() falls back to the first page when neither exists. */
    selectPage(location.hash.slice(1) || state.startPage);
  }

  window.addEventListener('hashchange', () => {
    const id = location.hash.slice(1);
    if (id && id !== state.current && state.nav.length) selectPage(id);
  });

  boot();
})();
