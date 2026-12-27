(() => {
  const state = {
    accessToken: sessionStorage.getItem('invAccessToken') || '',
    user: JSON.parse(sessionStorage.getItem('invUser') || 'null'),
    memberships: JSON.parse(sessionStorage.getItem('invMemberships') || '[]'),
    ingredients: [],
    menuItems: [],
    suppliers: [],
    purchaseOrders: [],
    transactions: [],
    deductionStage: 'ACCEPTED',
    refreshGeneration: 0,
    recipeGeneration: 0,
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
    refreshAllBtn: document.getElementById('refreshAllBtn'),
    logoutBtn: document.getElementById('logoutBtn'),
    toastBanner: document.getElementById('toastBanner'),
    featureLock: document.getElementById('featureLock'),
    statTotalIngredients: document.getElementById('statTotalIngredients'),
    statLowStock: document.getElementById('statLowStock'),
    statOpenPos: document.getElementById('statOpenPos'),
    deductionStageSelect: document.getElementById('deductionStageSelect'),
    savePolicyBtn: document.getElementById('savePolicyBtn'),
    lowStockFilterChk: document.getElementById('lowStockFilterChk'),
    ingredientSearch: document.getElementById('ingredientSearch'),
    ingredientsTableBody: document.getElementById('ingredientsTableBody'),
    createIngredientForm: document.getElementById('createIngredientForm'),
    adjustStockForm: document.getElementById('adjustStockForm'),
    adjIngredientSelect: document.getElementById('adjIngredientSelect'),
    recipeMenuItemSelect: document.getElementById('recipeMenuItemSelect'),
    recipeIngSelect: document.getElementById('recipeIngSelect'),
    recipeQtyInput: document.getElementById('recipeQtyInput'),
    addRecipeEntryBtn: document.getElementById('addRecipeEntryBtn'),
    recipeTableBody: document.getElementById('recipeTableBody'),
    createSupplierForm: document.getElementById('createSupplierForm'),
    createPoForm: document.getElementById('createPoForm'),
    poSupplierSelect: document.getElementById('poSupplierSelect'),
    poIngSelect: document.getElementById('poIngSelect'),
    poTableBody: document.getElementById('poTableBody'),
    txTypeFilter: document.getElementById('txTypeFilter'),
    txTableBody: document.getElementById('txTableBody'),
  };

  function showToast(msg, isError = false) {
    els.toastBanner.textContent = msg;
    els.toastBanner.className = isError ? 'toast error' : 'toast';
    els.toastBanner.classList.remove('hidden');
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

  function populateIngredientSelectors() {
    const opts = state.ingredients
      .filter((i) => i.isActive)
      .map((i) => `<option value="${i.ingredientId}">${escapeHtml(i.name)} (${escapeHtml(i.unit)})</option>`)
      .join('');
    els.adjIngredientSelect.innerHTML = opts || '<option value="">No ingredients</option>';
    els.recipeIngSelect.innerHTML = opts || '<option value="">No ingredients</option>';
    els.poIngSelect.innerHTML = opts || '<option value="">No ingredients</option>';
  }

  function populateSupplierSelector() {
    els.poSupplierSelect.innerHTML = state.suppliers.length
      ? state.suppliers.map((s) => `<option value="${s.supplierId}">${escapeHtml(s.name)}</option>`).join('')
      : '<option value="">Add supplier first</option>';
  }

  function escapeHtml(str) {
    return String(str ?? '')
      .replace(/&/g, '&amp;')
      .replace(/</g, '&lt;')
      .replace(/>/g, '&gt;')
      .replace(/"/g, '&quot;');
  }

  function renderIngredients() {
    const q = els.ingredientSearch.value.trim().toLowerCase();
    const lowOnly = els.lowStockFilterChk.checked;
    const filtered = state.ingredients.filter((i) => {
      if (lowOnly && !i.isLowStock) return false;
      if (q && !i.name.toLowerCase().includes(q) && !(i.category || '').toLowerCase().includes(q)) {
        return false;
      }
      return true;
    });

    els.ingredientsTableBody.innerHTML = filtered.length
      ? filtered
          .map((i) => {
            const statusBadge = !i.isActive
              ? '<span class="badge badge-danger">INACTIVE</span>'
              : i.isLowStock
              ? '<span class="badge badge-warn">LOW STOCK</span>'
              : '<span class="badge badge-ok">HEALTHY</span>';
            return `<tr>
              <td><strong>${escapeHtml(i.name)}</strong></td>
              <td>${escapeHtml(i.category || '—')}</td>
              <td>${escapeHtml(i.currentQuantity)} ${escapeHtml(i.unit)}</td>
              <td>${escapeHtml(i.lowStockThreshold)} ${escapeHtml(i.unit)}</td>
              <td>${statusBadge}</td>
            </tr>`;
          })
          .join('')
      : '<tr><td colspan="5" class="muted">No matching ingredients</td></tr>';
  }

  function renderPurchaseOrders() {
    els.poTableBody.innerHTML = state.purchaseOrders.length
      ? state.purchaseOrders
          .map((po) => {
            const itemsSummary = (po.items || [])
              .map((it) => `${escapeHtml(it.ingredientName)} × ${escapeHtml(it.quantity)} ${escapeHtml(it.unit)}`)
              .join(', ');
            const badgeClass =
              po.status === 'RECEIVED'
                ? 'badge-ok'
                : po.status === 'CANCELLED'
                ? 'badge-danger'
                : 'badge-warn';
            const canAct = po.status === 'DRAFT' || po.status === 'ORDERED';
            const actions = canAct
              ? `<button class="btn btn-sm btn-success" data-receive-po="${po.purchaseOrderId}">Receive</button>
                 <button class="btn btn-sm btn-danger" data-cancel-po="${po.purchaseOrderId}">Cancel</button>`
              : '—';
            return `<tr>
              <td>#${po.purchaseOrderId}</td>
              <td>${escapeHtml(po.supplierName)}</td>
              <td>${itemsSummary}</td>
              <td>${escapeHtml(po.totalAmount)}</td>
              <td><span class="badge ${badgeClass}">${escapeHtml(po.status)}</span></td>
              <td>${actions}</td>
            </tr>`;
          })
          .join('')
      : '<tr><td colspan="6" class="muted">No purchase orders yet</td></tr>';
  }

  function renderTransactions() {
    const typeFilter = els.txTypeFilter.value;
    const rows = state.transactions.filter((t) => !typeFilter || t.transactionType === typeFilter);
    els.txTableBody.innerHTML = rows.length
      ? rows
          .map((t) => {
            const ref = t.referenceType
              ? `${escapeHtml(t.referenceType)}${t.referenceId ? ` #${t.referenceId}` : ''}`
              : '—';
            return `<tr>
              <td>${escapeHtml(t.createdAt)}</td>
              <td>${escapeHtml(t.ingredientName)}</td>
              <td><span class="badge badge-ok">${escapeHtml(t.transactionType)}</span></td>
              <td>${escapeHtml(t.quantityDelta)} ${escapeHtml(t.unit)}</td>
              <td>${ref}</td>
              <td>${escapeHtml(t.notes || '—')}</td>
            </tr>`;
          })
          .join('')
      : '<tr><td colspan="6" class="muted">No stock movements recorded</td></tr>';
  }

  function resetWorkspaceData() {
    state.refreshGeneration += 1;
    state.recipeGeneration += 1;
    state.ingredients = [];
    state.menuItems = [];
    state.suppliers = [];
    state.purchaseOrders = [];
    state.transactions = [];
    state.deductionStage = 'ACCEPTED';
    els.statTotalIngredients.textContent = '0';
    els.statLowStock.textContent = '0';
    els.statOpenPos.textContent = '0';
    els.deductionStageSelect.value = 'ACCEPTED';
    els.ingredientsTableBody.innerHTML = '';
    els.recipeTableBody.innerHTML = '';
    els.poTableBody.innerHTML = '';
    els.txTableBody.innerHTML = '';
    els.recipeMenuItemSelect.innerHTML = '<option value="">No menu items</option>';
    populateIngredientSelectors();
    populateSupplierSelector();
  }

  async function loadRecipeForSelectedMenuItem() {
    const itemId = Number(els.recipeMenuItemSelect.value);
    const reqGen = ++state.recipeGeneration;
    els.recipeTableBody.innerHTML = '<tr><td colspan="4" class="muted">Loading recipe...</td></tr>';
    if (!itemId) {
      els.recipeTableBody.innerHTML = '<tr><td colspan="4" class="muted">Select a menu item</td></tr>';
      return;
    }
    try {
      const data = await api(`/inventory/recipes/${itemId}`);
      if (reqGen !== state.recipeGeneration || Number(els.recipeMenuItemSelect.value) !== itemId) {
        return;
      }
      const list = data.ingredients || [];
      els.recipeTableBody.innerHTML = list.length
        ? list
            .map(
              (r) => `<tr>
                <td>${escapeHtml(r.ingredientName)}</td>
                <td>${escapeHtml(r.quantityRequired)} ${escapeHtml(r.unit)}</td>
                <td>${escapeHtml(r.currentQuantity)} ${escapeHtml(r.unit)}</td>
                <td><button class="btn btn-sm btn-danger" data-del-recipe="${r.ingredientId}" data-recipe-item="${itemId}">Remove</button></td>
              </tr>`
            )
            .join('')
        : '<tr><td colspan="4" class="muted">No recipe ingredients mapped yet</td></tr>';
    } catch (err) {
      if (reqGen === state.recipeGeneration) {
        els.recipeTableBody.innerHTML = '<tr><td colspan="4" class="muted">Unable to load recipe</td></tr>';
        showToast(err.message, true);
      }
    }
  }

  async function refreshAll() {
    const reqGen = ++state.refreshGeneration;
    const reqHeaders =
      state.user && state.user.restaurantId
        ? { 'X-Restaurant-Id': String(state.user.restaurantId) }
        : {};
    try {
      const [overview, menuData] = await Promise.all([
        api('/inventory', { headers: reqHeaders }),
        api('/menu', { headers: reqHeaders }).catch(() => ({ categories: [] })),
      ]);
      if (reqGen !== state.refreshGeneration) {
        return;
      }
      state.deductionStage = overview.deductionStage || 'ACCEPTED';
      state.ingredients = overview.ingredients || [];
      state.suppliers = overview.suppliers || [];
      state.purchaseOrders = overview.purchaseOrders || [];
      state.transactions = overview.recentTransactions || [];

      const flatItems = [];
      for (const cat of menuData.categories || []) {
        for (const item of cat.items || []) {
          flatItems.push({ itemId: item.itemId, name: `${cat.name}: ${item.name}` });
        }
      }
      state.menuItems = flatItems;

      const prevSelected = els.recipeMenuItemSelect.value;
      els.recipeMenuItemSelect.innerHTML = flatItems.length
        ? flatItems.map((m) => `<option value="${m.itemId}">${escapeHtml(m.name)}</option>`).join('')
        : '<option value="">No menu items</option>';
      if (prevSelected && flatItems.some((m) => String(m.itemId) === prevSelected)) {
        els.recipeMenuItemSelect.value = prevSelected;
      }

      els.statTotalIngredients.textContent = String(
        state.ingredients.filter((i) => i.isActive).length
      );
      els.statLowStock.textContent = String((overview.lowStockIngredients || []).length);
      els.statOpenPos.textContent = String(
        state.purchaseOrders.filter((p) => p.status === 'DRAFT' || p.status === 'ORDERED').length
      );
      els.deductionStageSelect.value = state.deductionStage;

      populateIngredientSelectors();
      populateSupplierSelector();
      renderIngredients();
      renderPurchaseOrders();
      renderTransactions();
      els.featureLock.classList.add('hidden');
      els.toastBanner.classList.add('hidden');
      els.workspace.classList.remove('hidden');
      await loadRecipeForSelectedMenuItem();
    } catch (err) {
      if (reqGen === state.refreshGeneration) {
        resetWorkspaceData();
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
    resetWorkspaceData();
    els.loginPanel.classList.toggle('hidden', signedIn);
    els.workspace.classList.add('hidden');
    els.logoutBtn.classList.toggle('hidden', !signedIn);
    els.refreshAllBtn.disabled = !signedIn;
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
            sessionStorage.setItem('invUser', JSON.stringify(state.user));
            applyAuthUi();
          },
        });
      }
      refreshAll();
    } else {
      els.restaurantBadge.textContent = 'Not signed in';
      els.userChip.classList.add('hidden');
      if (els.workspaceSwitcher) els.workspaceSwitcher.classList.add('hidden');
    }
  }

  els.loginForm.addEventListener('submit', async (e) => {
    e.preventDefault();
    els.loginError.classList.add('hidden');
    try {
      const data = await api('/auth/login', {
        method: 'POST',
        body: JSON.stringify({
          email: els.emailInput.value.trim(),
          password: els.passwordInput.value,
        }),
      });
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
      sessionStorage.setItem('invAccessToken', state.accessToken);
      sessionStorage.setItem('invUser', JSON.stringify(state.user));
      sessionStorage.setItem('invMemberships', JSON.stringify(state.memberships));
      applyAuthUi();
    } catch (err) {
      els.loginError.textContent = err.message;
      els.loginError.classList.remove('hidden');
    }
  });

  els.logoutBtn.addEventListener('click', () => {
    state.accessToken = '';
    state.user = null;
    sessionStorage.clear();
    applyAuthUi();
  });

  els.refreshAllBtn.addEventListener('click', refreshAll);
  els.lowStockFilterChk.addEventListener('change', renderIngredients);
  els.ingredientSearch.addEventListener('input', renderIngredients);
  els.txTypeFilter.addEventListener('change', renderTransactions);
  els.recipeMenuItemSelect.addEventListener('change', loadRecipeForSelectedMenuItem);

  els.savePolicyBtn.addEventListener('click', async () => {
    try {
      await api('/inventory/settings', {
        method: 'PATCH',
        body: JSON.stringify({ deductionStage: els.deductionStageSelect.value }),
      });
      showToast('Auto-deduction stage updated');
    } catch (err) {
      showToast(err.message, true);
    }
  });

  els.createIngredientForm.addEventListener('submit', async (e) => {
    e.preventDefault();
    try {
      await api('/inventory/ingredients', {
        method: 'POST',
        body: JSON.stringify({
          name: document.getElementById('ingNameInput').value,
          category: document.getElementById('ingCategoryInput').value || null,
          unit: document.getElementById('ingUnitInput').value,
          currentQuantity: document.getElementById('ingQtyInput').value,
          lowStockThreshold: document.getElementById('ingThreshInput').value,
        }),
      });
      els.createIngredientForm.reset();
      showToast('Ingredient created');
      await refreshAll();
    } catch (err) {
      showToast(err.message, true);
    }
  });

  els.adjustStockForm.addEventListener('submit', async (e) => {
    e.preventDefault();
    try {
      const txType = document.getElementById('adjTypeSelect').value;
      const rawVal = document.getElementById('adjDeltaInput').value.trim();
      const payload = {
        ingredientId: Number(els.adjIngredientSelect.value),
        transactionType: txType,
        notes: document.getElementById('adjNotesInput').value.trim() || null,
      };
      if (txType === 'ADJUSTMENT') {
        payload.quantityDelta = rawVal;
      } else {
        payload.quantity = rawVal.replace(/^-/, '');
      }
      await api('/inventory/transactions', {
        method: 'POST',
        body: JSON.stringify(payload),
      });
      els.adjustStockForm.reset();
      showToast('Stock transaction recorded');
      await refreshAll();
    } catch (err) {
      showToast(err.message, true);
    }
  });

  els.addRecipeEntryBtn.addEventListener('click', async () => {
    try {
      await api('/inventory/recipes', {
        method: 'POST',
        body: JSON.stringify({
          menuItemId: Number(els.recipeMenuItemSelect.value),
          ingredientId: Number(els.recipeIngSelect.value),
          quantityRequired: els.recipeQtyInput.value,
        }),
      });
      els.recipeQtyInput.value = '';
      showToast('Recipe line saved');
      await loadRecipeForSelectedMenuItem();
    } catch (err) {
      showToast(err.message, true);
    }
  });

  els.recipeTableBody.addEventListener('click', async (e) => {
    const ingId = e.target.getAttribute('data-del-recipe');
    const recipeItemId = e.target.getAttribute('data-recipe-item');
    if (!ingId || !recipeItemId) return;
    try {
      await api(`/inventory/recipes/${Number(recipeItemId)}/${Number(ingId)}`, {
        method: 'DELETE',
      });
      showToast('Recipe line removed');
      await loadRecipeForSelectedMenuItem();
    } catch (err) {
      showToast(err.message, true);
    }
  });

  els.createSupplierForm.addEventListener('submit', async (e) => {
    e.preventDefault();
    try {
      await api('/inventory/suppliers', {
        method: 'POST',
        body: JSON.stringify({
          name: document.getElementById('supNameInput').value,
          phone: document.getElementById('supPhoneInput').value || null,
          email: document.getElementById('supEmailInput').value || null,
          address: document.getElementById('supAddrInput').value || null,
        }),
      });
      els.createSupplierForm.reset();
      showToast('Supplier created');
      await refreshAll();
    } catch (err) {
      showToast(err.message, true);
    }
  });

  els.createPoForm.addEventListener('submit', async (e) => {
    e.preventDefault();
    try {
      await api('/inventory/purchase-orders', {
        method: 'POST',
        body: JSON.stringify({
          supplierId: Number(els.poSupplierSelect.value),
          status: 'ORDERED',
          items: [
            {
              ingredientId: Number(els.poIngSelect.value),
              quantity: document.getElementById('poQtyInput').value,
              unitCost: document.getElementById('poCostInput').value,
            },
          ],
        }),
      });
      els.createPoForm.reset();
      showToast('Purchase order submitted');
      await refreshAll();
    } catch (err) {
      showToast(err.message, true);
    }
  });

  els.poTableBody.addEventListener('click', async (e) => {
    const recId = e.target.getAttribute('data-receive-po');
    const cancelId = e.target.getAttribute('data-cancel-po');
    try {
      if (recId) {
        await api(`/inventory/purchase-orders/${Number(recId)}/receive`, { method: 'POST' });
        showToast(`Purchase order #${recId} received into stock`);
        await refreshAll();
      } else if (cancelId) {
        await api(`/inventory/purchase-orders/${Number(cancelId)}/cancel`, { method: 'POST' });
        showToast(`Purchase order #${cancelId} cancelled`);
        await refreshAll();
      }
    } catch (err) {
      showToast(err.message, true);
    }
  });

  applyAuthUi();
})();
