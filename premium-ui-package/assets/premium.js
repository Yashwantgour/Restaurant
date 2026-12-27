/* UI-only: no authentication, fetch, or business logic. */
(() => {
  "use strict";
  const key = "restrocloud.ui.theme.v1";
  const root = document.documentElement;
  let theme = "light";
  try { if (localStorage.getItem(key) === "dark") theme = "dark"; } catch (_) {}
  root.dataset.rcTheme = theme;
  function button(label, cls) {
    const b = document.createElement("button");
    b.type = "button"; b.className = "rc-tool " + cls; b.textContent = label;
    return b;
  }
  function setup() {
    const header = document.querySelector(".topbar, .cust-header, .hero-top");
    if (!header) return;
    const tools = document.createElement("div");
    tools.className = header.classList.contains("hero-top") ? "rc-hub-tools" : "rc-tools";
    const toggle = button("", "rc-theme-toggle");
    const label = () => {
      toggle.textContent = theme === "dark" ? "Light mode" : "Dark mode";
      toggle.setAttribute("aria-pressed", String(theme === "dark"));
    };
    label();
    toggle.addEventListener("click", () => {
      theme = theme === "dark" ? "light" : "dark";
      root.dataset.rcTheme = theme;
      try { localStorage.setItem(key, theme); } catch (_) {}
      label();
    });
    tools.append(toggle);
    const sidebar = document.querySelector(".sidebar");
    if (sidebar) {
      const home = document.createElement("a");
      home.href = "/"; home.className = "rc-tool"; home.textContent = "Workspace home";
      tools.prepend(home);
      const nav = sidebar.querySelector(".nav-links");
      if (nav) {
        const menu = button("Menu", "rc-menu-toggle");
        const small = window.matchMedia("(max-width:900px)");
        function collapsed(value) {
          sidebar.classList.toggle("rc-collapsed", value);
          menu.setAttribute("aria-expanded", String(!value));
        }
        collapsed(small.matches);
        menu.addEventListener("click", () => collapsed(!sidebar.classList.contains("rc-collapsed")));
        if (small.addEventListener) small.addEventListener("change", e => collapsed(e.matches));
        sidebar.prepend(menu);
        const links = [...nav.querySelectorAll("a.nav-item")];
        function active() {
          const match = links.find(a => a.getAttribute("href") === location.hash);
          if (!match) return;
          for (const a of links) {
            a.classList.toggle("active", a === match);
            if (a === match) a.setAttribute("aria-current", "location");
            else a.removeAttribute("aria-current");
          }
        }
        for (const a of links) {
          const dot = document.createElement("span"); dot.className = "rc-nav-dot"; dot.setAttribute("aria-hidden", "true");
          a.prepend(dot);
          a.addEventListener("click", () => { if (small.matches) collapsed(true); });
        }
        window.addEventListener("hashchange", active); active();
      }
    }
    header.append(tools);
  }
  if (document.readyState === "loading") document.addEventListener("DOMContentLoaded", setup, {once:true});
  else setup();
})();
