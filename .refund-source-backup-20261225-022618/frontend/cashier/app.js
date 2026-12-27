(() => {
  const API_BASE = "/api/v1";
  const state = {
    token: sessionStorage.getItem("cashier_access_token") || "",
    restaurantId: sessionStorage.getItem("cashier_restaurant_id") || "",
    restaurantName: sessionStorage.getItem("cashier_restaurant_name") || "",
    userLabel: sessionStorage.getItem("cashier_user_label") || "",
    orders: [],
    payments: [],
    activeInvoice: null,
  };

  const el = (id) => document.getElementById(id);

  function showToast(msg) {
    const b = el("toastBanner");
    b.textContent = msg;
    b.classList.remove("hidden");
    window.setTimeout(() => b.classList.add("hidden"), 5000);
  }

  function showError(msg) {
    const e = el("billingError");
    if (!msg) {
      e.classList.add("hidden");
      e.textContent = "";
      return;
    }
    e.textContent = msg;
    e.classList.remove("hidden");
  }

  async function apiRequest(path, options = {}) {
    const headers = { Accept: "application/json", ...(options.headers || {}) };
    if (state.token) headers.Authorization = "Bearer " + state.token;
    if (state.restaurantId) headers["X-Restaurant-Id"] = String(state.restaurantId);
    if (options.body !== undefined) headers["Content-Type"] = "application/json";

    const resp = await fetch(API_BASE + path, {
      method: options.method || "GET",
      headers,
      body: options.body !== undefined ? JSON.stringify(options.body) : undefined,
    });
    const data = await resp.json().catch(() => ({}));
    if (resp.status === 401 && state.token && !path.startsWith("/auth/login")) {
      resetToSignedOut("Session expired. Please sign in again.");
      throw new Error((data && data.error && data.error.message) || "Session expired");
    }
    if (!resp.ok) {
      const msg = (data && data.error && data.error.message) || `Request failed (${resp.status})`;
      throw new Error(msg);
    }
    return data;
  }

  function clearChildren(node) {
    while (node.firstChild) node.removeChild(node.firstChild);
  }

  function renderKpis() {
    el("kpiUnpaidCount").textContent = String(
      state.orders.filter((o) => o.paymentStatus === "UNPAID").length
    );
    el("kpiPaidCount").textContent = String(
      state.orders.filter((o) => o.paymentStatus === "PAID").length
    );
    const totalCents = state.payments
      .filter((p) => p.status === "SUCCEEDED")
      .reduce((acc, p) => acc + Math.round(parseFloat(p.amount || "0") * 100), 0);
    el("kpiTotalCollected").textContent = (totalCents / 100).toFixed(2);
    el("kpiRefundedCount").textContent = String(
      state.payments.filter((p) => p.status === "REFUNDED").length
    );
  }

  function renderOrders() {
    const tbody = el("billingOrdersBody");
    clearChildren(tbody);
    const filter = el("paymentStatusFilter").value;
    const rows = state.orders.filter((o) => !filter || o.paymentStatus === filter);

    if (rows.length === 0) {
      const tr = document.createElement("tr");
      const td = document.createElement("td");
      td.colSpan = 8;
      td.className = "muted";
      td.textContent = "No matching orders in billing queue.";
      tr.appendChild(td);
      tbody.appendChild(tr);
      return;
    }

    rows.forEach((o) => {
      const tr = document.createElement("tr");
      [
        o.orderNumber,
        o.tableName || "Counter",
        o.status,
        o.paymentStatus,
        `${o.currency} ${o.subtotal}`,
        `${o.currency} ${o.taxAmount}`,
        `${o.currency} ${o.totalAmount}`,
      ].forEach((txt) => {
        const td = document.createElement("td");
        td.textContent = txt;
        tr.appendChild(td);
      });

      const actTd = document.createElement("td");
      actTd.className = "action-row";

      const selectBtn = document.createElement("button");
      selectBtn.className = "btn btn-secondary btn-sm";
      selectBtn.textContent = "Select";
      selectBtn.addEventListener("click", () => {
        el("selectedOrderId").value = String(o.orderId);
        if (o.hasInvoice === false) {
          renderReceipt(null);
          return;
        }
        loadExistingInvoice(o.orderId);
      });

      actTd.appendChild(selectBtn);
      tr.appendChild(actTd);
      tbody.appendChild(tr);
    });
  }

  function renderPayments() {
    const tbody = el("paymentsBody");
    clearChildren(tbody);
    const stFilter = el("txStatusFilter").value;
    const rows = state.payments.filter((p) => !stFilter || p.status === stFilter);

    if (rows.length === 0) {
      const tr = document.createElement("tr");
      const td = document.createElement("td");
      td.colSpan = 8;
      td.className = "muted";
      td.textContent = "No payment transactions recorded yet.";
      tr.appendChild(td);
      tbody.appendChild(tr);
      return;
    }

    rows.forEach((p) => {
      const tr = document.createElement("tr");
      [
        `#${p.paymentId}`,
        p.orderNumber,
        p.method,
        p.provider,
        `${p.currency} ${p.amount}`,
        p.status,
        p.createdAt,
      ].forEach((txt) => {
        const td = document.createElement("td");
        td.textContent = txt;
        tr.appendChild(td);
      });

      const actTd = document.createElement("td");
      if (p.status === "SUCCEEDED") {
        const btn = document.createElement("button");
        btn.className = "btn btn-danger btn-sm";
        btn.textContent = "Refund";
        btn.addEventListener("click", () => handleRefund(p.paymentId));
        actTd.appendChild(btn);
      } else {
        actTd.textContent = "-";
      }
      tr.appendChild(actTd);
      tbody.appendChild(tr);
    });
  }

  function renderReceipt(inv) {
    state.activeInvoice = inv;
    const box = el("receiptContent");
    clearChildren(box);
    if (!inv) {
      el("printReceiptBtn").classList.add("hidden");
      box.className = "muted";
      box.textContent = "No invoice generated yet for this order.";
      return;
    }

    el("printReceiptBtn").classList.remove("hidden");
    box.className = "";
    const formatAmount = (amount) => inv.currency ? `${inv.currency} ${amount}` : amount;

    const heading = document.createElement("div");
    heading.style.marginBottom = "10px";
    const strong = document.createElement("strong");
    strong.textContent = `${inv.invoiceNumber} — ${inv.status}`;
    const sub = document.createElement("p");
    sub.className = "muted";
    sub.textContent = `Order: ${inv.orderNumber} (${inv.tableName || "Counter"}) | Issued: ${inv.issuedAt}`;
    heading.append(strong, sub);
    if (!inv.currency) {
      const notice = document.createElement("p");
      notice.textContent = "Historical invoice currency is unavailable.";
      heading.appendChild(notice);
    }

    const list = document.createElement("ul");
    list.style.paddingLeft = "18px";
    list.style.marginBottom = "12px";
    (inv.items || []).forEach((it) => {
      const li = document.createElement("li");
      li.textContent = `${it.quantity}x ${it.itemName} @ ${formatAmount(it.unitPrice)} = ${formatAmount(it.lineTotal)}`;
      list.appendChild(li);
    });

    const totals = document.createElement("div");
    [
      `Subtotal: ${formatAmount(inv.subtotal)}`,
      `Discount: -${formatAmount(inv.discountAmount)}`,
      `Tax: ${formatAmount(inv.taxAmount)}`,
      `Grand Total: ${formatAmount(inv.totalAmount)}`,
    ].forEach((line, idx) => {
      const p = document.createElement("p");
      if (idx === 3) p.style.fontWeight = "700";
      p.textContent = line;
      totals.appendChild(p);
    });

    box.append(heading, list, totals);

    const footerText = typeof inv.receiptFooter === "string" ? inv.receiptFooter.trim() : "";
    if (footerText) {
      const footerEl = document.createElement("p");
      footerEl.className = "muted receipt-footer";
      footerEl.style.marginTop = "10px";
      footerEl.style.paddingTop = "8px";
      footerEl.style.borderTop = "1px dashed #cbd5e1";
      footerEl.textContent = footerText;
      box.appendChild(footerEl);
    }
  }

  async function loadExistingInvoice(orderId) {
    try {
      const data = await apiRequest(`/billing/orders/${orderId}/invoice`);
      renderReceipt(data.invoice || null);
    } catch {
      renderReceipt(null);
    }
  }

  async function refreshAll() {
    if (!state.token) return;
    try {
      showError("");
      const [ordData, payData] = await Promise.all([
        apiRequest("/billing/orders"),
        apiRequest("/payments"),
      ]);
      state.orders = ordData.orders || [];
      state.payments = payData.payments || [];
      renderKpis();
      renderOrders();
      renderPayments();
    } catch (err) {
      showError(err.message);
    }
  }

  async function handleRefund(paymentId) {
    try {
      await apiRequest(`/payments/${paymentId}/refund`, {
        method: "POST",
        body: { reason: "Refunded from Cashier Dashboard" },
      });
      showToast(`Payment #${paymentId} refunded.`);
      await refreshAll();
      if (el("selectedOrderId").value) {
        await loadExistingInvoice(el("selectedOrderId").value);
      }
    } catch (err) {
      showError(err.message);
    }
  }

  el("issueInvoiceBtn").addEventListener("click", async () => {
    const orderId = el("selectedOrderId").value;
    if (!orderId) return showError("Select an order first.");
    const body = {};
    const discAmt = el("discountAmountInput").value.trim();
    const discPct = el("discountPercentInput").value.trim();
    if (discAmt) body.discountAmount = discAmt;
    if (discPct) body.discountPercent = discPct;

    try {
      showError("");
      const data = await apiRequest(`/billing/orders/${orderId}/invoice`, {
        method: "POST",
        body,
      });
      renderReceipt(data.invoice);
      showToast(`Invoice ${data.invoice.invoiceNumber} ready.`);
      await refreshAll();
    } catch (err) {
      showError(err.message);
    }
  });

  el("checkoutForm").addEventListener("submit", async (e) => {
    e.preventDefault();
    const orderId = parseInt(el("selectedOrderId").value, 10);
    if (!orderId) return showError("Select an order first.");
    try {
      showError("");
      const data = await apiRequest("/payments/create", {
        method: "POST",
        body: {
          orderId,
          method: el("paymentMethodSelect").value,
        },
      });
      renderReceipt(data.invoice || null);
      showToast(
        `Payment #${data.payment.paymentId} recorded (${data.payment.status}).`
      );
      await refreshAll();
    } catch (err) {
      showError(err.message);
    }
  });

  function resetToSignedOut(notice = "") {
    state.token = "";
    state.restaurantId = "";
    state.restaurantName = "";
    state.userLabel = "";
    state.orders = [];
    state.payments = [];
    state.activeInvoice = null;
    sessionStorage.removeItem("cashier_access_token");
    sessionStorage.removeItem("cashier_restaurant_id");
    sessionStorage.removeItem("cashier_restaurant_name");
    sessionStorage.removeItem("cashier_user_label");
    el("selectedOrderId").value = "";
    renderReceipt(null);
    el("workspaceContent").classList.add("hidden");
    el("logoutBtn").classList.add("hidden");
    el("userChip").classList.add("hidden");
    el("refreshAllBtn").disabled = true;
    el("restaurantBadge").textContent = "Not signed in";
    el("loginPanel").classList.remove("hidden");
    if (notice) {
      el("loginError").textContent = notice;
      el("loginError").classList.remove("hidden");
    } else {
      el("loginError").textContent = "";
      el("loginError").classList.add("hidden");
    }
  }

  function enterWorkspace() {
    el("loginPanel").classList.add("hidden");
    el("workspaceContent").classList.remove("hidden");
    el("logoutBtn").classList.remove("hidden");
    el("refreshAllBtn").disabled = false;
    el("restaurantBadge").textContent =
      state.restaurantName || (state.restaurantId ? `Workspace #${state.restaurantId}` : "Workspace");
    el("userChip").textContent = state.userLabel || "Cashier";
    el("userChip").classList.remove("hidden");
    refreshAll();
  }

  el("loginForm").addEventListener("submit", async (e) => {
    e.preventDefault();
    const errEl = el("loginError");
    errEl.classList.add("hidden");
    try {
      const data = await apiRequest("/auth/login", {
        method: "POST",
        body: {
          email: el("emailInput").value.trim(),
          password: el("passwordInput").value,
        },
      });
      state.token = data.accessToken || "";
      const memberships = data.memberships || [];
      const activeM =
        window.WorkspacePortal && typeof window.WorkspacePortal.resolveInitialMembership === "function"
          ? window.WorkspacePortal.resolveInitialMembership(memberships)
          : memberships.find((m) => m.status === "ACTIVE") || memberships[0];
      state.restaurantId = activeM ? String(activeM.restaurantId) : "";
      state.restaurantName = activeM && activeM.restaurantName ? activeM.restaurantName : "";
      state.userLabel = `${(data.user && data.user.name) || "Staff"} (${activeM ? activeM.role : ""})`;

      sessionStorage.setItem("cashier_access_token", state.token);
      sessionStorage.setItem("cashier_restaurant_id", state.restaurantId);
      sessionStorage.setItem("cashier_restaurant_name", state.restaurantName);
      sessionStorage.setItem("cashier_user_label", state.userLabel);
      enterWorkspace();
    } catch (err) {
      errEl.textContent = err.message;
      errEl.classList.remove("hidden");
    }
  });

  el("logoutBtn").addEventListener("click", () => resetToSignedOut(""));

  el("refreshAllBtn").addEventListener("click", refreshAll);
  el("paymentStatusFilter").addEventListener("change", renderOrders);
  el("txStatusFilter").addEventListener("change", renderPayments);
  el("printReceiptBtn").addEventListener("click", () => window.print());

  async function restoreSession() {
    if (!state.token) return;
    try {
      const me = await apiRequest("/auth/me");
      const memberships = me.memberships || [];
      const activeM =
        window.WorkspacePortal && typeof window.WorkspacePortal.resolveInitialMembership === "function"
          ? window.WorkspacePortal.resolveInitialMembership(memberships, state.restaurantId)
          : memberships.find((m) => String(m.restaurantId) === String(state.restaurantId)) ||
            memberships.find((m) => m.status === "ACTIVE") ||
            memberships[0];
      if (activeM) {
        state.restaurantId = String(activeM.restaurantId);
        state.restaurantName = activeM.restaurantName || state.restaurantName;
        state.userLabel = `${(me.user && me.user.name) || "Staff"} (${activeM.role || ""})`;
        sessionStorage.setItem("cashier_restaurant_id", state.restaurantId);
        sessionStorage.setItem("cashier_restaurant_name", state.restaurantName);
        sessionStorage.setItem("cashier_user_label", state.userLabel);
      }
      enterWorkspace();
    } catch {
      // Expired or invalid tokens are cleared by apiRequest -> resetToSignedOut
    }
  }

  restoreSession();
})();
