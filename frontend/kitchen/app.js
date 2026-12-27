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
    accessToken: sessionStorage.getItem("kds_access_token") || "",
    user: JSON.parse(sessionStorage.getItem("kds_user") || "null"),
    memberships: JSON.parse(sessionStorage.getItem("kds_memberships") || "[]"),
    restaurantId: sessionStorage.getItem("kds_restaurant_id") || "",
    tickets: [],
    boardReady: false,
    ws: null,
    reconnectDelayMs: 1000,
    reconnectTimer: null,
    generation: 0,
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
    wsDot: document.getElementById("wsDot"),
    wsLabel: document.getElementById("wsLabel"),
    syncBtn: document.getElementById("syncBtn"),
    refreshBtn: document.getElementById("refreshBtn"),
    logoutBtn: document.getElementById("logoutBtn"),
    toastBanner: document.getElementById("toastBanner"),
  };

  function setWsStatus(connected, label) {
    els.wsDot.className = "dot " + (connected ? "online" : "offline");
    els.wsLabel.textContent = label;
    els.syncBtn.disabled = !connected;
  }

  function showToast(msg, isError = false) {
    els.toastBanner.textContent = msg;
    els.toastBanner.className = isError ? "toast error" : "toast";
    els.toastBanner.classList.remove("hidden");
    window.setTimeout(() => els.toastBanner.classList.add("hidden"), 5000);
  }

  function clearBoardState() {
    state.generation += 1;
    state.tickets = [];
    state.boardReady = false;
    renderBoard();
  }

  async function api(path, options = {}) {
    const reqRestId = state.restaurantId;
    const headers = { Accept: "application/json", ...(options.headers || {}) };
    if (state.accessToken) headers.Authorization = `Bearer ${state.accessToken}`;
    if (reqRestId) headers["X-Restaurant-Id"] = String(reqRestId);
    if (options.body !== undefined && !headers["Content-Type"]) {
      headers["Content-Type"] = "application/json";
    }
    const resp = await fetch(`/api/v1${path}`, {
      method: options.method || "GET",
      headers,
      body: options.body !== undefined ? JSON.stringify(options.body) : undefined,
    });
    const data = await resp.json().catch(() => ({}));
    if (!resp.ok) {
      throw new Error(data?.error?.message || `Request failed (${resp.status})`);
    }
    return data;
  }

  function formatElapsed(isoStr) {
    if (!isoStr) return "0m";
    const parsed = Date.parse(isoStr);
    if (Number.isNaN(parsed)) return "—";
    const diffSec = Math.max(0, Math.floor((Date.now() - parsed) / 1000));
    const mins = Math.floor(diffSec / 60);
    const secs = diffSec % 60;
    return `${mins}m ${String(secs).padStart(2, "0")}s`;
  }

  function buildTicketCard(t) {
    const itemsHtml = (t.items || [])
      .map((it) => {
        const variant = it.variantName ? ` (${esc(it.variantName)})` : "";
        const addons = (it.addons || []).length
          ? `<div class="muted">+ ${esc(it.addons.map((a) => a.addonName).join(", "))}</div>`
          : "";
        const note = it.notes ? `<div class="muted">Note: ${esc(it.notes)}</div>` : "";
        return `<li><strong>${esc(it.quantity)}x ${esc(it.itemName)}${variant}</strong>${addons}${note}</li>`;
      })
      .join("");

    const orderNote = t.notes ? `<div class="ticket-note">${esc(t.notes)}</div>` : "";
    const disabledAttr = state.boardReady ? "" : "disabled";

    let actionsHtml = "";
    if (t.status === "PENDING") {
      actionsHtml = `
        <button type="button" class="btn btn-secondary btn-sm" data-status-ticket="${t.ticketId}" data-next="ACCEPTED" ${disabledAttr}>Accept</button>
        <button type="button" class="btn btn-warn btn-sm" data-start-ticket="${t.ticketId}" ${disabledAttr}>Start Prep</button>
      `;
    } else if (t.status === "ACCEPTED") {
      actionsHtml = `
        <button type="button" class="btn btn-warn btn-sm" data-start-ticket="${t.ticketId}" ${disabledAttr}>Start Prep</button>
      `;
    } else if (t.status === "PREPARING") {
      actionsHtml = `
        <button type="button" class="btn btn-success btn-sm" data-ready-ticket="${t.ticketId}" ${disabledAttr}>Mark Ready</button>
      `;
    } else if (t.status === "READY") {
      actionsHtml = `<span class="muted">Awaiting Waiter Pickup</span>`;
    }

    return `
      <article class="ticket-card" data-ticket-id="${t.ticketId}">
        <div class="ticket-top">
          <strong>${esc(t.orderNumber)} • ${esc(t.tableName || "Counter")}</strong>
          <span class="ticket-timer" data-created-at="${esc(t.createdAt)}">${esc(formatElapsed(t.createdAt))}</span>
        </div>
        <div class="ticket-meta">Ticket #${esc(t.ticketId)} • ${esc(t.orderSource || "DINE_IN")}</div>
        ${orderNote}
        <ul class="ticket-items">${itemsHtml || '<li class="muted">No items</li>'}</ul>
        <div class="ticket-actions">${actionsHtml}</div>
      </article>
    `;
  }

  function renderBoard() {
    const byStatus = {
      PENDING: [],
      ACCEPTED: [],
      PREPARING: [],
      READY: [],
    };
    (state.tickets || []).forEach((t) => {
      // Defensive guard for both HTTP results and WebSocket snapshots.
      if (["SERVED", "COMPLETED", "CANCELLED"].includes(t.orderStatus)) return;
      if (byStatus[t.status]) {
        byStatus[t.status].push(t);
      }
    });

    document.getElementById("kpiPending").textContent = String(byStatus.PENDING.length);
    document.getElementById("kpiAccepted").textContent = String(byStatus.ACCEPTED.length);
    document.getElementById("kpiPreparing").textContent = String(byStatus.PREPARING.length);
    document.getElementById("kpiReady").textContent = String(byStatus.READY.length);

    document.getElementById("cntPending").textContent = String(byStatus.PENDING.length);
    document.getElementById("cntAccepted").textContent = String(byStatus.ACCEPTED.length);
    document.getElementById("cntPreparing").textContent = String(byStatus.PREPARING.length);
    document.getElementById("cntReady").textContent = String(byStatus.READY.length);

    const mountCol = (id, list, emptyMsg) => {
      document.getElementById(id).innerHTML = list.length
        ? list.map(buildTicketCard).join("")
        : `<p class="muted">${emptyMsg}</p>`;
    };

    const emptySuffix = state.boardReady ? "" : " (loading...)";
    mountCol("colPending", byStatus.PENDING, "No pending tickets." + emptySuffix);
    mountCol("colAccepted", byStatus.ACCEPTED, "No accepted tickets." + emptySuffix);
    mountCol("colPreparing", byStatus.PREPARING, "Nothing preparing." + emptySuffix);
    mountCol("colReady", byStatus.READY, "No ready tickets." + emptySuffix);
  }

  async function refreshTickets() {
    if (!state.accessToken || !state.restaurantId) return;
    const gen = ++state.generation;
    const restId = state.restaurantId;
    try {
      const data = await api("/kitchen/tickets");
      if (gen !== state.generation || restId !== state.restaurantId) return;
      state.tickets = data.tickets || [];
      state.boardReady = true;
      renderBoard();
    } catch (err) {
      if (gen === state.generation && restId === state.restaurantId) {
        showToast(err.message, true);
      }
    }
  }

  function closeWs() {
    window.clearTimeout(state.reconnectTimer);
    if (state.ws) {
      try {
        state.ws.onclose = null;
        state.ws.close();
      } catch {}
      state.ws = null;
    }
  }

  function connectWebSocket() {
    closeWs();
    if (!state.accessToken || !state.restaurantId) return;

    const targetRestId = state.restaurantId;
    const proto = window.location.protocol === "https:" ? "wss:" : "ws:";
    const url = `${proto}//${window.location.host}/ws/kitchen?token=${encodeURIComponent(
      state.accessToken
    )}&restaurantId=${encodeURIComponent(targetRestId)}`;

    const ws = new WebSocket(url);
    state.ws = ws;

    ws.onopen = () => {
      if (ws !== state.ws) return;
      state.reconnectDelayMs = 1000;
      setWsStatus(true, "WebSocket: Connected");
    };

    ws.onmessage = (event) => {
      if (ws !== state.ws || targetRestId !== state.restaurantId) return;
      try {
        const msg = JSON.parse(event.data);
        if (msg.type === "CONNECTED" || msg.type === "SYNC_SNAPSHOT") {
          state.generation += 1;
          state.tickets = msg.tickets || [];
          state.boardReady = true;
          renderBoard();
        } else if (
          msg.type === "ORDER_CREATED" ||
          msg.type === "NEW_ORDER" ||
          msg.type === "TICKET_CREATED" ||
          (msg.type && msg.type.startsWith("ORDER_"))
        ) {
          if (msg.type === "ORDER_CREATED" || msg.type === "NEW_ORDER") {
            showToast(`New Order Arrived: ${msg.orderNumber || "#" + msg.orderId}`);
          }
          refreshTickets();
        }
      } catch {}
    };

    ws.onclose = () => {
      if (ws !== state.ws) return;
      setWsStatus(false, "WebSocket: Reconnecting...");
      if (state.accessToken && state.restaurantId === targetRestId) {
        window.clearTimeout(state.reconnectTimer);
        state.reconnectTimer = window.setTimeout(() => {
          state.reconnectDelayMs = Math.min(state.reconnectDelayMs * 2, 15000);
          connectWebSocket();
        }, state.reconnectDelayMs);
      }
    };
  }

  function applyAuthUi() {
    const signedIn = Boolean(state.accessToken && state.restaurantId);
    clearBoardState();
    els.loginPanel.classList.toggle("hidden", signedIn);
    els.workspace.classList.toggle("hidden", !signedIn);
    els.logoutBtn.classList.toggle("hidden", !signedIn);
    els.refreshBtn.disabled = !signedIn;

    if (signedIn) {
      const activeM =
        (state.memberships || []).find((m) => String(m.restaurantId) === String(state.restaurantId)) || {};
      els.restaurantBadge.textContent = activeM.restaurantName || `Workspace #${state.restaurantId}`;
      els.userChip.textContent = `${state.user?.name || state.user?.email || "Kitchen"} (${activeM.role || "CHEF"})`;
      els.userChip.classList.remove("hidden");
      if (window.WorkspacePortal) {
        window.WorkspacePortal.mountWorkspaceSwitcher({
          container: els.workspaceSwitcher,
          memberships: state.memberships,
          activeRestaurantId: state.restaurantId,
          onSwitch: (chosen) => {
            state.restaurantId = String(chosen.restaurantId);
            sessionStorage.setItem("kds_restaurant_id", state.restaurantId);
            applyAuthUi();
          },
        });
      }
      refreshTickets();
      connectWebSocket();
    } else {
      closeWs();
      setWsStatus(false, "WebSocket: Disconnected");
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
        throw new Error("No active restaurant workspace found for this account.");
      }
      state.accessToken = data.accessToken || "";
      state.user = data.user || null;
      state.memberships = memberships;
      state.restaurantId = String(activeM.restaurantId);
      sessionStorage.setItem("kds_access_token", state.accessToken);
      sessionStorage.setItem("kds_user", JSON.stringify(state.user));
      sessionStorage.setItem("kds_memberships", JSON.stringify(state.memberships));
      sessionStorage.setItem("kds_restaurant_id", state.restaurantId);
      applyAuthUi();
    } catch (err) {
      els.loginError.textContent = err.message;
      els.loginError.classList.remove("hidden");
    }
  });

  document.getElementById("boardSection").addEventListener("click", async (e) => {
    if (!state.boardReady) return;
    const startId = e.target.getAttribute("data-start-ticket");
    const readyId = e.target.getAttribute("data-ready-ticket");
    const statusId = e.target.getAttribute("data-status-ticket");
    try {
      if (startId) {
        await api(`/kitchen/tickets/${Number(startId)}/start`, { method: "POST", body: {} });
        showToast(`Ticket #${startId} moved to PREPARING`);
        await refreshTickets();
      } else if (readyId) {
        await api(`/kitchen/tickets/${Number(readyId)}/ready`, { method: "POST", body: {} });
        showToast(`Ticket #${readyId} marked READY`);
        await refreshTickets();
      } else if (statusId) {
        const nextStatus = e.target.getAttribute("data-next");
        await api(`/kitchen/tickets/${Number(statusId)}/status`, {
          method: "PATCH",
          body: { status: nextStatus },
        });
        showToast(`Ticket #${statusId} moved to ${nextStatus}`);
        await refreshTickets();
      }
    } catch (err) {
      showToast(err.message, true);
    }
  });

  els.refreshBtn.addEventListener("click", refreshTickets);
  els.syncBtn.addEventListener("click", () => {
    if (state.ws && state.ws.readyState === WebSocket.OPEN) {
      state.ws.send(JSON.stringify({ action: "SYNC" }));
      showToast("Live ticket state synced.");
    }
  });
  els.logoutBtn.addEventListener("click", () => {
    state.generation += 1;
    state.accessToken = "";
    state.user = null;
    state.memberships = [];
    state.restaurantId = "";
    sessionStorage.removeItem("kds_access_token");
    sessionStorage.removeItem("kds_user");
    sessionStorage.removeItem("kds_memberships");
    sessionStorage.removeItem("kds_restaurant_id");
    applyAuthUi();
  });

  window.setInterval(() => {
    document.querySelectorAll(".ticket-timer[data-created-at]").forEach((node) => {
      node.textContent = formatElapsed(node.getAttribute("data-created-at"));
    });
  }, 1000);

  applyAuthUi();
})();
