(() => {
  const state = {
    accessToken: sessionStorage.getItem('subAccessToken') || '',
    user: JSON.parse(sessionStorage.getItem('subUser') || 'null'),
    memberships: JSON.parse(sessionStorage.getItem('subMemberships') || '[]'),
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
    toastBanner: document.getElementById('toastBanner'),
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
    els.toastBanner.textContent = msg;
    els.toastBanner.className = isError ? 'toast error' : 'toast';
    els.toastBanner.classList.remove('hidden');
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
      throw new Error(data?.error?.message || `Request failed (${resp.status})`);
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
    els.featuresRow.innerHTML = Object.entries(feats)
      .filter(([, enabled]) => enabled)
      .map(([k]) => `<span class="feature-pill">✓ ${escapeHtml(k.replace(/_/g, ' '))}</span>`)
      .join('');

    els.plansGrid.innerHTML = plans
      .map((p) => {
        const isCurrent = p.planCode === sub.effectivePlanCode && !sub.isExpired;
        const lim = p.limits || {};
        return `<div class="plan-card ${isCurrent ? 'active-plan' : ''}">
          <div><strong>${escapeHtml(p.planName)}</strong> (${escapeHtml(p.planCode)})</div>
          <div class="plan-price">${escapeHtml(p.price)} <small class="muted">/ ${escapeHtml(p.billingCycle)}</small></div>
          <ul class="plan-list">
            <li>Up to ${lim.maxEmployees} Employees</li>
            <li>Up to ${lim.maxTables} Dining Tables</li>
            <li>Up to ${lim.maxMenuItems} Menu Items</li>
          </ul>
          <button class="btn ${isCurrent ? 'btn-secondary' : 'btn-primary'}" data-select-plan="${escapeHtml(p.planCode)}" ${isCurrent ? 'disabled' : ''}>
            ${isCurrent ? 'Current Plan' : `Switch to ${escapeHtml(p.planCode)}`}
          </button>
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
    try {
      const data = await api('/subscriptions/current');
      if (reqGen !== state.generation) return;
      renderOverview(data);
      els.workspace.classList.remove('hidden');
    } catch (err) {
      if (reqGen === state.generation) {
        resetSubDom();
        els.workspace.classList.add('hidden');
        showToast(err.message, true);
      }
    }
  }

  function applyAuthUi() {
    const signedIn = Boolean(state.accessToken && state.user);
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

  els.refreshBtn.addEventListener('click', loadCurrent);

  els.plansGrid.addEventListener('click', async (e) => {
    const planCode = e.target.getAttribute('data-select-plan');
    if (!planCode) return;
    const snapGen = state.generation;
    const snapRestId = state.user?.restaurantId;
    try {
      await api('/subscriptions/upgrade', {
        method: 'POST',
        body: JSON.stringify({ planCode }),
      });
      if (snapGen !== state.generation || state.user?.restaurantId !== snapRestId) return;
      showToast(`Switched workspace plan to ${planCode}`);
      await loadCurrent();
    } catch (err) {
      if (snapGen === state.generation && state.user?.restaurantId === snapRestId) {
        showToast(err.message, true);
      }
    }
  });

  els.renewBtn.addEventListener('click', async () => {
    const snapGen = state.generation;
    const snapRestId = state.user?.restaurantId;
    try {
      await api('/subscriptions/renew', { method: 'POST', body: JSON.stringify({}) });
      if (snapGen !== state.generation || state.user?.restaurantId !== snapRestId) return;
      showToast('Paid subscription renewed cleanly');
      await loadCurrent();
    } catch (err) {
      if (snapGen === state.generation && state.user?.restaurantId === snapRestId) {
        showToast(err.message, true);
      }
    }
  });

  els.cancelBtn.addEventListener('click', async () => {
    const snapGen = state.generation;
    const snapRestId = state.user?.restaurantId;
    try {
      await api('/subscriptions/cancel', { method: 'POST', body: JSON.stringify({}) });
      if (snapGen !== state.generation || state.user?.restaurantId !== snapRestId) return;
      showToast('Subscription cancelled and reverted to Free plan');
      await loadCurrent();
    } catch (err) {
      if (snapGen === state.generation && state.user?.restaurantId === snapRestId) {
        showToast(err.message, true);
      }
    }
  });

  applyAuthUi();
})();
