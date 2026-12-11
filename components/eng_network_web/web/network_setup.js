/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 *
 * Wi-Fi card of the settings page: shows where the device can be reached.
 * After new credentials are saved, a dialog follows the connection attempt
 * and shows the new address in large letters while the browser is still on
 * the setup access point, so that nobody needs a router list, a network
 * scanner or the serial console to find the device.
 */
Engine.onPage('network-setup', (root) => {
  'use strict';
  const { api, el, t, toast } = Engine;
  const box = root.querySelector('.net-status');
  const PENDING_MS = 8000;   /* time for the save to start an attempt */
  const LOST_MS = 6000;      /* no answer for this long: show the "interrupted" text */
  const TIMEOUT_MS = 40000;  /* no connection after this long: show the failure */
  let net = null;            /* last answer of GET /api/network */
  let dialog = null;

  const address = (n) => `http://${n.ip}`;
  const localName = (n) => `http://${n.hostname}.local`;

  function failText(fail) {
    if (fail === 'password') return t('The Wi-Fi password is wrong. Check upper and lower case.');
    if (fail === 'not_found') {
      return t('The network was not found. The device only works with 2.4 GHz Wi-Fi and does not see 5 GHz networks. Check the network name (SSID) and the distance to the router.');
    }
    return t('The device could not connect. Check the network name and the password.');
  }

  function addressBlock(n) {
    return [
      el('a', { class: 'net-address', href: address(n), text: address(n) }),
      n.mdns && n.hostname
        ? el('p', { class: 'muted', text: t('or {name} (does not work on every device)', { name: localName(n) }) })
        : null,
    ];
  }

  /* ---- status in the Wi-Fi card ---- */

  function renderBox() {
    const n = net;
    if (!n) {
      box.replaceChildren();
    } else if (n.ssidSet && !n.stationAllowed) {
      box.replaceChildren(el('div', { class: 'net-box net-warn' },
        el('p', { text: t('The Wi-Fi network is used once the hardware configuration is active (Administration → Hardware). Until then only the setup Wi-Fi runs.') })));
    } else if (n.connected) {
      box.replaceChildren(el('div', { class: 'net-box net-ok' },
        el('p', { text: t('Connected to "{ssid}". In this network the device can be reached at:', { ssid: n.ssid }) }),
        addressBlock(n)));
    } else if (n.configured) {
      box.replaceChildren(el('div', { class: 'net-box net-warn' },
        el('p', { text: t('Not connected. The device keeps trying to connect to "{ssid}".', { ssid: n.ssid }) }),
        n.failures >= 2 ? el('p', { text: failText(n.fail) }) : null));
    } else {
      box.replaceChildren();
    }
  }

  async function refresh() {
    try {
      net = await api('GET', '/api/network');
    } catch (_) {
      return; /* shown by the footer */
    }
    renderBox();
  }

  /* ---- dialog after saving new credentials ---- */

  function closeDialog() {
    if (!dialog) return;
    clearTimeout(dialog.timer);
    dialog.node.remove();
    dialog = null;
  }

  function show(...children) {
    if (!dialog.node.isConnected) document.body.append(dialog.node);
    dialog.node.firstChild.replaceChildren(...children);
  }

  async function copyText(text) {
    try {
      if (navigator.clipboard && window.isSecureContext) {
        await navigator.clipboard.writeText(text);
      } else {
        /* http:// pages have no clipboard API; the old way still works there */
        const area = el('textarea', { readonly: true, style: 'position:fixed;top:0;left:0;opacity:0' });
        area.value = text;
        document.body.append(area);
        area.select();
        const ok = document.execCommand('copy');
        area.remove();
        if (!ok) throw new Error('copy');
      }
      toast(t('Address copied.'));
    } catch (_) {
      toast(t('Copying is not possible here. Please write the address down.'), 'error');
    }
  }

  function renderConnecting() {
    dialog.state = 'connecting';
    show(
      el('h2', { text: t('Connecting to "{ssid}" …', { ssid: dialog.ssid }) }),
      el('div', { class: 'net-spinner', 'aria-hidden': 'true' }),
      el('p', { text: t('This takes up to 30 seconds. Please keep this page open.') }));
  }

  function renderLost() {
    const d = dialog;
    d.state = 'lost';
    const setup = `http://${d.apIp}`;
    const text = d.viaAp
      ? [
        el('p', { text: t('This can happen while the device connects: it may change the Wi-Fi channel, and your phone or PC loses the setup Wi-Fi for a moment. This page keeps trying.') }),
        el('p', { text: t('If nothing happens within a minute: connect to the Wi-Fi "{ap}" again and open {url}. The address of the device is shown there.', { ap: d.apSsid, url: setup }) }),
      ]
      : [
        el('p', { text: t('The device is connecting to "{ssid}" and can no longer be reached at this address.', { ssid: d.ssid }) }),
        el('p', { text: t('If it cannot connect, it opens the setup Wi-Fi "{ap}" after about 30 seconds. Connect to it and open {url}.', { ap: d.apSsid, url: setup }) }),
      ];
    show(
      el('h2', { text: t('Connection to the device interrupted') }),
      el('div', { class: 'net-spinner', 'aria-hidden': 'true' }),
      ...text);
  }

  function renderFailed(n) {
    dialog.state = 'failed';
    show(
      el('h2', { text: t('❌ No connection to "{ssid}"', { ssid: dialog.ssid }) }),
      el('p', { text: failText(n.failures >= 2 ? n.fail : '') }),
      dialog.viaAp
        ? el('p', { class: 'muted', text: t('Nothing is lost: the setup Wi-Fi stays on. Correct the input and save again.') })
        : null,
      el('div', { class: 'net-actions' },
        el('button', {
          type: 'button', class: 'btn btn-primary', text: t('Correct the input'),
          onclick: () => {
            closeDialog();
            const input = document.getElementById('set-network-ssid');
            if (input) input.focus();
          },
        })));
  }

  async function finish(n) {
    try {
      await api('POST', '/api/network/ap-off');
    } catch (error) {
      if (error.status) {
        toast(error.message, 'error');
        return;
      }
    }
    dialog.state = 'done';
    show(
      el('h2', { text: t('Setup finished') }),
      el('p', { text: t('The setup Wi-Fi switches off now. Connect to "{ssid}" and open:', { ssid: n.ssid }) }),
      el('div', { class: 'net-address-box' }, el('a', { class: 'net-address', href: address(n), text: address(n) })),
      el('div', { class: 'net-actions' },
        el('button', { type: 'button', class: 'btn', text: t('Close'), onclick: closeDialog })));
  }

  function renderSuccess(n) {
    const d = dialog;
    d.state = 'success';
    const copy = el('button', { type: 'button', class: 'btn', text: t('Copy address'), onclick: () => copyText(address(n)) });
    const bookmark = el('p', { text: t('Tip: save the page as a bookmark, then you never have to type the address again.') });
    const next = d.viaAp
      ? [
        el('p', { text: t('How to continue:') }),
        el('ol', {},
          el('li', { text: t('Tap "Done" below. The setup Wi-Fi "{ap}" then switches off.', { ap: d.apSsid }) }),
          el('li', { text: t('Connect your phone or PC to your Wi-Fi "{ssid}" again. Most devices do this by themselves.', { ssid: n.ssid }) }),
          el('li', { text: t('Open the browser and enter the address shown above.') })),
        bookmark,
        el('div', { class: 'net-actions' }, copy,
          el('button', { type: 'button', class: 'btn btn-primary', text: t('Done – switch off the setup Wi-Fi'), onclick: () => finish(n) })),
      ]
      : [
        bookmark,
        el('div', { class: 'net-actions' }, copy,
          el('button', { type: 'button', class: 'btn btn-primary', text: t('Close'), onclick: closeDialog })),
      ];
    show(
      el('h2', { text: t('✅ Connected!') }),
      el('p', { text: t('The device is connected to "{ssid}" and can be reached there at:', { ssid: n.ssid }) }),
      el('div', { class: 'net-address-box' }, addressBlock(n)),
      el('div', { class: 'net-photo', text: t('📸 Take a photo or a screenshot of this page now, or write the address down!') }),
      ...next);
  }

  async function poll() {
    const d = dialog;
    if (!d) return;
    let n = null;
    try {
      n = await api('GET', '/api/network');
      net = n;
      renderBox();
    } catch (_) {
      n = null;
    }
    if (dialog !== d) return; /* closed meanwhile */
    const now = Date.now();
    if (!n) {
      if (!d.lostSince) d.lostSince = now;
      if (now - d.lostSince > LOST_MS && d.state !== 'lost') renderLost();
    } else {
      d.lostSince = 0;
      if (d.state === 'pending') {
        if (n.attempt > d.before) {
          d.started = now;
          renderConnecting();
        } else if (now - d.started > PENDING_MS) {
          closeDialog(); /* nothing to follow, e.g. the save failed */
          return;
        }
      }
      if (d.state !== 'pending') {
        if (n.connected && n.attempt > d.before) {
          renderSuccess(n);
          return; /* done; the result stays on the screen */
        }
        const known = n.failures >= 2 && (n.fail === 'password' || n.fail === 'not_found');
        if (d.state !== 'failed' && (known || now - d.started > TIMEOUT_MS)) {
          renderFailed(n);
        } else if (d.state === 'lost') {
          renderConnecting(); /* contact is back */
        }
      }
    }
    d.timer = setTimeout(poll, 1000);
  }

  /* The settings card is rebuilt after every save, so listen on the document. */
  document.addEventListener('submit', (event) => {
    const form = event.target;
    if (!(form instanceof HTMLFormElement) || form.dataset.module !== 'network' || !net) return;
    const ssidInput = form.querySelector('[data-key="ssid"]');
    const passwordInput = form.querySelector('[data-key="password"]');
    const ssid = ssidInput ? ssidInput.value : '';
    const changed = ssid !== net.ssid || (passwordInput && passwordInput.value !== '');
    if (!changed || ssid === '' || !net.stationAllowed) return;
    closeDialog();
    dialog = {
      node: el('div', { class: 'net-overlay', role: 'dialog', 'aria-modal': 'true' }, el('div', { class: 'net-dialog' })),
      before: net.attempt,
      viaAp: net.apActive && location.hostname === net.apIp,
      ssid,
      apSsid: net.apSsid,
      apIp: net.apIp || '192.168.4.1',
      started: Date.now(),
      lostSince: 0,
      state: 'pending',
      timer: null,
    };
    dialog.timer = setTimeout(poll, 800);
  }, true);

  refresh();
  setInterval(() => {
    if (!dialog && root.offsetParent !== null) refresh();
  }, 4000);
});
