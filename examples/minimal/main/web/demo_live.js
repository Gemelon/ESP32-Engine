/* SPDX-FileCopyrightText: 2026 Thomas Stoll
 * SPDX-License-Identifier: Apache-2.0
 */
Engine.onPage('demo-live', (root) => {
  const field = (name) => root.querySelector(`[data-field="${name}"]`);
  async function refresh() {
    if (root.closest('[hidden]')) return; /* page not visible */
    try {
      const data = await Engine.api('GET', '/api/demo');
      field('greeting').textContent = data.greeting;
      field('ticks').textContent = String(data.ticks);
    } catch (_) {
      /* the footer shows connection problems */
    }
  }
  refresh();
  setInterval(refresh, 2000);
});
