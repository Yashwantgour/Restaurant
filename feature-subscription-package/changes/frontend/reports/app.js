(() => {
  const state = {
    accessToken: sessionStorage.getItem('rptAccessToken') || '',
    user: JSON.parse(sessionStorage.getItem('rptUser') || 'null'),
    memberships: JSON.parse(sessionStorage.getItem('rptMemberships') || '[]'),
    generation: 0,
    authAttempt: 0,
  };

  const els = {
    loginPanel: document.getElementById('loginPanel'),
    workspace: document.getElementById('workspace'),
    loginForm: document.getElementById('loginForm'),
    loginError: document.getElementById('loginError'),
    emailInput: document.getElementById('emailInput'),
    passwordInput: document.getElementById('passwordInput'),
    restaurantBadge: document.getElementById('restaurantBadge'),
    workspaceSwitcher: document.getElementById('workspaceSwitcher'),
    userChip: document.getElementById('userChip'),
    refreshBtn: document.getElementById('refreshBtn'),
    logoutBtn: document.getElementById('logoutBtn'),
    filterForm: document.getElementById('filterForm'),
    fromInput: document.getElementById('fromInput'),
    toInput: document.getElementById('toInput'),
    granularitySelect: document.getElementById('granularitySelect'),
    toastBanner: document.getElementById('toastBanner'),
    featureLock: document.getElementById('featureLock'),
    kpiRevenue: document.getElementById('kpiRevenue'),
    kpiCollected: document.getElementById('kpiCollected'),
    kpiOrders: document.getElementById('kpiOrders'),
    kpiAov: document.getElementById('kpiAov'),
    kpiCancelled: document.getElementById('kpiCancelled'),
    kpiLowStock: document.getElementById('kpiLowStock'),
    salesRangeLabel: document.getElementById('salesRangeLabel'),
    salesBars: document.getElementById('salesBars'),
    salesTableBody: document.getElementById('salesTableBody'),
    topItemsBody: document.getElementById('topItemsBody'),
    categoriesBody: document.getElementById('categoriesBody'),
    paymentsBody: document.getElementById('paymentsBody'),
    cancelledBody: document.getElementById('cancelledBody'),
    inventoryBody: document.getElementById('inventoryBody'),
  };

  function escapeHtml(str) {
    return String(str ?? '')
      .replace(/&/g, '&amp;')
      .replace(/</g, '&lt;')
      .replace(/>/g, '&gt;')
      .replace(/"/g, '&quot;');
  }

  function showToast(msg, isError = false) {
    els.toastBanner.textContent = msg;
    els.toastBanner.className = isError ? 'toast error' : 'toast';
    els.toastBanner.classList.remove('hidden');
  }

  function resetReportDom() {
    state.generation += 1;
    els.kpiRevenue.textContent = '0.00';
    els.kpiCollected.textContent = '0.00';
    els.kpiOrders.textContent = '0 / 0';
    els.kpiAov.textContent = '0.00';
    els.kpiCancelled.textContent = '0';
    els.kpiLowStock.textContent = '0';
    els.salesRangeLabel.textContent = '—';
    els.salesBars.innerHTML = '';
    els.salesTableBody.innerHTML = '';
    els.topItemsBody.innerHTML = '';
    els.categoriesBody.innerHTML = '';
    els.paymentsBody.innerHTML = '';
    els.cancelledBody.innerHTML = '';
    els.inventoryBody.innerHTML = '';
  }

  function showFeatureLock(message) {
    els.featureLock.querySelector('.feature-lock-message').textContent = message;
    els.featureLock.classList.remove('hidden');
    els.workspace.classList.add('hidden');
  }

  async function api(path, options = {}) {
    const requestToken = state.accessToken;
    const requestRestaurant = state.user?.restaurantId;
    const headers = { ...(options.headers || {}) };
    if (state.accessToken) {
      headers.Authorization = `Bearer ${state.accessToken}`;
    }
    if (state.user?.restaurantId) {
      headers['X-Restaurant-Id'] = String(state.user.restaurantId);
    }
    if (options.body && !headers['Content-Type']) {
      headers['Content-Type'] = 'application/json';
    }
    const resp = await fetch(`/api/v1${path}`, { ...options, headers });
    const text = await resp.text();
    let data = {};
    try {
      data = text ? JSON.parse(text) : {};
    } catch {
      data = { error: { message: text } };
    }
    if (!resp.ok) {
      const error = new Error(data?.error?.message || `Request failed (${resp.status})`);
      error.code = data?.error?.code;
      if (error.code === 'PLAN_FEATURE_REQUIRED' &&
          requestToken === state.accessToken && requestRestaurant === state.user?.restaurantId) {
        showFeatureLock(error.message);
      }
      throw error;
    }
    return data;
  }

  function renderOverview(data) {
    const cur = data.currency || '';
    const orders = data.orders || {};
    const payments = data.payments || {};
    const sales = data.sales || [];
    const topItems = data.topItems || [];
    const categories = data.categories || [];
    const inv = data.inventory || {};

    els.kpiRevenue.textContent = `${cur} ${orders.nonCancelledRevenue || '0.00'}`.trim();
    els.kpiCollected.textContent = `${cur} ${payments.netCollectedAmount || '0.00'}`.trim();
    els.kpiOrders.textContent = `${orders.completedOrders || 0} / ${orders.totalOrders || 0}`;
    els.kpiAov.textContent = `${cur} ${orders.averageOrderValue || '0.00'}`.trim();
    els.kpiCancelled.textContent = `${orders.cancelledOrders || 0} (${cur} ${orders.cancelledAmount || '0.00'})`;
    els.kpiLowStock.textContent = String(inv.lowStockCount || 0);
    els.salesRangeLabel.textContent = `${data.range?.from || ''} → ${data.range?.to || ''}`;

    const maxRev = Math.max(1, ...sales.map((b) => parseFloat(b.grossRevenue || '0') || 0));
    els.salesBars.innerHTML = sales.length
      ? sales
          .map((b) => {
            const pct = Math.max(5, Math.round(((parseFloat(b.grossRevenue || '0') || 0) / maxRev) * 90));
            return `<div class="bar-col" title="${escapeHtml(b.period)}: ${escapeHtml(b.grossRevenue)}">
              <div class="bar-fill" style="height:${pct}px"></div>
              <span class="bar-label">${escapeHtml(b.period)}</span>
            </div>`;
          })
          .join('')
      : '<p class="muted">No sales recorded in selected range</p>';

    els.salesTableBody.innerHTML = sales.length
      ? sales
          .map(
            (b) => `<tr>
              <td>${escapeHtml(b.period)}</td>
              <td>${b.orderCount}</td>
              <td>${b.paidOrderCount}</td>
              <td>${escapeHtml(b.subtotal)}</td>
              <td>${escapeHtml(b.discountAmount)}</td>
              <td>${escapeHtml(b.taxAmount)}</td>
              <td><strong>${escapeHtml(b.grossRevenue)}</strong></td>
              <td>${escapeHtml(b.averageOrderValue)}</td>
            </tr>`
          )
          .join('')
      : '<tr><td colspan="8" class="muted">No non-cancelled orders in range</td></tr>';

    els.topItemsBody.innerHTML = topItems.length
      ? topItems
          .map(
            (i) => `<tr>
              <td>${escapeHtml(i.itemName)}</td>
              <td>${escapeHtml(i.categoryName)}</td>
              <td>${i.unitsSold}</td>
              <td>${i.orderCount}</td>
              <td>${escapeHtml(i.revenue)}</td>
            </tr>`
          )
          .join('')
      : '<tr><td colspan="5" class="muted">No items sold</td></tr>';

    els.categoriesBody.innerHTML = categories.length
      ? categories
          .map(
            (c) => `<tr>
              <td>${escapeHtml(c.categoryName)}</td>
              <td>${c.itemCount}</td>
              <td>${c.unitsSold}</td>
              <td>${escapeHtml(c.revenue)}</td>
            </tr>`
          )
          .join('')
      : '<tr><td colspan="4" class="muted">No category sales</td></tr>';

    const pb = payments.breakdown || [];
    els.paymentsBody.innerHTML = pb.length
      ? pb
          .map(
            (p) => `<tr>
              <td>${escapeHtml(p.method)}</td>
              <td>${escapeHtml(p.status)}</td>
              <td>${p.transactionCount}</td>
              <td>${escapeHtml(p.totalAmount)}</td>
            </tr>`
          )
          .join('')
      : '<tr><td colspan="4" class="muted">No payments in range</td></tr>';

    const cancelled = orders.recentCancelled || [];
    els.cancelledBody.innerHTML = cancelled.length
      ? cancelled
          .map(
            (c) => `<tr>
              <td>${escapeHtml(c.orderNumber)}</td>
              <td>${escapeHtml(c.orderSource)}</td>
              <td>${escapeHtml(c.totalAmount)}</td>
              <td>${escapeHtml(c.reason || '—')}</td>
            </tr>`
          )
          .join('')
      : '<tr><td colspan="4" class="muted">No cancelled orders</td></tr>';

    const invItems = inv.items || [];
    els.inventoryBody.innerHTML = invItems.length
      ? invItems
          .map(
            (it) => `<tr>
              <td>${escapeHtml(it.ingredientName)} (${escapeHtml(it.unit)})</td>
              <td>${escapeHtml(it.purchasedQuantity)}</td>
              <td>${escapeHtml(it.orderDeductedQuantity)}</td>
              <td>${escapeHtml(it.cancelRestoredQuantity)}</td>
              <td><strong>${escapeHtml(it.netConsumedQuantity)}</strong></td>
              <td>${escapeHtml(it.wastageQuantity)}</td>
              <td>${escapeHtml(it.currentQuantity)}</td>
            </tr>`
          )
          .join('')
      : '<tr><td colspan="7" class="muted">No ingredients tracked</td></tr>';
  }

  async function loadReports() {
    const reqGen = ++state.generation;
    const params = new URLSearchParams();
    if (els.fromInput.value) params.set('from', els.fromInput.value);
    if (els.toInput.value) params.set('to', els.toInput.value);
    params.set('granularity', els.granularitySelect.value);
    params.set('limit', '10');
    try {
      const data = await api(`/reports/overview?${params.toString()}`);
      if (reqGen !== state.generation) return;
      if (!els.fromInput.value && data.range?.from) els.fromInput.value = data.range.from;
      if (!els.toInput.value && data.range?.to) els.toInput.value = data.range.to;
      els.toastBanner.classList.add('hidden');
      renderOverview(data);
      els.featureLock.classList.add('hidden');
      els.workspace.classList.remove('hidden');
    } catch (err) {
      if (reqGen === state.generation) {
        resetReportDom();
        els.workspace.classList.add('hidden');
        if (err.code === 'PLAN_FEATURE_REQUIRED') showFeatureLock(err.message);
        else showToast(err.message, true);
      }
    }
  }

  function applyAuthUi() {
    const signedIn = Boolean(state.accessToken && state.user);
    els.featureLock.classList.add('hidden');
    els.toastBanner.classList.add('hidden');
    resetReportDom();
    els.loginPanel.classList.toggle('hidden', signedIn);
    els.workspace.classList.add('hidden');
    els.logoutBtn.classList.toggle('hidden', !signedIn);
    els.refreshBtn.disabled = !signedIn;
    if (signedIn) {
      els.restaurantBadge.textContent = state.user.restaurantName || `Workspace #${state.user.restaurantId}`;
      els.userChip.textContent = `${state.user.name || state.user.email} (${state.user.role})`;
      els.userChip.classList.remove('hidden');
      if (window.WorkspacePortal && els.workspaceSwitcher) {
        window.WorkspacePortal.mountWorkspaceSwitcher({
          container: els.workspaceSwitcher,
          memberships: state.memberships,
          activeRestaurantId: state.user.restaurantId,
          onSwitch: (chosen) => {
            state.user = {
              ...state.user,
              role: chosen.role || 'STAFF',
              restaurantId: chosen.restaurantId,
              restaurantName: chosen.restaurantName,
            };
            sessionStorage.setItem('rptUser', JSON.stringify(state.user));
            applyAuthUi();
          },
        });
      }
      loadReports();
    } else {
      els.restaurantBadge.textContent = 'Not signed in';
      els.userChip.classList.add('hidden');
      if (els.workspaceSwitcher) els.workspaceSwitcher.classList.add('hidden');
    }
  }

  els.loginForm.addEventListener('submit', async (e) => {
    e.preventDefault();
    els.loginError.classList.add('hidden');
    const attempt = ++state.authAttempt;
    try {
      const data = await api('/auth/login', {
        method: 'POST',
        headers: {},
        body: JSON.stringify({
          email: els.emailInput.value.trim(),
          password: els.passwordInput.value,
        }),
      });
      if (attempt !== state.authAttempt) return;
      state.accessToken = data.accessToken;
      state.memberships = data.memberships || [];
      const membership = window.WorkspacePortal
        ? window.WorkspacePortal.resolveInitialMembership(state.memberships) || {}
        : state.memberships.find((m) => m.status === 'ACTIVE') || state.memberships[0] || {};
      state.user = {
        name: data.user?.name,
        email: data.user?.email,
        role: membership.role || 'STAFF',
        restaurantId: membership.restaurantId,
        restaurantName: membership.restaurantName,
      };
      sessionStorage.setItem('rptAccessToken', state.accessToken);
      sessionStorage.setItem('rptUser', JSON.stringify(state.user));
      sessionStorage.setItem('rptMemberships', JSON.stringify(state.memberships));
      applyAuthUi();
    } catch (err) {
      if (attempt !== state.authAttempt) return;
      els.loginError.textContent = err.message;
      els.loginError.classList.remove('hidden');
    }
  });

  els.logoutBtn.addEventListener('click', () => {
    state.authAttempt += 1;
    state.accessToken = '';
    state.user = null;
    sessionStorage.clear();
    applyAuthUi();
  });

  els.refreshBtn.addEventListener('click', loadReports);
  els.filterForm.addEventListener('submit', (e) => {
    e.preventDefault();
    loadReports();
  });

  applyAuthUi();
})();
