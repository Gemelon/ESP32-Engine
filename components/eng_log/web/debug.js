/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 *
 * Administration -> Debug: live log.
 */
Engine.onPage('debug', (root) => {
  'use strict';
  const { api, t, toast } = Engine;
  const q = (selector) => root.querySelector(selector);
  const view = q('.log-view');
  const KEEP = 3000; /* lines kept in the browser */
  let after = 0;
  let paused = false;
  let timer = null;
  const lines = [];

  function levelClass(text) {
    const c = text.charAt(0);
    return 'EWIDV'.includes(c) && text.charAt(1) === ' ' ? c.toLowerCase() : '';
  }

  function add(newLines) {
    const fragment = document.createDocumentFragment();
    for (const line of newLines) {
      lines.push(line.t);
      const div = document.createElement('div');
      div.textContent = line.t;
      const cls = levelClass(line.t);
      if (cls) div.className = cls;
      fragment.appendChild(div);
    }
    view.appendChild(fragment);
    while (lines.length > KEEP) {
      lines.shift();
      view.firstChild.remove();
    }
    if (q('.log-follow').checked) view.scrollTop = view.scrollHeight;
  }

  async function poll() {
    timer = null;
    if (root.offsetParent === null || paused) {
      timer = setTimeout(poll, 1000);
      return;
    }
    let more = false;
    try {
      const data = await api('GET', `/api/log?after=${after}`);
      if (data.first > after + 1 && after > 0) {
        add([{ t: t('… {n} older lines were overwritten …', { n: data.first - after - 1 }) }]);
      }
      if (data.lines.length) add(data.lines);
      after = data.next;
      more = data.more;
      q('.log-info').textContent = t('{n} lines in the device buffer (maximum {max}).',
        { n: Math.max(0, after - data.first + 1), max: data.capacity })
        + (data.dropped ? ' ' + t('{n} messages lost while reading.', { n: data.dropped }) : '');
    } catch (_) {
      /* connection state is shown in the footer */
    }
    timer = setTimeout(poll, more ? 50 : 1000);
  }

  q('.log-pause').addEventListener('click', () => {
    paused = !paused;
    q('.log-pause').textContent = paused ? t('Continue') : t('Pause');
  });

  q('.log-clear').addEventListener('click', async () => {
    try {
      await api('POST', '/api/log/clear');
      lines.length = 0;
      view.replaceChildren();
    } catch (error) {
      toast(error.message, 'error');
    }
  });

  q('.log-download').addEventListener('click', () => {
    const blob = new Blob([lines.join('\n') + '\n'], { type: 'text/plain' });
    const a = document.createElement('a');
    a.href = URL.createObjectURL(blob);
    a.download = `log-${new Date().toISOString().replace(/[:.]/g, '-')}.txt`;
    a.click();
    setTimeout(() => URL.revokeObjectURL(a.href), 1000);
  });

  view.addEventListener('scroll', () => {
    /* scrolling up stops following; scrolling to the end resumes it */
    const atEnd = view.scrollHeight - view.scrollTop - view.clientHeight < 20;
    q('.log-follow').checked = atEnd;
  });

  poll();
});
