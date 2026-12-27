(() => {
  const state = {
    accessToken: sessionStorage.getItem('subAccessToken') || '',
    user: JSON.parse(sessionStorage.getItem('subUser') || 'null'),
    memberships: JSON.parse(sessionStorage.getItem('subMemberships') || '[]'),
    generation: 0,
    authAttempt: 0,
    pendingAction: null,
    loading: false,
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
    toastBanner: document.getElementById('toastBanner'),
    toastMessage: document.getElementById('toastMessage'),
    currentFeedback: document.getElementById('currentActionFeedback'),
    planFeedback: document.getElementById('planActionFeedback'),
    subStatusBadge: document.getElementById('subStatusBadge'),
    currentPlanTitle: document.getElementById('currentPlanTitle'),
    currentPlanMeta: document.getElementById('currentPlanMeta'),
    renewBtn: document.getElementById('renewBtn'),
    cancelBtn: document.getElementById('cancelBtn'),
    usageGrid: document.getElementById('usageGrid'),
    featuresRow: document.getElementById('featuresRow'),
    plansGrid: document.getElementById('plansGrid'),
    historyBody: document.getElementById('historyBody'),
  };

  function escapeHtml(str) {
    return String(str ?? '')
      .replace(/&/g, '&amp;')
      .replace(/</g, '&lt;')
      .replace(/>/g, '&gt;')
      .replace(/"/g, '&quot;');
  }

  function showToast(msg, isError = false) {
    els.toastMessage.textContent = msg;
    els.toastBanner.className = isError ? 'toast error' : 'toast';
    els.toastBanner.classList.remove('hidden');
  }

  document.getElementById('toastDismiss').addEventListener('click', () => {
    els.toastBanner.classList.add('hidden');
  });

  function showFeedback(el, msg, kind) {
    el.textContent = msg;
    el.className = 'action-feedback ' + kind;
  }

  function clearFeedback(el) {
    el.textContent = '';
    el.classList.add('hidden');
  }

  function quotaMismatches(usage, limits) {
    const pairs = [
      ['Employees', 'employeesUsed', 'maxEmployees'],
      ['Dining tables', 'tablesUsed', 'maxTables'],
      ['Menu items', 'menuItemsUsed', 'maxMenuItems'],
    ];
    return pairs.filter(([, used, max]) =>
      Number.isFinite(usage[used]) && Number.isFinite(limits[max]) &&
      usage[used] > limits[max])
      .map(([label, used, max]) => label + ': ' + usage[used] + ' / ' + limits[max]);
  }

  function resetSubDom() {
    state.generation += 1;
    els.usageGrid.innerHTML = '';
    els.featuresRow.innerHTML = '';
    els.plansGrid.innerHTML = '';
    els.historyBody.innerHTML = '';
  }

  async function api(path, options = {}) {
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
      const err = new Error(data?.error?.message || `Request failed (${resp.status})`);
      err.code = data?.error?.code;
      err.status = resp.status;
      throw err;
    }
    return data;
  }

  function renderUsageCard(label, used, max) {
    const pct = max > 0 ? Math.min(100, Math.round((used / max) * 100)) : 0;
    const isFull = used >= max;
    return `<div class="usage-card">
      <div class="usage-head"><span>${escapeHtml(label)}</span><span>${used} / ${max}</span></div>
      <div class="progress-track"><div class="progress-fill ${isFull ? 'full' : ''}" style="width:${pct}%"></div></div>
    </div>`;
  }

  function renderOverview(data) {
    const sub = data.subscription || {};
    const usage = sub.usage || {};
    const plans = data.availablePlans || [];
    const history = data.history || [];

    els.subStatusBadge.textContent = sub.isExpired ? 'EXPIRED (FREE FALLBACK)' : sub.status || 'ACTIVE';
    els.subStatusBadge.className =
      sub.isExpired || sub.status === 'CANCELLED' ? 'badge danger' : 'badge';

    els.currentPlanTitle.textContent = `${sub.planName || 'Free'} (${sub.planCode || 'FREE'})`;
    const expiryText = sub.endDate
      ? `Expires: ${sub.endDate}${sub.daysRemaining !== null ? ` (${sub.daysRemaining}d remaining)` : ''}`
      : 'No expiry (Forever Free)';
    els.currentPlanMeta.textContent = `Cycle: ${sub.billingCycle} • Price: ${sub.price} • Effective Plan: ${sub.effectivePlanCode} • ${expiryText}`;

    const isPaid = sub.billingCycle && sub.billingCycle !== 'FREE';
    els.renewBtn.classList.toggle('hidden', !isPaid);
    els.cancelBtn.classList.toggle('hidden', !isPaid || sub.isExpired || sub.status === 'CANCELLED');

    els.usageGrid.innerHTML = [
      renderUsageCard('Employees', usage.employeesUsed || 0, usage.maxEmployees || 5),
      renderUsageCard('Dining Tables', usage.tablesUsed || 0, usage.maxTables || 10),
      renderUsageCard('Menu Items', usage.menuItemsUsed || 0, usage.maxMenuItems || 50),
    ].join('');

    const feats = sub.features || {};
    els.featuresRow.innerHTML = [
      ['QR ordering', true, '/customer/'], ['Kitchen KDS', true, '/kitchen/'],
      ['Waiter', true, '/waiter/'], ['POS billing', true, '/cashier/'],
      ['Inventory, suppliers & purchase orders', feats.inventory === true, '/inventory/'],
      ['Advanced reports', feats.reports === true, '/reports/'],
    ].map(([label, enabled, href]) => enabled
      ? `<a class="feature-pill included" href="${href}">✓ ${escapeHtml(label)}</a>`
      : `<span class="feature-pill locked">Locked · ${escapeHtml(label)}</span>`).join('');

    els.plansGrid.innerHTML = plans
      .map((p) => {
        const isCurrent = p.planCode === sub.effectivePlanCode && !sub.isExpired;
        const lim = p.limits || {};
        const mismatches = isCurrent ? [] : quotaMismatches(usage, lim);
        const warning = mismatches.length
          ? '<div class="plan-warning">Current usage exceeds this plan: ' +
            escapeHtml(mismatches.join('; ')) +
            '. Reduce usage before switching. <a href="/owner/">Manage workspace</a></div>'
          : '';
        return `<div class="plan-card ${isCurrent ? 'active-plan' : ''}">
          <div><strong>${escapeHtml(p.planName)}</strong> (${escapeHtml(p.planCode)})</div>
          <div class="plan-price">${escapeHtml(p.price)} <small class="muted">/ ${escapeHtml(p.billingCycle)}</small></div>
          <ul class="plan-list">
            <li>Up to ${lim.maxEmployees} Employees</li>
            <li>Up to ${lim.maxTables} Dining Tables</li>
            <li>Up to ${lim.maxMenuItems} Menu Items</li>
          </ul>
          <ul class="plan-feature-list">
            <li>✓ QR ordering, KDS, waiter &amp; POS</li>
            <li class="${p.features?.inventory === true ? 'included' : 'locked'}">${p.features?.inventory === true ? '✓' : 'Locked ·'} Inventory, suppliers &amp; POs</li>
            <li class="${p.features?.reports === true ? 'included' : 'locked'}">${p.features?.reports === true ? '✓' : 'Locked ·'} Advanced reports</li>
          </ul>
          ${warning}
          <button type="button" class="btn ${isCurrent ? 'btn-secondary' : 'btn-primary'}" data-select-plan="${escapeHtml(p.planCode)}" ${isCurrent ? 'disabled' : ''}>
            ${isCurrent ? 'Current Plan' : `Switch to ${escapeHtml(p.planCode)}`}
          </button>
          <div class="action-feedback hidden" role="status" aria-live="polite"></div>
        </div>`;
      })
      .join('');

    els.historyBody.innerHTML = history.length
      ? history
          .map(
            (h) => `<tr>
              <td>#${h.subscriptionId}</td>
              <td>${escapeHtml(h.planName)} (${escapeHtml(h.planCode)})</td>
              <td>${escapeHtml(h.billingCycle)}</td>
              <td>${escapeHtml(h.price)}</td>
              <td>${escapeHtml(h.status)}</td>
              <td>${escapeHtml(h.startDate)}</td>
              <td>${escapeHtml(h.endDate || '—')}</td>
            </tr>`
          )
          .join('')
      : '<tr><td colspan="7" class="muted">No subscription records</td></tr>';
  }

  async function loadCurrent() {
    const reqGen = ++state.generation;
    state.loading = true;
    try {
      const data = await api('/subscriptions/current');
      if (reqGen !== state.generation) return;
      renderOverview(data);
      els.workspace.classList.remove('hidden');
    } catch (err) {
      if (reqGen === state.generation) {
        resetSubDom();
        state.loading = false;
        els.workspace.classList.add('hidden');
        showToast(err.message, true);
      }
    } finally {
      if (reqGen === state.generation || !state.accessToken) state.loading = false;
    }
  }

  function applyAuthUi() {
    const signedIn = Boolean(state.accessToken && state.user);
    if (state.pendingAction?.restore) state.pendingAction.restore();
    state.pendingAction = null;
    clearFeedback(els.currentFeedback);
    clearFeedback(els.planFeedback);
    els.toastBanner.classList.add('hidden');
    resetSubDom();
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
            sessionStorage.setItem('subUser', JSON.stringify(state.user));
            applyAuthUi();
          },
        });
      }
      loadCurrent();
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
      sessionStorage.setItem('subAccessToken', state.accessToken);
      sessionStorage.setItem('subUser', JSON.stringify(state.user));
      sessionStorage.setItem('subMemberships', JSON.stringify(state.memberships));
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

  els.refreshBtn.addEventListener('click', () => {
    if (!state.pendingAction) loadCurrent();
  });

  async function runSubscriptionAction({ button, path, body, pendingText, successText, feedback, resultFeedback }) {
    if (state.pendingAction || !state.accessToken || !state.user?.restaurantId) return;
    if (state.loading) {
      showFeedback(feedback, 'Refreshing current plan. Please try again in a moment.', 'pending');
      return;
    }
    const request = { restaurantId: state.user.restaurantId, authAttempt: state.authAttempt };
    state.pendingAction = request;
    const isCurrent = () => state.pendingAction === request &&
      state.user?.restaurantId === request.restaurantId && state.authAttempt === request.authAttempt;
    const buttons = [els.renewBtn, els.cancelBtn, els.refreshBtn, ...els.plansGrid.querySelectorAll('button[data-select-plan]')];
    const original = buttons.map((b) => [b, b.disabled]);
    const label = button.textContent;
    request.restore = () => {
      original.forEach(([b, disabled]) => { b.disabled = disabled; });
      button.textContent = label;
    };
    buttons.forEach((b) => { b.disabled = true; });
    button.textContent = pendingText;
    clearFeedback(els.planFeedback);
    clearFeedback(els.currentFeedback);
    els.plansGrid.querySelectorAll('.action-feedback').forEach(clearFeedback);
    showFeedback(feedback, pendingText, 'pending');
    els.toastBanner.classList.add('hidden');

    try {
      await api(path, { method: 'POST', body: JSON.stringify(body) });
      if (!isCurrent()) return;
      showFeedback(resultFeedback, successText, 'success');
      showToast(successText);
      await loadCurrent();
    } catch (err) {
      if (!isCurrent()) return;
      const message = err.status === 401
        ? 'Session expired. Sign out and sign in again.'
        : err.message || 'Request failed. Please try again.';
      showFeedback(feedback, message, 'error');
      showToast(message, true);
    } finally {
      if (isCurrent()) {
        state.pendingAction = null;
        request.restore();
      }
    }
  }

  els.plansGrid.addEventListener('click', (e) => {
    const button = e.target.closest('button[data-select-plan]');
    if (!button || button.disabled || !els.plansGrid.contains(button)) return;
    const planCode = button.getAttribute('data-select-plan');
    if (!planCode) return;
    return runSubscriptionAction({
      button,
      path: '/subscriptions/upgrade',
      body: { planCode },
      pendingText: 'Switching plan...',
      successText: `Switched workspace plan to ${planCode}`,
      feedback: button.closest('.plan-card').querySelector('.action-feedback'),
      resultFeedback: els.planFeedback,
    });
  });

  els.renewBtn.addEventListener('click', () => runSubscriptionAction({
    button: els.renewBtn,
    path: '/subscriptions/renew',
    body: {},
    pendingText: 'Renewing...',
    successText: 'Paid subscription renewed.',
    feedback: els.currentFeedback,
    resultFeedback: els.currentFeedback,
  }));

  els.cancelBtn.addEventListener('click', () => runSubscriptionAction({
    button: els.cancelBtn,
    path: '/subscriptions/cancel',
    body: {},
    pendingText: 'Cancelling...',
    successText: 'Subscription cancelled and reverted to Free plan.',
    feedback: els.currentFeedback,
    resultFeedback: els.currentFeedback,
  }));

  applyAuthUi();
})();
