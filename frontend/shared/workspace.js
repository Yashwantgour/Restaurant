(() => {
  const PORTAL_LINKS = [
    { href: "/", label: "Portal Hub" },
    { href: "/owner/", label: "Owner Console" },
    { href: "/kitchen/", label: "Kitchen KDS" },
    { href: "/waiter/", label: "Waiter" },
    { href: "/cashier/", label: "Cashier POS" },
    { href: "/inventory/", label: "Inventory" },
    { href: "/reports/", label: "Reports BI" },
    { href: "/subscriptions/", label: "Plans" },
    { href: "/customer/", label: "Customer Menu" },
    { href: "/admin/", label: "Super Admin" },
  ];

  function escapeHtml(str) {
    return String(str ?? "")
      .replace(/&/g, "&amp;")
      .replace(/</g, "&lt;")
      .replace(/>/g, "&gt;")
      .replace(/"/g, "&quot;")
      .replace(/'/g, "&#39;");
  }

  function renderPortalNav(containerEl, activePrefix) {
    if (!containerEl) return;
    const currentPath = activePrefix || window.location.pathname || "/";
    const block = document.createElement("div");
    block.className = "portal-nav-block";

    const title = document.createElement("div");
    title.className = "portal-nav-title";
    title.textContent = "Workspaces & Portals";
    block.appendChild(title);

    const grid = document.createElement("div");
    grid.className = "portal-nav-grid";

    PORTAL_LINKS.filter(item => !window.RoleAccess || window.RoleAccess.allowsLink(item.href)).forEach((item) => {
      const a = document.createElement("a");
      a.href = item.href;
      a.className = "portal-pill";
      const isCurrent =
        item.href === "/"
          ? currentPath === "/" || currentPath === "/index.html"
          : currentPath.startsWith(item.href);
      if (isCurrent) {
        a.classList.add("current");
      }
      a.textContent = item.label;
      grid.appendChild(a);
    });

    block.appendChild(grid);
    containerEl.appendChild(block);
  }

  function injectPortalStyles() {
    if (document.getElementById("shared-portal-styles")) return;
    const style = document.createElement("style");
    style.id = "shared-portal-styles";
    style.textContent = `
      .portal-nav-block {
        margin-top: 8px;
        padding-top: 12px;
        border-top: 1px solid rgba(255, 255, 255, 0.12);
      }
      .portal-nav-title {
        font-size: 0.72rem;
        text-transform: uppercase;
        letter-spacing: 0.06em;
        color: #94a3b8;
        margin-bottom: 8px;
        font-weight: 600;
      }
      .portal-nav-grid {
        display: flex;
        flex-wrap: wrap;
        gap: 6px;
      }
      .portal-pill {
        display: inline-block;
        padding: 4px 8px;
        border-radius: 6px;
        background: rgba(255, 255, 255, 0.08);
        color: #cbd5e1;
        text-decoration: none;
        font-size: 0.74rem;
        font-weight: 500;
        transition: background 0.15s ease, color 0.15s ease;
      }
      .portal-pill:hover,
      .portal-pill.current {
        background: #2563eb;
        color: #ffffff;
      }
      .workspace-switcher {
        display: flex;
        align-items: center;
        gap: 8px;
      }
      .workspace-switcher select {
        width: auto;
        min-width: 190px;
        padding: 6px 10px;
        border-radius: 999px;
        border: 1px solid #cbd5e1;
        background: #ffffff;
        color: #0f172a;
        font-size: 0.84rem;
        font-weight: 600;
      }
    `;
    document.head.appendChild(style);
  }

  function resolveInitialMembership(memberships, savedId) {
    const list = Array.isArray(memberships) ? memberships : [];
    if (savedId) {
      const bySaved = list.find(
        (m) => String(m.restaurantId) === String(savedId) && m.status === "ACTIVE"
      );
      if (bySaved) return bySaved;
    }
    return list.find((m) => m.status === "ACTIVE") || list[0] || null;
  }

  function mountWorkspaceSwitcher({ container, memberships, activeRestaurantId, onSwitch }) {
    if (!container) return;
    container.innerHTML = "";
    const active = (memberships || []).filter((m) => !m.status || m.status === "ACTIVE");
    if (active.length <= 1) {
      container.classList.add("hidden");
      return;
    }
    const label = document.createElement("span");
    label.className = "muted";
    label.style.fontSize = "0.78rem";
    label.textContent = "Workspace:";

    const select = document.createElement("select");
    select.setAttribute("aria-label", "Active Restaurant Workspace");
    active.forEach((m) => {
      const opt = document.createElement("option");
      opt.value = String(m.restaurantId);
      opt.textContent = `${m.restaurantName || "Workspace #" + m.restaurantId} (${m.role || "STAFF"})`;
      if (String(m.restaurantId) === String(activeRestaurantId)) {
        opt.selected = true;
      }
      select.appendChild(opt);
    });
    select.addEventListener("change", () => {
      const chosen = active.find((m) => String(m.restaurantId) === select.value);
      if (chosen && typeof onSwitch === "function") {
        onSwitch(chosen);
      }
    });

    container.appendChild(label);
    container.appendChild(select);
    container.classList.remove("hidden");
  }

  function initAutoPortalSidebar() {
    injectPortalStyles();
    const sidebarFooter = document.querySelector(".sidebar .sidebar-footer");
    if (sidebarFooter && !sidebarFooter.querySelector(".portal-nav-block")) {
      renderPortalNav(sidebarFooter);
    }
  }

  if (document.readyState === "loading") {
    document.addEventListener("DOMContentLoaded", initAutoPortalSidebar);
  } else {
    initAutoPortalSidebar();
  }

  window.WorkspacePortal = {
    escapeHtml,
    renderPortalNav,
    resolveInitialMembership,
    mountWorkspaceSwitcher,
  };
})();
