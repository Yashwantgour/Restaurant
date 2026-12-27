(() => {
  const state = {
    accessToken: sessionStorage.getItem('admAccessToken') || '',
    user: JSON.parse(sessionStorage.getItem('admUser') || 'null'),
    generation: 0,
    authAttempt: 0,
    plans: [],
    planBusy: false,
  };

  const els = {
    loginPanel: document.getElementById('loginPanel'),
    workspace: document.getElementById('workspace'),
    loginForm: document.getElementById('loginForm'),
    loginError: document.getElementById('loginError'),
    emailInput: document.getElementById('emailInput'),
    passwordInput: document.getElementById('passwordInput'),
    userChip: document.getElementById('userChip'),
    refreshBtn: document.getElementById('refreshBtn'),
    logoutBtn: document.getElementById('logoutBtn'),
    toastBanner: document.getElementById('toastBanner'),
    kpiTotalRest: document.getElementById('kpiTotalRest'),
    kpiActiveRest: document.getElementById('kpiActiveRest'),
    kpiUsers: document.getElementById('kpiUsers'),
    kpiOrders: document.getElementById('kpiOrders'),
    kpiGross: document.getElementById('kpiGross'),
    kpiPaid: document.getElementById('kpiPaid'),
    subBreakdownBody: document.getElementById('subBreakdownBody'),
    restFilterForm: document.getElementById('restFilterForm'),
    restStatusFilter: document.getElementById('restStatusFilter'),
    restSearchInput: document.getElementById('restSearchInput'),
    restaurantsBody: document.getElementById('restaurantsBody'),
    restaurantDetailBox: document.getElementById('restaurantDetailBox'),
    createPlanForm: document.getElementById('createPlanForm'),
    plansBody: document.getElementById('plansBody'),
    planFeedback: document.getElementById('planFeedback'),
    auditBody: document.getElementById('auditBody'),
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

  function showPlanFeedback(message, kind) {
    els.planFeedback.textContent = message;
    els.planFeedback.className = 'plan-feedback ' + kind;
  }

  function featureValues(inventory, reports, existing = {}) {
    return { ...existing, qr_ordering: true, kds: true, waiter: true, pos_cash: true,
      inventory: inventory || reports, reports };
  }

  function resetAdminDom() {
    state.generation += 1;
    els.kpiTotalRest.textContent = '0';
    els.kpiActiveRest.textContent = '0 / 0';
    els.kpiUsers.textContent = '0';
    els.kpiOrders.textContent = '0';
    els.kpiGross.textContent = '0.00';
    els.kpiPaid.textContent = '0.00';
    els.subBreakdownBody.innerHTML = '';
    els.restaurantsBody.innerHTML = '';
    state.plans = [];
    state.planBusy = false;
    els.planFeedback.classList.add('hidden');
    els.plansBody.innerHTML = '';
    els.auditBody.innerHTML = '';
    els.restaurantDetailBox.classList.add('hidden');
    els.restaurantDetailBox.innerHTML = '';
  }

  async function api(path, options = {}) {
    const headers = { ...(options.headers || {}) };
    if (state.accessToken) {
      headers.Authorization = `Bearer ${state.accessToken}`;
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
      throw new Error(data?.error?.message || `Request failed (${resp.status})`);
    }
    return data;
  }

  async function loadRestaurantsList() {
    const params = new URLSearchParams();
    if (els.restStatusFilter.value) params.set('status', els.restStatusFilter.value);
    if (els.restSearchInput.value.trim()) params.set('search', els.restSearchInput.value.trim());
    const data = await api(`/platform/restaurants?${params.toString()}`);
    const list = data.restaurants || [];
    els.restaurantsBody.innerHTML = list.length
      ? list
          .map((r) => {
            const isSusp = r.status === 'SUSPENDED';
            const badge = `<span class="badge ${isSusp ? 'badge-danger' : 'badge-ok'}">${escapeHtml(r.status)}</span>`;
            const toggleBtn = isSusp
              ? `<button class="btn btn-sm btn-success" data-rest-status="ACTIVE" data-rest-id="${r.restaurantId}">Reactivate</button>`
              : `<button class="btn btn-sm btn-danger" data-rest-status="SUSPENDED" data-rest-id="${r.restaurantId}">Suspend</button>`;
            return `<tr>
              <td>#${r.restaurantId}</td>
              <td><strong>${escapeHtml(r.restaurantName)}</strong><br><small class="muted">${escapeHtml(r.slug)}</small></td>
              <td>${escapeHtml(r.ownerName || '—')}<br><small class="muted">${escapeHtml(r.ownerEmail || '')}</small></td>
              <td>${escapeHtml(r.planCode)} (${escapeHtml(r.subscriptionStatus)})</td>
              <td>${r.employeeCount} / ${r.tableCount} / ${r.menuItemCount}</td>
              <td>${r.orderCount}</td>
              <td>${badge}</td>
              <td>
                <button class="btn btn-sm btn-secondary" data-rest-view="${r.restaurantId}">Inspect</button>
                ${toggleBtn}
              </td>
            </tr>`;
          })
          .join('')
      : '<tr><td colspan="8" class="muted">No matching restaurants</td></tr>';
  }

  async function refreshConsole() {
    const reqGen = ++state.generation;
    try {
      const [ov, plansRes, auditRes] = await Promise.all([
        api('/admin/overview'),
        api('/platform/plans'),
        api('/platform/audit-logs?limit=50'),
      ]);
      if (reqGen !== state.generation) return;

      els.kpiTotalRest.textContent = String(ov.totalRestaurants || 0);
      els.kpiActiveRest.textContent = `${ov.activeRestaurants || 0} / ${ov.suspendedRestaurants || 0}`;
      els.kpiUsers.textContent = `${ov.activeUsers || 0} / ${ov.totalUsers || 0}`;
      els.kpiOrders.textContent = String(ov.totalOrders || 0);
      els.kpiGross.textContent = ov.nonCancelledOrderRevenue || '0.00';
      els.kpiPaid.textContent = ov.succeededPaymentsAmount || '0.00';

      els.subBreakdownBody.innerHTML = (ov.subscriptionsByPlan || [])
        .map(
          (s) => `<tr>
            <td><strong>${escapeHtml(s.planName)}</strong> (${escapeHtml(s.planCode)})</td>
            <td>${escapeHtml(s.billingCycle)}</td>
            <td>${s.activeCount}</td>
            <td>${s.expiredCount}</td>
            <td>${s.cancelledCount}</td>
          </tr>`
        )
        .join('');

      state.plans = plansRes.plans || [];
      els.plansBody.innerHTML = state.plans
        .map(
          (p) => `<tr>
            <td>#${p.planId}</td>
            <td>${escapeHtml(p.planCode)}</td>
            <td>${escapeHtml(p.planName)}</td>
            <td>${escapeHtml(p.billingCycle)}</td>
            <td>${escapeHtml(p.price)}</td>
            <td>${p.limits.maxEmployees}E / ${p.limits.maxTables}T / ${p.limits.maxMenuItems}M</td>
            <td>
              <div class="plan-feature-controls">
                <span class="muted">QR · KDS · Waiter · POS included</span>
                <label><input type="checkbox" data-feature-inventory="${p.planId}" ${p.features?.inventory === true ? 'checked' : ''}> Inventory &amp; suppliers / POs</label>
                <label><input type="checkbox" data-feature-reports="${p.planId}" ${p.features?.reports === true ? 'checked' : ''}> Advanced reports</label>
                <button type="button" class="btn btn-sm btn-primary" data-feature-save="${p.planId}">Save Features</button>
              </div>
            </td>
            <td><span class="badge ${p.isActive ? 'badge-ok' : 'badge-danger'}">${p.isActive ? 'ACTIVE' : 'INACTIVE'}</span></td>
            <td><button class="btn btn-sm btn-secondary" data-plan-toggle="${p.planId}" data-plan-next="${!p.isActive}">${p.isActive ? 'Disable' : 'Enable'}</button></td>
          </tr>`
        )
        .join('');

      els.auditBody.innerHTML = (auditRes.auditLogs || [])
        .map(
          (a) => `<tr>
            <td>${escapeHtml(a.createdAt)}</td>
            <td>${escapeHtml(a.restaurantName || (a.restaurantId ? `#${a.restaurantId}` : 'Platform'))}</td>
            <td>${escapeHtml(a.actorEmail || 'System')}</td>
            <td><strong>${escapeHtml(a.action)}</strong></td>
            <td>${escapeHtml(a.entityType)} ${escapeHtml(a.entityId || '')}</td>
            <td><small>${escapeHtml(a.metadataJson || '')}</small></td>
          </tr>`
        )
        .join('');

      await loadRestaurantsList();
      if (reqGen === state.generation) {
        els.workspace.classList.remove('hidden');
      }
    } catch (err) {
      if (reqGen === state.generation) {
        resetAdminDom();
        els.workspace.classList.add('hidden');
        showToast(err.message, true);
      }
    }
  }

  function applyAuthUi() {
    const signedIn = Boolean(state.accessToken && state.user);
    resetAdminDom();
    els.loginPanel.classList.toggle('hidden', signedIn);
    els.workspace.classList.add('hidden');
    els.logoutBtn.classList.toggle('hidden', !signedIn);
    els.refreshBtn.disabled = !signedIn;
    if (signedIn) {
      els.userChip.textContent = `${state.user.name || state.user.email} (SUPER_ADMIN)`;
      els.userChip.classList.remove('hidden');
      refreshConsole();
    } else {
      els.userChip.classList.add('hidden');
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
      state.user = { name: data.user?.name, email: data.user?.email };
      sessionStorage.setItem('admAccessToken', state.accessToken);
      sessionStorage.setItem('admUser', JSON.stringify(state.user));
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

  els.refreshBtn.addEventListener('click', () => { if (!state.planBusy) refreshConsole(); });
  els.restFilterForm.addEventListener('submit', (e) => {
    e.preventDefault();
    loadRestaurantsList().catch((err) => showToast(err.message, true));
  });

  els.restaurantsBody.addEventListener('click', async (e) => {
    const viewId = e.target.getAttribute('data-rest-view');
    const restId = e.target.getAttribute('data-rest-id');
    const nextStatus = e.target.getAttribute('data-rest-status');
    try {
      if (viewId) {
        const res = await api(`/platform/restaurants/${Number(viewId)}`);
        const r = res.restaurant || {};
        els.restaurantDetailBox.innerHTML = `<strong>${escapeHtml(r.restaurantName)}</strong> (${escapeHtml(r.slug)}) • Status: <strong>${escapeHtml(r.status)}</strong> • Tax: ${escapeHtml(r.taxRatePercent)}% • Gross Revenue: ${escapeHtml(r.currency)} ${escapeHtml(r.grossRevenue)} • Collected: ${escapeHtml(r.currency)} ${escapeHtml(r.collectedPayments)}`;
        els.restaurantDetailBox.classList.remove('hidden');
      } else if (restId && nextStatus) {
        await api(`/platform/restaurants/${Number(restId)}/status`, {
          method: 'PATCH',
          body: JSON.stringify({
            status: nextStatus,
            reason: nextStatus === 'SUSPENDED' ? 'Suspended from Super Admin console' : 'Reactivated from Super Admin console',
          }),
        });
        showToast(`Restaurant #${restId} updated to ${nextStatus}`);
        await refreshConsole();
      }
    } catch (err) {
      showToast(err.message, true);
    }
  });

  async function runPlanAction(button, action, success) {
    if (state.planBusy || !state.accessToken) return;
    const attempt = state.authAttempt;
    const token = state.accessToken;
    const current = () => state.authAttempt === attempt && state.accessToken === token;
    state.planBusy = true;
    const buttons = [...els.createPlanForm.querySelectorAll('button'), ...els.plansBody.querySelectorAll('button')];
    const old = buttons.map(b => [b, b.disabled]);
    buttons.forEach(b => { b.disabled = true; });
    const label = button.textContent;
    button.textContent = 'Saving...';
    showPlanFeedback('Saving plan changes...', 'pending');
    try {
      await action();
      if (!current()) return;
      showPlanFeedback(success, 'success');
      await refreshConsole();
    } catch (err) {
      if (current()) showPlanFeedback(err.message || 'Plan request failed.', 'error');
    } finally {
      // Always restore the original DOM buttons; refresh may have replaced the table.
      old.forEach(([b, disabled]) => { b.disabled = disabled; });
      button.textContent = label;
      if (current()) state.planBusy = false;
    }
  }

  const newInventory = document.getElementById('planInventoryInput');
  const newReports = document.getElementById('planReportsInput');
  newReports.addEventListener('change', () => { if (newReports.checked) newInventory.checked = true; });
  newInventory.addEventListener('change', () => { if (!newInventory.checked) newReports.checked = false; });

  els.createPlanForm.addEventListener('submit', (e) => {
    e.preventDefault();
    const button = els.createPlanForm.querySelector('button[type="submit"]');
    const token = state.accessToken;
    return runPlanAction(button, async () => {
      await api('/platform/plans', {
        method: 'POST',
        body: JSON.stringify({
          planCode: document.getElementById('planCodeInput').value,
          planName: document.getElementById('planNameInput').value,
          price: document.getElementById('planPriceInput').value,
          billingCycle: document.getElementById('planCycleSelect').value,
          maxEmployees: Number(document.getElementById('planEmpInput').value),
          maxTables: Number(document.getElementById('planTblInput').value),
          maxMenuItems: Number(document.getElementById('planMenuInput').value),
          features: featureValues(newInventory.checked, newReports.checked),
        }),
      });
      if (state.accessToken === token) els.createPlanForm.reset();
    }, 'Platform plan created.');
  });

  els.plansBody.addEventListener('change', (e) => {
    const input = e.target;
    const row = input.closest('tr');
    if (!row) return;
    const inventory = row.querySelector('[data-feature-inventory]');
    const reports = row.querySelector('[data-feature-reports]');
    if (!inventory || !reports) return;
    if (input === reports && reports.checked) inventory.checked = true;
    if (input === inventory && !inventory.checked) reports.checked = false;
  });

  els.plansBody.addEventListener('click', (e) => {
    const button = e.target.closest('button');
    if (!button) return;
    const saveId = button.getAttribute('data-feature-save');
    const toggleId = button.getAttribute('data-plan-toggle');
    const planId = saveId || toggleId;
    if (!planId || state.planBusy) return;
    const p = state.plans.find(item => String(item.planId) === planId);
    if (!p) return;
    let body;
    let message;
    if (saveId) {
      const row = button.closest('tr');
      const inventory = row.querySelector('[data-feature-inventory]').checked;
      const reports = row.querySelector('[data-feature-reports]').checked;
      if (!window.confirm('Apply feature changes to ' + p.planName + '? All subscribers on this plan will be affected.')) return;
      body = { features: featureValues(inventory, reports, p.features || {}) };
      message = 'Features saved for ' + p.planName + '.';
    } else {
      const isActive = button.getAttribute('data-plan-next') === 'true';
      body = { isActive };
      message = 'Plan ' + p.planName + (isActive ? ' enabled.' : ' disabled.');
    }
    return runPlanAction(button, () => api('/platform/plans/' + encodeURIComponent(planId), {
      method: 'PATCH', body: JSON.stringify(body),
    }), message);
  });

  applyAuthUi();
})();
