/* RestroCloud Enterprise UI 2.0 — presentation-only enhancements.
   No API calls, credentials, session, entitlement or business state changes. */
(() => {
  "use strict";
  const root = document.documentElement;
  const THEME = "restrocloud.ui.theme.v1";
  const read = (key) => { try { return localStorage.getItem(key); } catch (_) { return null; } };
  const write = (key, value) => { try { localStorage.setItem(key, value); } catch (_) {} };
  root.dataset.rcTheme = read(THEME) === "dark" ? "dark" : "light";
  const page = location.pathname.split("/").filter(Boolean)[0] || "portal";
  root.dataset.rcPage = page.replace(".html", "") === "index" ? "portal" : page;
  const portals = [
    ["/", "Workspace hub", "All workspaces"],
    ["/owner/", "Owner dashboard", "Orders, menu, team & tables"],
    ["/kitchen/", "Kitchen display", "Preparation & tickets"],
    ["/waiter/", "Waiter console", "Tables & service"],
    ["/cashier/", "Cashier & billing", "Checkout, receipts & refunds"],
    ["/inventory/", "Inventory", "Stock, recipes & suppliers"],
    ["/reports/", "Reports", "Sales & analytics"],
    ["/subscriptions/", "Plans & quotas", "Subscription & usage"],
    ["/customer/", "Digital menu", "Customer ordering"],
    ["/admin/", "Platform admin", "Restaurants & plan catalog"]
  ];
  const el = (tag, cls, label) => {
    const node = document.createElement(tag);
    if (cls) node.className = cls;
    if (label !== undefined) node.textContent = label;
    return node;
  };
  const btn = (label, cls = "rc-tool") => {
    const node = el("button", cls, label); node.type = "button"; return node;
  };
  const anchor = (href, label, cls) => {
    const node = el("a", cls, label); node.href = href; return node;
  };
  const shown = (node) => !!node && node.getClientRects().length > 0;
  const watch = (node, update, options = {childList:true,subtree:true,characterData:true}) => {
    if (!node) return; new MutationObserver(update).observe(node, options); update();
  };
  function palette(openButton, links) {
    if (typeof HTMLDialogElement === "undefined" || !HTMLDialogElement.prototype.showModal) return;
    const dialog = el("dialog", "rc-palette");
    dialog.setAttribute("aria-label", "Navigate workspaces");
    const heading = el("div", "rc-palette-head");
    heading.append(el("h3", "", "Navigate"));
    const close = btn("Close"); close.addEventListener("click", () => dialog.close()); heading.append(close);
    const input = el("input", "rc-palette-input"); input.type = "search";
    input.placeholder = "Search pages or sections…"; input.setAttribute("aria-label", "Search navigation");
    const results = el("div", "rc-palette-results"); results.setAttribute("aria-label", "Navigation results");
    dialog.append(heading, input, results); document.body.append(dialog);
    function items() {
      const sections = links
        .filter(a => shown(document.getElementById(a.getAttribute("href").slice(1))))
        .map(a => [a.getAttribute("href"), a.textContent.trim(), "Current workspace"]);
      return [...sections, ...portals.filter(([href]) => !window.RoleAccess || window.RoleAccess.allowsLink(href))];
    }
    function render() {
      const q = input.value.toLowerCase().trim();
      results.replaceChildren();
      const matches = items().filter(item => item.join(" ").toLowerCase().includes(q));
      matches.forEach(([href, label, description]) => {
        const a = anchor(href, label, "rc-palette-link");
        a.append(el("small", "", description));
        a.addEventListener("click", () => dialog.close());
        results.append(a);
      });
      if (!matches.length) results.append(el("p", "muted", "No matching pages or sections."));
    }
    let previousFocus;
    function open() {
      if (dialog.open || document.querySelector("dialog[open], .modal:not(.hidden)")) return;
      previousFocus = document.activeElement; input.value = ""; render(); dialog.showModal(); input.focus();
    }
    openButton.hidden = false;
    openButton.addEventListener("click", open);
    input.addEventListener("input", render);
    dialog.addEventListener("keydown", event => {
      const list = [...results.querySelectorAll("a")];
      if (event.key === "ArrowDown" || event.key === "ArrowUp") {
        event.preventDefault();
        const index = list.indexOf(document.activeElement);
        const next = index < 0 ? (event.key === "ArrowDown" ? 0 : list.length - 1) : index + (event.key === "ArrowDown" ? 1 : -1);
        if (next >= 0 && next < list.length) list[next].focus(); else input.focus();
      } else if (event.key === "Enter" && document.activeElement === input && list.length) {
        event.preventDefault(); list[0].click();
      }
    });
    dialog.addEventListener("close", () => { if (previousFocus?.isConnected) previousFocus.focus(); });
    document.addEventListener("keydown", event => {
      if ((event.ctrlKey || event.metaKey) && event.key.toLowerCase() === "k") {
        event.preventDefault(); open();
      }
    });
  }
  function ownerOverview() {
    const section = document.getElementById("overviewSection");
    const table = document.getElementById("recentOrdersBody");
    if (root.dataset.rcPage !== "owner" || !section || !table) return;
    const layout = el("div", "rc-overview-grid");
    const shortcuts = el("article", "card rc-overview-card");
    shortcuts.append(el("h3", "", "Manage your restaurant"));
    const quick = el("div", "rc-shortcuts");
    [["#menuSection","Menu builder","Manage items & categories"],["#tablesSection","Tables & QR","Manage dining tables"],["#employeesSection","Team & roles","Manage staff access"],["/reports/","Sales reports","Open analytics"],["/subscriptions/","Plans & usage","Check your subscription"]].forEach(([href,name,desc]) => {
      const a = anchor(href,name,"rc-shortcut"); a.append(el("small","",desc)); quick.append(a);
    });
    shortcuts.append(quick);
    const summary = el("article", "card rc-overview-card rc-order-summary");
    summary.append(el("h3", "", "Order status breakdown"));
    const caption = el("p", "muted", "Based on orders shown in the table below.");
    const content = el("div", "rc-order-bars"); summary.append(caption, content);
    layout.append(shortcuts, summary);
    section.querySelector(".stats-grid")?.after(layout);
    watch(table, () => {
      const counts = new Map();
      for (const row of table.rows) {
        if (row.cells.length !== 8) continue;
        const status = row.cells[3].textContent.trim().toUpperCase();
        if (!status) continue;
        counts.set(status, (counts.get(status) || 0) + 1);
        row.cells[3].querySelector(".badge")?.setAttribute("data-rc-status", status);
      }
      const total = [...counts.values()].reduce((a,b) => a+b,0);
      content.replaceChildren();
      if (!total) { content.append(el("p", "rc-empty", "No orders to display yet.")); return; }
      for (const [status,count] of counts) {
        const line = el("div", "rc-order-line");
        const label = el("div", "rc-order-label"); label.append(el("span","",status),el("strong","",String(count)));
        const track = el("div","rc-order-track");
        const fill = el("div","rc-order-fill"); fill.dataset.rcStatus = status;
        fill.style.width = (count / total * 100) + "%"; track.append(fill); line.append(label,track); content.append(line);
      }
    });
  }
  function waiterFilter() {
    const grid = document.getElementById("tablesGrid");
    if (root.dataset.rcPage !== "waiter" || !grid) return;
    const controls = el("div", "rc-table-controls");
    const label = el("label", "", "Filter tables by status");
    const select = el("select"); select.setAttribute("aria-label", "Filter tables by status");
    ["ALL","AVAILABLE","OCCUPIED","RESERVED","INACTIVE"].forEach(status => {
      const option = el("option","",status === "ALL" ? "All statuses" : status); option.value = status; select.append(option);
    });
    label.append(select);
    const summary = el("span","muted"); summary.setAttribute("role","status");
    controls.append(label,summary); grid.before(controls);
    function apply() {
      const cards = [...grid.querySelectorAll(".table-card")];
      let visible = 0;
      for (const card of cards) {
        const status = card.querySelector(".badge")?.textContent.trim().toUpperCase();
        const match = select.value === "ALL" || status === select.value;
        card.classList.toggle("rc-filtered",!match);
        if (match) visible++;
      }
      summary.textContent = visible + " of " + cards.length + " tables";
    }
    select.addEventListener("change", apply); watch(grid, apply);
  }
  function setup() {
    const header = document.querySelector(".topbar, .cust-header, .hero-top");
    if (!header) return;
    if (header.classList.contains("cust-header")) root.dataset.rcPage = "customer";
    const sidebar = document.querySelector(".sidebar");
    const tools = el("div", "rc-tools");
    const toggle = btn("");
    function themeLabel() {
      const dark = root.dataset.rcTheme === "dark";
      toggle.textContent = dark ? "☀ Light" : "☾ Dark";
      toggle.setAttribute("aria-label", dark ? "Switch to light mode" : "Switch to dark mode");
      toggle.setAttribute("aria-pressed", String(dark));
    }
    themeLabel();
    toggle.addEventListener("click", () => {
      root.dataset.rcTheme = root.dataset.rcTheme === "dark" ? "light" : "dark";
      write(THEME, root.dataset.rcTheme); themeLabel();
    });
    if (root.dataset.rcPage !== "customer") {
      const search = btn("Search pages · Ctrl/⌘ K", "rc-tool rc-search");
      search.hidden = true; tools.append(search);
      palette(search, [...(sidebar?.querySelectorAll(".nav-links a[href^='#']") || [])]);
    }
    tools.append(toggle);
    if (sidebar) {
      const nav = sidebar.querySelector(".nav-links");
      const links = [...(nav?.querySelectorAll("a.nav-item") || [])];
      const small = matchMedia("(max-width: 900px)");
      const shell = sidebar.closest(".app-shell");
      const menu = btn("Menu", "rc-tool rc-menu-toggle");
      const focus = btn("Hide sidebar", "rc-tool rc-focus-toggle");
      const home = anchor("/", "Workspace hub", "rc-tool rc-home");
      tools.prepend(home, focus); sidebar.prepend(menu);
      if (nav) nav.id = nav.id || "rc-section-navigation";
      menu.setAttribute("aria-controls", nav?.id || "");
      function mobileCollapse(value) {
        sidebar.classList.toggle("rc-collapsed",value); menu.setAttribute("aria-expanded", String(!value));
      }
      function desktopCollapse(value) {
        shell.classList.toggle("rc-focus",value); focus.textContent = value ? "Show sidebar" : "Hide sidebar";
        focus.setAttribute("aria-expanded",String(!value));
      }
      mobileCollapse(small.matches); desktopCollapse(false);
      menu.addEventListener("click", () => mobileCollapse(!sidebar.classList.contains("rc-collapsed")));
      focus.addEventListener("click", () => desktopCollapse(!shell.classList.contains("rc-focus")));
      small.addEventListener("change", event => { mobileCollapse(event.matches); desktopCollapse(false); });
      function active() {
        const match = links.find(a => a.getAttribute("href") === location.hash) || links[0];
        for (const a of links) {
          a.classList.toggle("active",a === match);
          if (a === match) a.setAttribute("aria-current","location"); else a.removeAttribute("aria-current");
        }
      }
      links.forEach(a => {
        a.prepend(el("span","rc-nav-dot")); a.firstChild.setAttribute("aria-hidden","true");
        a.addEventListener("click",() => { if (small.matches) mobileCollapse(true); });
      });
      window.addEventListener("hashchange",active); active();
      if (root.dataset.rcPage === "kitchen" && document.fullscreenEnabled && root.requestFullscreen) {
        const full = btn("Full screen");
        full.addEventListener("click", async () => {
          try { if (document.fullscreenElement) await document.exitFullscreen(); else await root.requestFullscreen(); }
          catch (_) { full.textContent = "Full screen unavailable"; }
        });
        document.addEventListener("fullscreenchange",() => { full.textContent = document.fullscreenElement ? "Exit full screen" : "Full screen"; });
        tools.append(full);
      }
    }
    header.append(tools);
    ownerOverview(); waiterFilter();
  }
  if (document.readyState === "loading") document.addEventListener("DOMContentLoaded",setup,{once:true});
  else setup();
})();
