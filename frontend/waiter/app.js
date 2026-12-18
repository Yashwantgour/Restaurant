(() => {
  const API_BASE = "/api/v1";
  const state = {
    token: sessionStorage.getItem("waiter_access_token") || "",
    restaurantId: sessionStorage.getItem("waiter_restaurant_id") || "",
    userLabel: sessionStorage.getItem("waiter_user_label") || "",
    dashboard: { tables: [], activeOrders: [], readyOrders: [], servedOrders: [] },
    ws: null,
    reconnectDelayMs: 1000,
    reconnectTimer: null,
  };

  const el = (id) => document.getElementById(id);

  function setWsStatus(connected, text) {
    el("wsDot").className = "dot " + (connected ? "online" : "offline");
    el("wsLabel").textContent = text;
    el("syncBtn").disabled = !connected;
  }

  function showToast(msg) {
    const banner = el("toastBanner");
    banner.textContent = msg;
    banner.classList.remove("hidden");
    window.setTimeout(() => banner.classList.add("hidden"), 5000);
  }

  function showError(msg) {
    const err = el("dashboardError");
    if (!msg) {
      err.classList.add("hidden");
      err.textContent = "";
      return;
    }
    err.textContent = msg;
    err.classList.remove("hidden");
  }

  async function apiRequest(path, options = {}) {
    const headers = { Accept: "application/json", ...(options.headers || {}) };
    if (state.token) {
      headers.Authorization = "Bearer " + state.token;
    }
    if (state.restaurantId) {
      headers["X-Restaurant-Id"] = String(state.restaurantId);
    }
    if (options.body !== undefined) {
      headers["Content-Type"] = "application/json";
    }
    const resp = await fetch(API_BASE + path, {
      method: options.method || "GET",
      headers,
      body: options.body !== undefined ? JSON.stringify(options.body) : undefined,
    });
    const data = await resp.json().catch(() => ({}));
    if (!resp.ok) {
      const msg = (data && data.error && data.error.message) || `Request failed (${resp.status})`;
      throw new Error(msg);
    }
    return data;
  }

  function clearChildren(node) {
    while (node.firstChild) {
      node.removeChild(node.firstChild);
    }
  }

  function renderReadyOrders() {
    const grid = el("readyGrid");
    clearChildren(grid);
    const ready = state.dashboard.readyOrders || [];
    el("readyCountBadge").textContent = `${ready.length} READY`;

    if (ready.length === 0) {
      const empty = document.createElement("p");
      empty.className = "muted";
      empty.textContent = "No ready orders waiting for pickup.";
      grid.appendChild(empty);
      return;
    }

    ready.forEach((ord) => {
      const card = document.createElement("div");
      card.className = "ready-card";

      const title = document.createElement("strong");
      title.textContent = `${ord.orderNumber} (${ord.tableName || "Counter"})`;

      const itemsSummary = document.createElement("p");
      itemsSummary.className = "muted";
      itemsSummary.textContent = (ord.items || [])
        .map((i) => `${i.quantity}x ${i.itemName}`)
        .join(", ");

      const btn = document.createElement("button");
      btn.className = "btn btn-success btn-sm";
      btn.textContent = "Mark Served";
      btn.addEventListener("click", () => handleServeOrder(ord.orderId));

      card.append(title, itemsSummary, btn);
      grid.appendChild(card);
    });
  }

  function renderTables() {
    const grid = el("tablesGrid");
    clearChildren(grid);
    const tables = state.dashboard.tables || [];

    if (tables.length === 0) {
      const empty = document.createElement("p");
      empty.className = "muted";
      empty.textContent = "No dining tables configured.";
      grid.appendChild(empty);
      return;
    }

    tables.forEach((t) => {
      const card = document.createElement("div");
      card.className = "table-card";

      const header = document.createElement("div");
      header.style.display = "flex";
      header.style.justifyContent = "space-between";
      header.style.alignItems = "center";

      const name = document.createElement("strong");
      name.textContent = `${t.tableName} (${t.capacity} seats)`;

      const badge = document.createElement("span");
      const statusLower = String(t.status || "AVAILABLE").toLowerCase();
      badge.className = `badge badge-${statusLower}`;
      badge.textContent = t.status;
      header.append(name, badge);

      const meta = document.createElement("p");
      meta.className = "muted";
      meta.textContent = `Active orders: ${t.activeOrderCount || 0} | Ready: ${t.readyOrderCount || 0}`;

      const select = document.createElement("select");
      ["AVAILABLE", "OCCUPIED", "RESERVED", "INACTIVE"].forEach((st) => {
        const opt = document.createElement("option");
        opt.value = st;
        opt.textContent = st;
        if (st === t.status) opt.selected = true;
        select.appendChild(opt);
      });
      select.addEventListener("change", (e) => handleTableStatusChange(t.tableId, e.target.value));

      card.append(header, meta, select);
      grid.appendChild(card);
    });
  }

  function renderOrdersTable() {
    const tbody = el("ordersBody");
    clearChildren(tbody);
    const query = (el("searchInput").value || "").trim().toLowerCase();
    const statusFilter = el("statusFilter").value;

    const filtered = (state.dashboard.activeOrders || []).filter((o) => {
      if (statusFilter && o.status !== statusFilter) return false;
      if (!query) return true;
      return (
        String(o.orderNumber || "").toLowerCase().includes(query) ||
        String(o.tableName || "").toLowerCase().includes(query)
      );
    });

    if (filtered.length === 0) {
      const tr = document.createElement("tr");
      const td = document.createElement("td");
      td.colSpan = 7;
      td.className = "muted";
      td.textContent = "No matching active or served orders.";
      tr.appendChild(td);
      tbody.appendChild(tr);
      return;
    }

    filtered.forEach((o) => {
      const tr = document.createElement("tr");
      const cells = [
        o.orderNumber,
        o.tableName || "Counter",
        o.orderSource,
        String((o.items || []).length),
        `${o.currency} ${o.totalAmount}`,
        o.status,
      ];
      cells.forEach((text) => {
        const td = document.createElement("td");
        td.textContent = text;
        tr.appendChild(td);
      });

      const actionTd = document.createElement("td");
      if (o.status === "READY") {
        const btn = document.createElement("button");
        btn.className = "btn btn-success btn-sm";
        btn.textContent = "Serve";
        btn.addEventListener("click", () => handleServeOrder(o.orderId));
        actionTd.appendChild(btn);
      } else {
        actionTd.textContent = "-";
      }
      tr.appendChild(actionTd);
      tbody.appendChild(tr);
    });
  }

  function renderDashboard() {
    const tables = state.dashboard.tables || [];
    const active = state.dashboard.activeOrders || [];
    const ready = state.dashboard.readyOrders || [];
    el("kpiTotalTables").textContent = String(tables.length);
    el("kpiAvailableTables").textContent = String(
      tables.filter((t) => t.status === "AVAILABLE").length
    );
    el("kpiActiveOrders").textContent = String(active.length);
    el("kpiReadyOrders").textContent = String(ready.length);

    renderReadyOrders();
    renderTables();
    renderOrdersTable();
  }

  async function refreshDashboard() {
    if (!state.token) return;
    try {
      showError("");
      const data = await apiRequest("/waiter/dashboard");
      state.dashboard = {
        tables: data.tables || [],
        activeOrders: data.activeOrders || [],
        readyOrders: data.readyOrders || [],
        servedOrders: data.servedOrders || [],
      };
      renderDashboard();
    } catch (err) {
      showError(err.message);
    }
  }

  async function handleServeOrder(orderId) {
    try {
      await apiRequest(`/waiter/orders/${orderId}/serve`, { method: "POST", body: {} });
      showToast(`Order #${orderId} marked SERVED`);
      await refreshDashboard();
    } catch (err) {
      showError(err.message);
    }
  }

  async function handleTableStatusChange(tableId, status) {
    try {
      await apiRequest(`/waiter/tables/${tableId}/status`, {
        method: "PATCH",
        body: { status },
      });
      await refreshDashboard();
    } catch (err) {
      showError(err.message);
      await refreshDashboard();
    }
  }

  function connectWebSocket() {
    if (!state.token) return;
    if (state.ws) {
      try { state.ws.close(); } catch {}
    }
    const proto = window.location.protocol === "https:" ? "wss:" : "ws:";
    const restParam = state.restaurantId
      ? `&restaurantId=${encodeURIComponent(state.restaurantId)}`
      : "";
    const wsUrl = `${proto}//${window.location.host}/ws/waiter?token=${encodeURIComponent(state.token)}${restParam}`;
    const ws = new WebSocket(wsUrl);
    state.ws = ws;

    ws.onopen = () => {
      state.reconnectDelayMs = 1000;
      setWsStatus(true, "WebSocket: Connected");
    };

    ws.onmessage = (evt) => {
      try {
        const msg = JSON.parse(evt.data);
        if (msg.type === "CONNECTED" || msg.type === "SYNC_SNAPSHOT") {
          state.dashboard = {
            tables: msg.tables || [],
            activeOrders: msg.activeOrders || [],
            readyOrders: msg.readyOrders || [],
            servedOrders: msg.servedOrders || [],
          };
          renderDashboard();
        } else if (msg.type === "ORDER_READY") {
          showToast(`Order Ready: ${msg.orderNumber || "#" + msg.orderId} (${msg.tableName || "Counter"})`);
          refreshDashboard();
        } else if ((msg.type && msg.type.startsWith("ORDER_")) || msg.type === "NEW_ORDER") {
          refreshDashboard();
        }
      } catch {}
    };

    ws.onclose = () => {
      setWsStatus(false, "WebSocket: Reconnecting...");
      if (state.token) {
        window.clearTimeout(state.reconnectTimer);
        state.reconnectTimer = window.setTimeout(() => {
          state.reconnectDelayMs = Math.min(state.reconnectDelayMs * 2, 15000);
          connectWebSocket();
        }, state.reconnectDelayMs);
      }
    };
  }

  function enterWorkspace() {
    el("loginPanel").classList.add("hidden");
    el("workspaceContent").classList.remove("hidden");
    el("logoutBtn").classList.remove("hidden");
    el("userChip").textContent = state.userLabel || "Waiter";
    el("userChip").classList.remove("hidden");
    refreshDashboard();
    connectWebSocket();
  }

  function logout() {
    state.token = "";
    state.restaurantId = "";
    state.userLabel = "";
    sessionStorage.clear();
    window.clearTimeout(state.reconnectTimer);
    if (state.ws) {
      try { state.ws.close(); } catch {}
      state.ws = null;
    }
    setWsStatus(false, "WebSocket: Disconnected");
    el("workspaceContent").classList.add("hidden");
    el("logoutBtn").classList.add("hidden");
    el("userChip").classList.add("hidden");
    el("restaurantBadge").textContent = "Not signed in";
    el("loginPanel").classList.remove("hidden");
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
      const activeM = memberships.find((m) => m.status === "ACTIVE") || memberships[0];
      state.restaurantId = activeM ? String(activeM.restaurantId) : "";
      state.userLabel = `${(data.user && data.user.name) || "Staff"} (${activeM ? activeM.role : ""})`;
      el("restaurantBadge").textContent = activeM ? activeM.restaurantName : "Workspace";

      sessionStorage.setItem("waiter_access_token", state.token);
      sessionStorage.setItem("waiter_restaurant_id", state.restaurantId);
      sessionStorage.setItem("waiter_user_label", state.userLabel);
      enterWorkspace();
    } catch (err) {
      errEl.textContent = err.message;
      errEl.classList.remove("hidden");
    }
  });

  el("logoutBtn").addEventListener("click", logout);
  el("refreshBtn").addEventListener("click", refreshDashboard);
  el("syncBtn").addEventListener("click", () => {
    if (state.ws && state.ws.readyState === WebSocket.OPEN) {
      state.ws.send(JSON.stringify({ action: "SYNC" }));
    }
  });
  el("searchInput").addEventListener("input", renderOrdersTable);
  el("statusFilter").addEventListener("change", renderOrdersTable);

  if (state.token) {
    enterWorkspace();
  }
})();
