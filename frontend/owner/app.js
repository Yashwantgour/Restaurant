(() => {
  const fallbackEsc = (s) =>
    String(s ?? "")
      .replace(/&/g, "&amp;")
      .replace(/</g, "&lt;")
      .replace(/>/g, "&gt;")
      .replace(/"/g, "&quot;")
      .replace(/'/g, "&#39;");

  const esc = (s) =>
    window.WorkspacePortal && typeof window.WorkspacePortal.escapeHtml === "function"
      ? window.WorkspacePortal.escapeHtml(s)
      : fallbackEsc(s);

  const state = {
    accessToken: sessionStorage.getItem("owner_access_token") || "",
    refreshToken: sessionStorage.getItem("owner_refresh_token") || "",
    user: JSON.parse(sessionStorage.getItem("owner_user") || "null"),
    memberships: JSON.parse(sessionStorage.getItem("owner_memberships") || "[]"),
    restaurantId: sessionStorage.getItem("owner_restaurant_id") || "",
    profile: null,
    categories: [],
    items: [],
    addOns: [],
    employees: [],
    tables: [],
    orders: [],
    usage: null,
    planFeatures: null,
    generation: 0,
    authSessionVersion: 0,
    refreshPromise: null,
  };

  const els = {
    loginPanel: document.getElementById("loginPanel"),
    workspace: document.getElementById("workspace"),
    loginForm: document.getElementById("loginForm"),
    loginError: document.getElementById("loginError"),
    emailInput: document.getElementById("emailInput"),
    passwordInput: document.getElementById("passwordInput"),
    restaurantBadge: document.getElementById("restaurantBadge"),
    workspaceSwitcher: document.getElementById("workspaceSwitcher"),
    userChip: document.getElementById("userChip"),
    refreshAllBtn: document.getElementById("refreshAllBtn"),
    logoutBtn: document.getElementById("logoutBtn"),
    toastBanner: document.getElementById("toastBanner"),
    qrPreviewBanner: document.getElementById("qrPreviewBanner"),
    cancelDialog: document.getElementById("cancelOrderDialog"),
    cancelForm: document.getElementById("cancelOrderForm"),
    cancelSummary: document.getElementById("cancelOrderSummary"),
    cancelReason: document.getElementById("cancelOrderReason"),
    cancelError: document.getElementById("cancelOrderError"),
    cancelBack: document.getElementById("cancelOrderBack"),
    cancelConfirm: document.getElementById("cancelOrderConfirm"),
  };

  let toastTimer;
  function hideToast() {
    window.clearTimeout(toastTimer);
    els.toastBanner.classList.add("hidden");
  }

  function showToast(msg, isError = false) {
    window.clearTimeout(toastTimer);
    document.getElementById("toastMessage").textContent = msg;
    els.toastBanner.className = isError ? "toast error" : "toast";
    if (!isError) toastTimer = window.setTimeout(hideToast, 5000);
  }
  document.getElementById("toastDismiss").addEventListener("click", hideToast);

  const resourceForms = {
    createItemForm: { label: "Menu items", used: "menuItemsUsed", max: "maxMenuItems", limit: "menuItemsAtLimit", busy: "Adding item..." },
    inviteEmployeeForm: { label: "Employees", used: "employeesUsed", max: "maxEmployees", limit: "employeesAtLimit", busy: "Adding / inviting..." },
    createTableForm: { label: "Dining tables", used: "tablesUsed", max: "maxTables", limit: "tablesAtLimit", busy: "Creating table..." },
  };
  const resourceInFlight = new Map();

  function showResourceFeedback(formId, message, kind, quotaError = false) {
    const feedback = document.getElementById(formId + "Feedback");
    feedback.querySelector(".feedback-message").textContent = message;
    feedback.querySelector("a").classList.toggle("hidden", !quotaError);
    feedback.className = "form-feedback " + kind;
  }

  function renderResourceQuotas() {
    for (const [id, config] of Object.entries(resourceForms)) {
      const el = document.getElementById(id + "Quota");
      const usage = state.usage;
      if (!usage || !Number.isFinite(usage[config.used]) || !Number.isFinite(usage[config.max])) {
        el.classList.add("hidden");
        continue;
      }
      const atLimit = usage[config.limit] === true;
      el.querySelector("span").textContent =
        config.label + ": " + usage[config.used] + " / " + usage[config.max] +
        (atLimit ? " — Plan limit reached" : "");
      el.className = "resource-quota" + (atLimit ? " at-limit" : "");
    }
  }

  function resetResourceFeedback() {
    for (const [id, request] of resourceInFlight) {
      request.button.disabled = false;
      request.button.textContent = request.label;
    }
    resourceInFlight.clear();
    for (const id of Object.keys(resourceForms)) {
      document.getElementById(id).reset();
      document.getElementById(id + "Feedback").classList.add("hidden");
      document.getElementById(id + "Quota").classList.add("hidden");
    }
    hideToast();
  }

  for (const id of Object.keys(resourceForms)) {
    document.getElementById(id).addEventListener("invalid", (e) => {
      showResourceFeedback(id, e.target.validationMessage || "Please check the required fields.", "error");
    }, true);
  }

  async function submitResourceForm(e, path, makeBody, successMessage, onSuccess) {
    e.preventDefault();
    const form = e.currentTarget;
    if (resourceInFlight.has(form.id)) return;
    const button = form.querySelector('button[type="submit"]');
    const request = { button, label: button.textContent, restaurantId: state.restaurantId, authVersion: state.authSessionVersion };
    resourceInFlight.set(form.id, request);
    const isCurrent = () => resourceInFlight.get(form.id) === request &&
      state.restaurantId === request.restaurantId && state.authSessionVersion === request.authVersion;
    button.disabled = true;
    button.textContent = resourceForms[form.id].busy;
    showResourceFeedback(form.id, "Submitting request...", "pending");

    try {
      const data = await api(path, { method: "POST", body: makeBody(), restaurantId: request.restaurantId });
      if (!isCurrent()) return;
      form.reset();
      const message = typeof successMessage === "function" ? successMessage(data) : successMessage;
      const warning = /email delivery failed/i.test(message);
      showResourceFeedback(form.id, message, warning ? "warning" : "success");
      // Keep the confirmed request result distinct from any later refresh failure.
      try {
        if (onSuccess) onSuccess(data);
        await refreshAll();
      } catch (err) {
        if (isCurrent()) showToast("Saved, but workspace refresh failed. Click Refresh Workspace.", true);
      }
    } catch (err) {
      if (!isCurrent()) return;
      const quotaError = err.code === "PLAN_LIMIT_EXCEEDED";
      const message = err.message || "Request failed. Please try again.";
      showResourceFeedback(form.id, message, "error", quotaError);
    } finally {
      if (isCurrent()) {
        resourceInFlight.delete(form.id);
        button.disabled = false;
        button.textContent = request.label;
      }
    }
  }

  let pendingCancellation = null;

  function canCancelOrder(order) {
    if (!order || !state.accessToken || !state.restaurantId ||
        String(order.restaurantId) !== String(state.restaurantId) ||
        !["PLACED", "ACCEPTED"].includes(order.status) ||
        order.paymentStatus !== "UNPAID") return false;
    return (state.memberships || []).some((membership) =>
      String(membership.restaurantId) === String(state.restaurantId) &&
      membership.status === "ACTIVE" &&
      ["OWNER", "MANAGER"].includes(membership.role));
  }

  function resetCancelDialog() {
    pendingCancellation = null;
    if (els.cancelDialog.open) els.cancelDialog.close();
    els.cancelForm.reset();
    els.cancelSummary.textContent = "";
    els.cancelError.textContent = "";
    els.cancelError.classList.add("hidden");
    els.cancelBack.disabled = false;
    els.cancelConfirm.disabled = false;
    els.cancelConfirm.textContent = "Confirm Cancellation";
  }

  function resetTenantViewState() {
    resetCancelDialog();
    resetResourceFeedback();
    state.usage = null;
    state.planFeatures = null;
    state.generation += 1;
    state.profile = null;
    state.categories = [];
    state.items = [];
    state.addOns = [];
    state.employees = [];
    state.tables = [];
    state.orders = [];

    els.workspace.classList.add("hidden");
    els.qrPreviewBanner.classList.add("hidden");
    els.qrPreviewBanner.innerHTML = "";
    document.getElementById("slugBadge").textContent = "slug: —";
    document.getElementById("profName").value = "";
    document.getElementById("profCurrency").value = "";
    document.getElementById("profTax").value = "";
    document.getElementById("profPhone").value = "";
    document.getElementById("profEmail").value = "";
    document.getElementById("profAddress").value = "";
    document.getElementById("profTimezone").value = "";
    document.getElementById("setDeductionStage").value = "ACCEPTED";
    document.getElementById("setQrOrdering").value = "true";
    document.getElementById("setReceiptFooter").value = "";
    document.getElementById("settingsList").innerHTML = "";
    document.getElementById("recentOrdersBody").innerHTML = "";
    document.getElementById("categoriesBody").innerHTML = "";
    document.getElementById("addonsBody").innerHTML = "";
    document.getElementById("menuItemsBody").innerHTML = "";
    document.getElementById("employeesBody").innerHTML = "";
    document.getElementById("tablesBody").innerHTML = "";
  }

  function clearSession() {
    state.authSessionVersion += 1;
    state.refreshPromise = null;
    resetTenantViewState();
    state.accessToken = "";
    state.refreshToken = "";
    state.user = null;
    state.memberships = [];
    state.restaurantId = "";
    sessionStorage.removeItem("owner_access_token");
    sessionStorage.removeItem("owner_refresh_token");
    sessionStorage.removeItem("owner_user");
    sessionStorage.removeItem("owner_memberships");
    sessionStorage.removeItem("owner_restaurant_id");
  }

  async function refreshSessionTokenSingleFlight(reqAuthVersion) {
    if (state.refreshPromise) {
      return state.refreshPromise;
    }
    const tokenToUse = state.refreshToken;
    state.refreshPromise = (async () => {
      const refResp = await fetch("/api/v1/auth/refresh", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ refreshToken: tokenToUse }),
      });
      if (!refResp.ok) {
        return false;
      }
      const refData = await refResp.json().catch(() => ({}));
      if (reqAuthVersion !== state.authSessionVersion || !refData.accessToken) {
        return false;
      }
      state.accessToken = refData.accessToken;
      state.refreshToken = refData.refreshToken || state.refreshToken;
      sessionStorage.setItem("owner_access_token", state.accessToken);
      sessionStorage.setItem("owner_refresh_token", state.refreshToken);
      return true;
    })().finally(() => {
      state.refreshPromise = null;
    });
    return state.refreshPromise;
  }

  async function api(path, options = {}, retryAuth = true) {
    const reqAuthVersion = state.authSessionVersion;
    const reqRestaurantId = options.restaurantId ?? state.restaurantId;

    const headers = { Accept: "application/json", ...(options.headers || {}) };
    if (state.accessToken) headers.Authorization = `Bearer ${state.accessToken}`;
    if (reqRestaurantId) headers["X-Restaurant-Id"] = String(reqRestaurantId);
    if (options.body !== undefined && !headers["Content-Type"]) {
      headers["Content-Type"] = "application/json";
    }

    const resp = await fetch(`/api/v1${path}`, {
      method: options.method || "GET",
      headers,
      body: options.body !== undefined ? JSON.stringify(options.body) : undefined,
    });

    if (resp.status === 401 && retryAuth && state.refreshToken && !path.startsWith("/auth/")) {
      const refreshed = await refreshSessionTokenSingleFlight(reqAuthVersion);
      if (
        refreshed &&
        reqAuthVersion === state.authSessionVersion &&
        String(reqRestaurantId) === String(state.restaurantId)
      ) {
        return api(path, { ...options, restaurantId: reqRestaurantId }, false);
      }
    }

    const data = await resp.json().catch(() => ({}));
    if (!resp.ok) {
      const error = new Error(data?.error?.message || `Request failed (${resp.status})`);
      error.code = data?.error?.code;
      error.status = resp.status;
      throw error;
    }
    return data;
  }

  function renderOverview() {
    const r = state.profile?.restaurant;
    const currency = r?.currency || "INR";
    const orders = state.orders || [];
    const totalAmt = orders
      .filter((o) => o.status !== "CANCELLED")
      .reduce((acc, o) => acc + parseFloat(o.totalAmount || "0"), 0);

    document.getElementById("kpiOrders").textContent = String(orders.length);
    document.getElementById("kpiRevenue").textContent = `${currency} ${totalAmt.toFixed(2)}`;
    document.getElementById("kpiTables").textContent = String(state.tables.length);
    document.getElementById("kpiMenuItems").textContent = String(state.items.length);
    document.getElementById("kpiEmployees").textContent = String(state.employees.length);
    document.getElementById("kpiPlan").textContent = r?.plan?.name || r?.plan?.code || "Free";

    const link = document.getElementById("publicMenuLink");
    if (r?.slug) {
      link.href = `/customer/?slug=${encodeURIComponent(r.slug)}`;
      document.getElementById("slugBadge").textContent = `slug: ${r.slug}`;
    } else {
      link.href = "/customer/";
      document.getElementById("slugBadge").textContent = "slug: —";
    }

    const tbody = document.getElementById("recentOrdersBody");
    // Keep older eligible open orders accessible in addition to the 12 recent orders.
    const visibleOrders = orders.filter((o, index) => index < 12 || canCancelOrder(o));
    tbody.innerHTML = visibleOrders.length
      ? visibleOrders
          .map(
            (o) => `<tr>
              <td><strong>${esc(o.orderNumber)}</strong></td>
              <td>${esc(o.tableName || "Counter")}</td>
              <td>${esc(o.orderSource || "DINE_IN")}</td>
              <td><span class="badge">${esc(o.status)}</span></td>
              <td>${esc(o.paymentStatus)}</td>
              <td>${esc(o.currency || currency)} ${esc(o.totalAmount)}</td>
              <td class="muted">${esc(o.createdAt)}</td>
              <td>${canCancelOrder(o)
                ? `<button type="button" class="btn btn-sm btn-danger cancel-order-action" data-cancel-order="${esc(o.orderId)}">Cancel Order</button>`
                : '<span class="muted">—</span>'}</td>
            </tr>`
          )
          .join("")
      : `<tr><td colspan="8" class="muted">No orders yet in this restaurant workspace.</td></tr>`;
  }

  function renderProfileAndSettings(settingsData) {
    const r = state.profile?.restaurant;
    if (r) {
      els.restaurantBadge.textContent = r.restaurantName || `Workspace #${r.restaurantId}`;
      document.getElementById("profName").value = r.restaurantName || "";
      document.getElementById("profCurrency").value = r.currency || "INR";
      document.getElementById("profTax").value = r.taxRatePercent || "0.00";
      document.getElementById("profPhone").value = r.phone || "";
      document.getElementById("profEmail").value = r.email || "";
      document.getElementById("profAddress").value = r.address || "";
      document.getElementById("profTimezone").value = r.timezone || "UTC";
    }

    const s = settingsData?.settings || {};
    document.getElementById("setDeductionStage").value = s.inventory_deduction_stage || "ACCEPTED";
    document.getElementById("setQrOrdering").value = s.qr_ordering_enabled ?? "true";
    document.getElementById("setReceiptFooter").value = s.receipt_footer ?? "";

    const list = document.getElementById("settingsList");
    const entries = Object.entries(s);
    list.innerHTML = entries.length
      ? entries.map(([k, v]) => `<span class="badge">${esc(k)}: ${esc(v)}</span>`).join("")
      : `<span class="muted">No custom settings saved yet.</span>`;
  }

  function renderMenu() {
    const cats = state.categories || [];
    const items = state.items || [];
    const addOns = state.addOns || [];

    const catSelect = document.getElementById("itemCatSelect");
    catSelect.innerHTML = cats.length
      ? cats.map((c) => `<option value="${c.categoryId}">${esc(c.name)}</option>`).join("")
      : `<option value="">Create a category first</option>`;

    const itemOpts = items.length
      ? items.map((i) => `<option value="${i.itemId}">${esc(i.name)}</option>`).join("")
      : `<option value="">Create a menu item first</option>`;
    document.getElementById("variantItemSelect").innerHTML = itemOpts;
    document.getElementById("attachItemSelect").innerHTML = itemOpts;

    document.getElementById("attachAddonSelect").innerHTML = addOns.length
      ? addOns.map((a) => `<option value="${a.addonId}">${esc(a.name)} (+${esc(a.price)})</option>`).join("")
      : `<option value="">Create an add-on first</option>`;

    document.getElementById("categoriesBody").innerHTML = cats.length
      ? cats
          .map(
            (c) => `<tr>
              <td><strong>${esc(c.name)}</strong></td>
              <td>${esc(c.displayOrder)}</td>
              <td>${c.isActive ? "Yes" : "No"}</td>
              <td><button type="button" class="btn btn-sm btn-danger" data-del-cat="${c.categoryId}">Delete</button></td>
            </tr>`
          )
          .join("")
      : `<tr><td colspan="4" class="muted">No categories created yet.</td></tr>`;

    document.getElementById("addonsBody").innerHTML = addOns.length
      ? addOns
          .map(
            (a) => `<tr>
              <td><strong>${esc(a.name)}</strong></td>
              <td>${esc(a.price)}</td>
              <td><button type="button" class="btn btn-sm btn-danger" data-del-addon="${a.addonId}">Delete</button></td>
            </tr>`
          )
          .join("")
      : `<tr><td colspan="3" class="muted">No add-ons defined yet.</td></tr>`;

    document.getElementById("menuItemsBody").innerHTML = items.length
      ? items
          .map((it) => {
            const varText = (it.variants || []).map((v) => `${v.name} (+${v.priceDelta})`).join(", ");
            const addonText = (it.addOns || []).map((a) => `${a.name} (+${a.price})`).join(", ");
            const nextAvail = it.availabilityStatus === "AVAILABLE" ? "UNAVAILABLE" : "AVAILABLE";
            const badgeCls = it.availabilityStatus === "AVAILABLE" ? "badge-green" : "badge-amber";
            return `<tr>
              <td><strong>${esc(it.name)}</strong><br><span class="muted">${esc(it.description || "")}</span></td>
              <td>${esc(it.categoryName || "")}</td>
              <td>${esc(it.dietaryLabel)}</td>
              <td>${esc(it.price)}</td>
              <td class="muted">${esc(varText || "—")}${addonText ? "<br>Add-ons: " + esc(addonText) : ""}</td>
              <td><span class="badge ${badgeCls}">${esc(it.availabilityStatus)}</span></td>
              <td class="row-actions">
                <button type="button" class="btn btn-sm btn-secondary" data-toggle-item="${it.itemId}" data-next-avail="${nextAvail}">Toggle</button>
                <button type="button" class="btn btn-sm btn-danger" data-del-item="${it.itemId}">Delete</button>
              </td>
            </tr>`;
          })
          .join("")
      : `<tr><td colspan="7" class="muted">No menu items yet.</td></tr>`;
  }

  function renderEmployees() {
    const emps = state.employees || [];
    document.getElementById("employeesBody").innerHTML = emps.length
      ? emps
          .map((e) => {
            const nextStatus = e.status === "ACTIVE" ? "SUSPENDED" : "ACTIVE";
            const cls = e.status === "ACTIVE" ? "badge-green" : "badge-red";
            return `<tr>
              <td><strong>${esc(e.name)}</strong></td>
              <td>${esc(e.email)}</td>
              <td>
                <select data-role-member="${e.memberId}">
                  ${["OWNER", "MANAGER", "WAITER", "CHEF", "CASHIER", "INVENTORY_MANAGER"]
                    .map((r) => `<option value="${r}" ${e.role === r ? "selected" : ""}>${r}</option>`)
                    .join("")}
                </select>
              </td>
              <td><span class="badge ${cls}">${esc(e.status)}</span></td>
              <td class="row-actions">
                <button type="button" class="btn btn-sm btn-secondary" data-status-member="${e.memberId}" data-next-status="${nextStatus}">${e.status === "ACTIVE" ? "Suspend" : "Activate"}</button>
                <button type="button" class="btn btn-sm btn-danger" data-del-member="${e.memberId}">Remove</button>
              </td>
            </tr>`;
          })
          .join("")
      : `<tr><td colspan="5" class="muted">No employees listed.</td></tr>`;
  }

  function renderTables() {
    const tables = state.tables || [];
    document.getElementById("tablesBody").innerHTML = tables.length
      ? tables
          .map(
            (t) => `<tr>
              <td><strong>${esc(t.tableName)}</strong></td>
              <td>${esc(t.capacity)} seats</td>
              <td><span class="badge">${esc(t.status)}</span></td>
              <td>${t.status === "INACTIVE" ? '<span class="badge">QR disabled</span>' : t.hasQrCode ? '<span class="badge badge-green">QR Active</span>' : '<span class="badge badge-amber">No QR</span>'}</td>
              <td>${esc(t.openSessionCount ?? 0)}</td>
              <td class="row-actions">
                ${t.status === "INACTIVE" ? "" : t.hasQrCode
                  ? `<button type="button" class="btn btn-sm btn-secondary" data-rot-qr="${t.tableId}">Rotate QR</button>`
                  : `<button type="button" class="btn btn-sm btn-primary" data-gen-qr="${t.tableId}">Generate QR</button>`}
                <button type="button" class="btn btn-sm btn-danger" data-del-table="${t.tableId}">Delete</button>
              </td>
            </tr>`
          )
          .join("")
      : `<tr><td colspan="6" class="muted">No dining tables yet.</td></tr>`;
  }

  function showTableQr(tableId, tableName, scanUrl) {
    const url = new URL(scanUrl);
    if (!["https:", "http:"].includes(url.protocol) || !url.hash.startsWith("#qr=")) {
      throw new Error("Could not open the table QR link.");
    }
    const qr = window.qrcode(0, "M");
    qr.addData(url.href);
    qr.make();
    const image = new Image();
    image.src = qr.createDataURL(7);
    image.alt = `Scan to order at table ${tableName}`;

    const title = document.createElement("strong");
    title.textContent = `Table ${tableName} QR code`;
    const open = document.createElement("a");
    open.href = url.href;
    open.target = "_blank";
    open.rel = "noopener noreferrer";
    open.textContent = "Open customer menu";
    const download = document.createElement("a");
    download.href = image.src;
    download.download = `${tableName.replace(/[^a-z0-9-]+/gi, "-") || "table"}-qr.gif`;
    download.textContent = "Download QR image";
    const actions = document.createElement("div");
    actions.className = "qr-preview-actions";
    actions.append(download, open);
    els.qrPreviewBanner.dataset.tableId = String(tableId);
    els.qrPreviewBanner.replaceChildren(title, image, actions);
    els.qrPreviewBanner.classList.remove("hidden");
  }

  async function refreshAll() {
    if (!state.accessToken || !state.restaurantId) return;
    const reqGen = ++state.generation;
    const targetRestId = state.restaurantId;
    try {
      const [profileRes, settingsRes, menuRes, empRes, tableRes, orderRes, usageRes] = await Promise.all([
        api("/restaurants/current", { restaurantId: targetRestId }),
        api("/restaurants/current/settings", { restaurantId: targetRestId }).catch(() => ({ settings: {} })),
        api("/menu", { restaurantId: targetRestId }),
        api("/employees", { restaurantId: targetRestId }).catch(() => ({ employees: [] })),
        api("/tables", { restaurantId: targetRestId }).catch(() => ({ tables: [] })),
        api("/orders", { restaurantId: targetRestId }).catch(() => ({ orders: [] })),
        api("/subscriptions/current", { restaurantId: targetRestId }).catch(() => null),
      ]);
      if (reqGen !== state.generation || targetRestId !== state.restaurantId) return;

      state.profile = profileRes;
      state.categories = menuRes.categories || [];
      state.addOns = menuRes.addOns || [];
      state.items = state.categories.flatMap((c) => c.items || []);
      state.employees = empRes.employees || [];
      state.tables = tableRes.tables || [];
      state.orders = orderRes.orders || [];
      state.usage = usageRes?.subscription?.usage || null;
      state.planFeatures = usageRes?.subscription?.features || null;
      const inventoryLocked = state.planFeatures?.inventory === false;
      document.getElementById("setDeductionStage").disabled = inventoryLocked;
      document.getElementById("inventoryPlanNote").classList.toggle("hidden", !inventoryLocked);
      renderResourceQuotas();

      renderOverview();
      renderProfileAndSettings(settingsRes);
      renderMenu();
      renderEmployees();
      renderTables();
      els.workspace.classList.remove("hidden");
    } catch (err) {
      if (reqGen === state.generation && targetRestId === state.restaurantId) {
        els.workspace.classList.add("hidden");
        showToast(err.message + " (Click Refresh Workspace to retry.)", true);
      }
    }
  }

  function applyAuthUi() {
    const signedIn = Boolean(state.accessToken && state.restaurantId);
    resetTenantViewState();
    els.loginPanel.classList.toggle("hidden", signedIn);
    els.logoutBtn.classList.toggle("hidden", !signedIn);
    els.refreshAllBtn.disabled = !signedIn;

    if (signedIn) {
      const activeM =
        (state.memberships || []).find((m) => String(m.restaurantId) === String(state.restaurantId)) || {};
      els.restaurantBadge.textContent = activeM.restaurantName || `Workspace #${state.restaurantId}`;
      els.userChip.textContent = `${state.user?.name || state.user?.email || "Owner"} (${activeM.role || "OWNER"})`;
      els.userChip.classList.remove("hidden");
      if (window.WorkspacePortal) {
        window.WorkspacePortal.mountWorkspaceSwitcher({
          container: els.workspaceSwitcher,
          memberships: state.memberships,
          activeRestaurantId: state.restaurantId,
          onSwitch: (chosen) => {
            state.restaurantId = String(chosen.restaurantId);
            sessionStorage.setItem("owner_restaurant_id", state.restaurantId);
            applyAuthUi();
          },
        });
      }
      refreshAll();
    } else {
      els.restaurantBadge.textContent = "Not signed in";
      els.userChip.classList.add("hidden");
      els.workspaceSwitcher.classList.add("hidden");
    }
  }

  els.loginForm.addEventListener("submit", async (e) => {
    e.preventDefault();
    els.loginError.classList.add("hidden");
    try {
      const data = await api("/auth/login", {
        method: "POST",
        body: {
          email: els.emailInput.value.trim(),
          password: els.passwordInput.value,
        },
      });
      const memberships = data.memberships || [];
      const activeM = window.WorkspacePortal
        ? window.WorkspacePortal.resolveInitialMembership(memberships, state.restaurantId)
        : memberships.find((m) => m.status === "ACTIVE") || memberships[0];
      if (!activeM) {
        throw new Error("No active restaurant workspace membership found for this account.");
      }
      state.authSessionVersion += 1;
      state.refreshPromise = null;
      state.accessToken = data.accessToken || "";
      state.refreshToken = data.refreshToken || "";
      state.user = data.user || null;
      state.memberships = memberships;
      state.restaurantId = String(activeM.restaurantId);

      sessionStorage.setItem("owner_access_token", state.accessToken);
      sessionStorage.setItem("owner_refresh_token", state.refreshToken);
      sessionStorage.setItem("owner_user", JSON.stringify(state.user));
      sessionStorage.setItem("owner_memberships", JSON.stringify(state.memberships));
      sessionStorage.setItem("owner_restaurant_id", state.restaurantId);
      applyAuthUi();
    } catch (err) {
      els.loginError.textContent = err.message;
      els.loginError.classList.remove("hidden");
    }
  });

  els.logoutBtn.addEventListener("click", () => {
    clearSession();
    applyAuthUi();
  });
  els.refreshAllBtn.addEventListener("click", refreshAll);

  document.getElementById("recentOrdersBody").addEventListener("click", (event) => {
    const button = event.target.closest("button[data-cancel-order]");
    if (!button || pendingCancellation) return;
    const order = state.orders.find((o) => String(o.orderId) === button.dataset.cancelOrder);
    if (!canCancelOrder(order)) {
      showToast("This order is no longer eligible for cancellation. Refresh Workspace.", true);
      return;
    }
    pendingCancellation = {
      orderId: order.orderId, restaurantId: state.restaurantId,
      authVersion: state.authSessionVersion, busy: false
    };
    els.cancelForm.reset();
    els.cancelError.classList.add("hidden");
    els.cancelSummary.textContent =
      `${order.orderNumber} • ${order.tableName || "Counter"} • ${order.currency || "INR"} ${order.totalAmount}`;
    els.cancelDialog.showModal();
    els.cancelReason.focus();
  });

  els.cancelBack.addEventListener("click", () => {
    if (!pendingCancellation?.busy) resetCancelDialog();
  });
  els.cancelDialog.addEventListener("cancel", (event) => {
    event.preventDefault();
    if (!pendingCancellation?.busy) resetCancelDialog();
  });
  els.cancelDialog.addEventListener("close", () => {
    if (!els.cancelDialog.open && pendingCancellation && !pendingCancellation.busy) resetCancelDialog();
  });

  els.cancelForm.addEventListener("submit", async (event) => {
    event.preventDefault();
    const target = pendingCancellation;
    if (!target || target.busy) return;
    const order = state.orders.find((o) => String(o.orderId) === String(target.orderId));
    const sameContext = () => pendingCancellation === target &&
      target.authVersion === state.authSessionVersion &&
      String(target.restaurantId) === String(state.restaurantId);
    const showCancelError = (message) => {
      els.cancelError.textContent = message;
      els.cancelError.classList.remove("hidden");
    };
    if (!sameContext() || !canCancelOrder(order)) {
      showCancelError("Order is no longer eligible. Close and refresh the workspace.");
      return;
    }
    const reason = els.cancelReason.value.trim();
    if (!reason || new TextEncoder().encode(reason).length > 255 || /[\x00-\x1f\x7f]/.test(reason)) {
      showCancelError("Enter a reason of up to 255 bytes on one line.");
      return;
    }

    target.busy = true;
    els.cancelBack.disabled = true;
    els.cancelConfirm.disabled = true;
    els.cancelConfirm.textContent = "Cancelling...";
    els.cancelError.classList.add("hidden");
    try {
      const data = await api(`/orders/${target.orderId}/cancel`, {
        method: "POST", restaurantId: target.restaurantId, body: { reason }
      });
      if (!sameContext()) return;
      if (data.order?.status !== "CANCELLED" ||
          String(data.order.orderId) !== String(target.orderId) ||
          String(data.order.restaurantId) !== String(target.restaurantId)) {
        throw new Error("Cancellation result is unclear. Refresh Workspace before retrying.");
      }
      state.orders = state.orders.map((o) => String(o.orderId) === String(target.orderId) ? data.order : o);
      resetCancelDialog();
      renderOverview();
      showToast(`Order ${data.order.orderNumber} cancelled successfully.`);
      await refreshAll();
    } catch (err) {
      if (sameContext()) showCancelError(err.message);
    } finally {
      if (sameContext()) {
        target.busy = false;
        els.cancelBack.disabled = false;
        els.cancelConfirm.disabled = false;
        els.cancelConfirm.textContent = "Confirm Cancellation";
      }
    }
  });

  document.getElementById("profileForm").addEventListener("submit", async (e) => {
    e.preventDefault();
    try {
      await api("/restaurants/current", {
        method: "PATCH",
        body: {
          restaurantName: document.getElementById("profName").value.trim(),
          currency: document.getElementById("profCurrency").value.trim().toUpperCase(),
          taxRatePercent: document.getElementById("profTax").value,
          phone: document.getElementById("profPhone").value.trim(),
          email: document.getElementById("profEmail").value.trim(),
          address: document.getElementById("profAddress").value.trim(),
          timezone: document.getElementById("profTimezone").value.trim(),
        },
      });
      showToast("Restaurant profile updated.");
      await refreshAll();
    } catch (err) {
      showToast(err.message, true);
    }
  });

  document.getElementById("settingForm").addEventListener("submit", async (e) => {
    e.preventDefault();
    try {
      await api("/restaurants/current/settings", {
        method: "PATCH",
        body: {
          settings: {
            ...(state.planFeatures?.inventory === false ? {} : {
              inventory_deduction_stage: document.getElementById("setDeductionStage").value,
            }),
            qr_ordering_enabled: document.getElementById("setQrOrdering").value,
            receipt_footer: document.getElementById("setReceiptFooter").value.trim(),
          },
        },
      });
      showToast("Restaurant settings updated.");
      await refreshAll();
    } catch (err) {
      showToast(err.message, true);
    }
  });

  document.getElementById("createCategoryForm").addEventListener("submit", async (e) => {
    e.preventDefault();
    try {
      await api("/menu/categories", {
        method: "POST",
        body: {
          name: document.getElementById("catNameInput").value.trim(),
          displayOrder: parseInt(document.getElementById("catOrderInput").value || "0", 10),
        },
      });
      e.target.reset();
      showToast("Category created.");
      await refreshAll();
    } catch (err) {
      showToast(err.message, true);
    }
  });

  document.getElementById("createItemForm").addEventListener("submit", (e) =>
    submitResourceForm(e, "/menu/items", () => ({
      categoryId: parseInt(document.getElementById("itemCatSelect").value, 10),
      name: document.getElementById("itemNameInput").value.trim(),
      price: document.getElementById("itemPriceInput").value,
      dietaryLabel: document.getElementById("itemDietarySelect").value,
      description: document.getElementById("itemDescInput").value.trim(),
      availabilityStatus: "AVAILABLE",
    }), "Menu item added."));

  document.getElementById("createAddOnForm").addEventListener("submit", async (e) => {
    e.preventDefault();
    try {
      await api("/menu/addons", {
        method: "POST",
        body: {
          name: document.getElementById("addonNameInput").value.trim(),
          price: document.getElementById("addonPriceInput").value,
        },
      });
      document.getElementById("addonNameInput").value = "";
      document.getElementById("addonPriceInput").value = "";
      showToast("Add-on created.");
      await refreshAll();
    } catch (err) {
      showToast(err.message, true);
    }
  });

  document.getElementById("addVariantBtn").addEventListener("click", async () => {
    const itemId = parseInt(document.getElementById("variantItemSelect").value, 10);
    const name = document.getElementById("variantNameInput").value.trim();
    const priceDelta = document.getElementById("variantDeltaInput").value || "0.00";
    if (!itemId || !name) return showToast("Select item and enter variant name.", true);
    try {
      await api(`/menu/items/${itemId}/variants`, {
        method: "POST",
        body: { name, priceDelta },
      });
      document.getElementById("variantNameInput").value = "";
      document.getElementById("variantDeltaInput").value = "";
      showToast("Variant added.");
      await refreshAll();
    } catch (err) {
      showToast(err.message, true);
    }
  });

  document.getElementById("attachAddonBtn").addEventListener("click", async () => {
    const itemId = parseInt(document.getElementById("attachItemSelect").value, 10);
    const addonId = parseInt(document.getElementById("attachAddonSelect").value, 10);
    if (!itemId || !addonId) return showToast("Select both an item and an add-on.", true);
    try {
      await api(`/menu/items/${itemId}/addons/${addonId}`, { method: "POST" });
      showToast("Add-on attached to menu item.");
      await refreshAll();
    } catch (err) {
      showToast(err.message, true);
    }
  });

  document.getElementById("categoriesBody").addEventListener("click", async (e) => {
    const catId = e.target.getAttribute("data-del-cat");
    if (!catId) return;
    try {
      await api(`/menu/categories/${Number(catId)}`, { method: "DELETE" });
      showToast("Category deleted.");
      await refreshAll();
    } catch (err) {
      showToast(err.message, true);
    }
  });

  document.getElementById("addonsBody").addEventListener("click", async (e) => {
    const addonId = e.target.getAttribute("data-del-addon");
    if (!addonId) return;
    try {
      await api(`/menu/addons/${Number(addonId)}`, { method: "DELETE" });
      showToast("Add-on deleted.");
      await refreshAll();
    } catch (err) {
      showToast(err.message, true);
    }
  });

  document.getElementById("menuItemsBody").addEventListener("click", async (e) => {
    const toggleId = e.target.getAttribute("data-toggle-item");
    const delId = e.target.getAttribute("data-del-item");
    try {
      if (toggleId) {
        const availabilityStatus = e.target.getAttribute("data-next-avail");
        await api(`/menu/items/${Number(toggleId)}/availability`, {
          method: "PATCH",
          body: { availabilityStatus },
        });
        showToast("Availability updated.");
        await refreshAll();
      } else if (delId) {
        await api(`/menu/items/${Number(delId)}`, { method: "DELETE" });
        showToast("Menu item deleted.");
        await refreshAll();
      }
    } catch (err) {
      showToast(err.message, true);
    }
  });

  document.getElementById("inviteEmployeeForm").addEventListener("submit", (e) =>
    submitResourceForm(e, "/employees", () => {
      const body = {
        name: document.getElementById("empNameInput").value.trim(),
        email: document.getElementById("empEmailInput").value.trim(),
        role: document.getElementById("empRoleSelect").value,
      };
      const pw = document.getElementById("empPasswordInput").value;
      if (pw) body.password = pw;
      return body;
    }, (data) => data.message || "Employee added to workspace."));

  document.getElementById("employeesBody").addEventListener("change", async (e) => {
    const memberId = e.target.getAttribute("data-role-member");
    if (!memberId) return;
    try {
      await api(`/employees/${Number(memberId)}/role`, {
        method: "PATCH",
        body: { role: e.target.value },
      });
      showToast("Employee role updated.");
      await refreshAll();
    } catch (err) {
      showToast(err.message, true);
      await refreshAll();
    }
  });

  document.getElementById("employeesBody").addEventListener("click", async (e) => {
    const stId = e.target.getAttribute("data-status-member");
    const delId = e.target.getAttribute("data-del-member");
    try {
      if (stId) {
        await api(`/employees/${Number(stId)}/status`, {
          method: "PATCH",
          body: { status: e.target.getAttribute("data-next-status") },
        });
        showToast("Employee status updated.");
        await refreshAll();
      } else if (delId) {
        await api(`/employees/${Number(delId)}`, { method: "DELETE" });
        showToast("Employee removed from workspace.");
        await refreshAll();
      }
    } catch (err) {
      showToast(err.message, true);
    }
  });

  document.getElementById("createTableForm").addEventListener("submit", (e) =>
    submitResourceForm(e, "/tables", () => ({
      tableName: document.getElementById("tableNameInput").value.trim(),
      capacity: parseInt(document.getElementById("tableCapInput").value || "4", 10),
      status: document.getElementById("tableStatusSelect").value,
    }), "Dining table created.", (data) => {
      if (data.scanUrl) showTableQr(data.table.tableId, data.table.tableName, data.scanUrl);
    }));

  document.getElementById("tablesBody").addEventListener("click", async (e) => {
    const genId = e.target.getAttribute("data-gen-qr");
    const rotId = e.target.getAttribute("data-rot-qr");
    const delId = e.target.getAttribute("data-del-table");
    const restaurantId = state.restaurantId;
    try {
      if (genId || rotId) {
        const id = Number(genId || rotId);
        const path = rotId ? `/tables/${id}/qr-code/rotate` : `/tables/${id}/qr-code`;
        const data = await api(path, { method: "POST" });
        if (state.restaurantId !== restaurantId) return;
        showTableQr(data.tableId, data.tableName, data.scanUrl);
        showToast(`QR ready for ${data.tableName}.`);
        await refreshAll();
      } else if (delId) {
        await api(`/tables/${Number(delId)}`, { method: "DELETE" });
        if (state.restaurantId !== restaurantId) return;
        if (els.qrPreviewBanner.dataset.tableId === delId) {
          els.qrPreviewBanner.replaceChildren();
          els.qrPreviewBanner.classList.add("hidden");
        }
        showToast("Dining table deleted.");
        await refreshAll();
      }
    } catch (err) {
      showToast(err.message, true);
    }
  });

  applyAuthUi();
})();
