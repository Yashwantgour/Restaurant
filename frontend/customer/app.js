// Phase 10: use the existing credential-scrubbing customer landing hook.
(() => {
  if (new URL(location.href).searchParams.get("legacy") === "1") return;
  let done = false;
  const forward = landing => {
    if (done) return;
    done = true;
    const target = new URL("/modern/", location.origin);
    target.searchParams.set("customer", "1");
    if (landing?.slug) target.searchParams.set("slug", landing.slug);
    if (landing?.expectsQr) target.hash = new URLSearchParams({qr: landing.qr || ""}).toString();
    location.replace(target.pathname + target.search + target.hash);
  };
  if (typeof window.startCustomerLanding !== "function") throw new Error("Customer landing hook missing.");
  window.startCustomerLanding(forward);
  if (!done) forward({slug: new URL(location.href).searchParams.get("slug") || ""});
})();
if (new URL(location.href).searchParams.get("legacy") === "1") {
(() => {
  const esc = (s) =>
    String(s ?? "")
      .replace(/&/g, "&amp;")
      .replace(/</g, "&lt;")
      .replace(/>/g, "&gt;")
      .replace(/"/g, "&quot;")
      .replace(/'/g, "&#39;");

  const state = {
    slug: "",
    qrToken: "",
    sessionToken: "",
    restaurant: null,
    categories: [],
    selectedCatId: "ALL",
    cart: [],
    pendingIdempotencyKey: "",
    pendingRecoveryToken: "",
    isCheckingOut: false,
    modalItem: null,
    modalQty: 1,
    modalOpener: null,
    activeOrderId: null,
    trackTimer: null,
    lookupGen: 0,
    pendingLookup: null,
  };

  const ORDER_STEPS = ["PLACED", "ACCEPTED", "PREPARING", "READY", "SERVED", "COMPLETED"];
  const lookupBar = document.getElementById("lookupBar");
  const landingStatus = document.getElementById("landingStatus");
  const menuLayout = document.getElementById("menuLayout");

  function showLandingStatus(message, error = false) {
    landingStatus.textContent = message;
    landingStatus.classList.toggle("hidden", !message);
    landingStatus.classList.toggle("error", error);
  }

  function showToast(msg, isError = false) {
    const el = document.getElementById("toastBanner");
    el.textContent = msg;
    el.className = isError ? "toast error" : "toast";
    el.classList.remove("hidden");
    window.setTimeout(() => el.classList.add("hidden"), 5000);
  }

  async function api(path, options = {}) {
    const headers = { Accept: "application/json", ...(options.headers || {}) };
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
      throw Object.assign(new Error(data?.error?.message || `Request failed (${resp.status})`), {
        status: resp.status,
        code: data?.error?.code,
      });
    }
    return data;
  }

  function newIdempotencyKey() {
    if (window.crypto && typeof window.crypto.randomUUID === "function") {
      return window.crypto.randomUUID();
    }
    return "ord-" + Date.now() + "-" + Math.random().toString(16).slice(2);
  }

  function resetRestaurantContext(keepSlug = "") {
    window.clearInterval(state.trackTimer);
    state.trackTimer = null;
    if (state.slug !== keepSlug) {
      state.cart = [];
      state.pendingIdempotencyKey = "";
      document.getElementById("menuSearchInput").value = "";
      document.getElementById("dietFilterSelect").value = "";
    }
    state.selectedCatId = "ALL";
    state.modalItem = null;
    state.activeOrderId = null;
    closeItemModal(false);
    document.getElementById("trackerCard").classList.add("hidden");
    document.getElementById("trackerSummary").innerHTML = "";
    document.getElementById("trackerSteps").innerHTML = "";
    document.getElementById("trackerHistory").innerHTML = "";
    const tableBadge = document.getElementById("tableBadge");
    tableBadge.textContent = "";
    tableBadge.classList.add("hidden");
  }

  function clearDiningContext() {
    resetRestaurantContext(state.slug);
    state.qrToken = "";
    state.sessionToken = "";
    state.pendingIdempotencyKey = "";
    state.pendingRecoveryToken = "";
    document.getElementById("tableContextSubtitle").textContent = "Ordering menu";
  }

  async function loadByParams({ slug, qr = "", expectsQr = Boolean(qr), restoredScan = false }) {
    const pending = state.pendingLookup;
    if (pending?.slug === slug && pending.qr === qr && pending.expectsQr === expectsQr) return;
    const gen = ++state.lookupGen;
    state.pendingLookup = { slug, qr, expectsQr };
    if (state.qrToken !== qr || (!expectsQr && state.slug !== slug)) {
      clearDiningContext();
    }
    menuLayout.classList.add("hidden");
    lookupBar.classList.toggle("hidden", expectsQr || restoredScan);
    showLandingStatus(expectsQr ? "Checking your table QR code…" : slug ? "Loading menu…" : "");
    document.getElementById("restaurantNameHeading").textContent = "Digital Restaurant Menu";
    document.getElementById("tableContextSubtitle").textContent = "Scan your table’s QR code to order.";
    renderCart();
    try {
      if (expectsQr && !qr) {
        throw new Error("This QR code is incomplete. Scan the code on your table or ask staff for help.");
      }
      let resolvedSlug = slug;
      let validatedTable = null;

      if (qr) {
        const val = await api("/public/qr/validate", { headers: { "X-QR-Token": qr } });
        if (gen !== state.lookupGen) return;
        resolvedSlug = val.restaurant?.slug;
        validatedTable = val.table || null;
        if (!val.valid || !resolvedSlug || !validatedTable) {
          throw new Error("This QR code could not be validated. Scan the code on your table.");
        }
        if (slug && slug.toLowerCase() !== resolvedSlug.toLowerCase()) {
          throw new Error("This QR code belongs to a different restaurant. Scan the code on your table.");
        }
        showLandingStatus("Loading your table’s menu…");
      }
      if (!resolvedSlug) return;

      const menuData = await api(`/public/restaurants/${encodeURIComponent(resolvedSlug)}/menu`);
      if (gen !== state.lookupGen) return;

      const newRestaurant = state.slug !== resolvedSlug;
      const sameRestaurantAndQr = !newRestaurant && state.qrToken === (qr || "");
      if (!sameRestaurantAndQr) {
        resetRestaurantContext(resolvedSlug);
        state.qrToken = qr || "";
        state.sessionToken = "";
      }

      state.slug = resolvedSlug;
      state.restaurant = menuData.restaurant || {
        slug: resolvedSlug,
        restaurantName: resolvedSlug,
        currency: "INR",
        taxRatePercent: "0.00",
      };
      state.categories = menuData.categories || [];
      document.getElementById("slugInput").value = resolvedSlug;
      document.getElementById("restaurantNameHeading").textContent =
        state.restaurant.restaurantName || resolvedSlug;

      if (validatedTable || newRestaurant) {
        const notice = document.getElementById("trackingExpiredNotice");
        notice.classList.add("hidden");
        notice.textContent = "";
      }

      if (validatedTable) {
        const badge = document.getElementById("tableBadge");
        badge.textContent = `Table: ${validatedTable.tableName} (${validatedTable.capacity} seats)`;
        badge.classList.remove("hidden");
        document.getElementById("tableContextSubtitle").textContent =
          `Dining at ${state.restaurant.restaurantName}`;
      } else {
        document.getElementById("tableBadge").classList.add("hidden");
        document.getElementById("tableContextSubtitle").textContent =
          `Ordering menu • Tax ${state.restaurant.taxRatePercent || "0"}% • Currency ${state.restaurant.currency || "INR"}`;
      }

      if (state.qrToken && !state.sessionToken) {
        try {
          const sess = await api(`/public/restaurants/${encodeURIComponent(resolvedSlug)}/table-session`, {
            method: "POST",
            headers: { "X-QR-Token": state.qrToken },
            body: {},
          });
          if (gen !== state.lookupGen) return;
          state.sessionToken = sess.sessionToken || "";
        } catch (err) {
          if (err.code === "INVALID_QR_OR_SESSION" || err.code === "NOT_FOUND") throw err;
          // Session can also be opened seamlessly at order placement time
        }
      }

      if (gen !== state.lookupGen) return;
      const menuUrl = `/customer/?slug=${encodeURIComponent(resolvedSlug)}`;
      history.replaceState({ customerTableScan: Boolean(validatedTable || restoredScan) }, "", menuUrl);
      showLandingStatus(restoredScan ? "Scan your table’s QR code again to order from this menu." : "");
      if (validatedTable) lookupBar.classList.add("hidden");
      menuLayout.classList.remove("hidden");
      renderCategories();
      renderMenuItems();
    } catch (err) {
      if (gen === state.lookupGen) {
        if (expectsQr) clearDiningContext();
        lookupBar.classList.remove("hidden");
        const qrMessage = ["INVALID_QR_CODE", "QR_DISABLED", "INVALID_QR_OR_SESSION"].includes(err.code);
        showLandingStatus(qrMessage ? `${err.message}. Scan the current QR code on your table or ask staff for help.` : err.message, true);
      }
    } finally {
      if (gen === state.lookupGen) {
        state.pendingLookup = null;
        renderCart();
      }
    }
  }

  function renderCategories() {
    const tabs = document.getElementById("categoryTabs");
    const buttons = [
      `<button type="button" class="cat-pill ${state.selectedCatId === "ALL" ? "active" : ""}" data-cat="ALL">All</button>`,
      ...state.categories.map(
        (c) =>
          `<button type="button" class="cat-pill ${String(state.selectedCatId) === String(c.categoryId) ? "active" : ""}" data-cat="${c.categoryId}">${esc(c.name)}</button>`
      ),
    ];
    tabs.innerHTML = buttons.join("");
  }

  function findItemById(itemId) {
    for (const c of state.categories) {
      const hit = (c.items || []).find((i) => Number(i.itemId) === Number(itemId));
      if (hit) return hit;
    }
    return null;
  }

  function renderMenuItems() {
    const search = document.getElementById("menuSearchInput").value.trim().toLowerCase();
    const diet = document.getElementById("dietFilterSelect").value;
    const currency = state.restaurant?.currency || "INR";

    const filteredCats = state.categories
      .filter((c) => state.selectedCatId === "ALL" || String(c.categoryId) === String(state.selectedCatId))
      .map((c) => ({
        ...c,
        items: (c.items || []).filter((it) => {
          const matchDiet = !diet || it.dietaryLabel === diet;
          const matchSearch =
            !search ||
            (it.name || "").toLowerCase().includes(search) ||
            (it.description || "").toLowerCase().includes(search);
          return matchDiet && matchSearch;
        }),
      }))
      .filter((c) => c.items.length > 0);

    const container = document.getElementById("menuItemsContainer");
    if (!filteredCats.length) {
      container.innerHTML = `<div class="card"><p class="muted">No dishes match your filter.</p></div>`;
      return;
    }

    container.innerHTML = filteredCats
      .map(
        (cat) => `
          <section class="cat-section">
            <h3>${esc(cat.name)}</h3>
            <div class="items-grid">
              ${cat.items
                .map((it) => {
                  const avail = it.availabilityStatus === "AVAILABLE";
                  return `
                    <article class="dish-card">
                      <div>
                        <div class="dish-top">
                          <strong>${esc(it.name)}</strong>
                          <span class="diet-tag diet-${esc(it.dietaryLabel)}">${esc(it.dietaryLabel)}</span>
                        </div>
                        <p class="muted">${esc(it.description || "")}</p>
                      </div>
                      <div class="dish-foot">
                        <span class="price-tag">${esc(currency)} ${esc(it.price)}</span>
                        <button type="button" class="btn btn-sm btn-primary" data-pick-item="${it.itemId}" ${avail ? "" : "disabled"}>
                          ${avail ? "Customize / Add" : esc(it.availabilityStatus)}
                        </button>
                      </div>
                    </article>
                  `;
                })
                .join("")}
            </div>
          </section>
        `
      )
      .join("");
  }

  function closeItemModal(restoreFocus = true) {
    const modal = document.getElementById("itemModal");
    modal.classList.add("hidden");
    state.modalItem = null;
    if (restoreFocus && state.modalOpener && typeof state.modalOpener.focus === "function") {
      state.modalOpener.focus();
    }
    state.modalOpener = null;
  }

  function openItemModal(item, openerEl) {
    state.modalItem = item;
    state.modalQty = 1;
    state.modalOpener = openerEl || document.activeElement;
    document.getElementById("modalItemTitle").textContent = item.name;
    document.getElementById("modalItemDesc").textContent = item.description || "";
    document.getElementById("modalNotesInput").value = "";
    document.getElementById("modalQtyValue").textContent = "1";

    const varBlock = document.getElementById("modalVariantsBlock");
    const varList = document.getElementById("modalVariantsList");
    const variants = item.variants || [];
    if (variants.length) {
      varList.innerHTML = variants
        .map(
          (v, idx) => `
            <label class="option-row">
              <span><input type="radio" name="modalVariant" value="${v.variantId}" data-delta="${esc(v.priceDelta)}" data-name="${esc(v.name)}" ${idx === 0 ? "checked" : ""} />${esc(v.name)}</span>
              <span>+${esc(v.priceDelta)}</span>
            </label>
          `
        )
        .join("");
      varBlock.classList.remove("hidden");
    } else {
      varList.innerHTML = "";
      varBlock.classList.add("hidden");
    }

    const addBlock = document.getElementById("modalAddonsBlock");
    const addList = document.getElementById("modalAddonsList");
    const addOns = item.addOns || [];
    if (addOns.length) {
      addList.innerHTML = addOns
        .map(
          (a) => `
            <label class="option-row">
              <span><input type="checkbox" name="modalAddon" value="${a.addonId}" data-price="${esc(a.price)}" data-name="${esc(a.name)}" />${esc(a.name)}</span>
              <span>+${esc(a.price)}</span>
            </label>
          `
        )
        .join("");
      addBlock.classList.remove("hidden");
    } else {
      addList.innerHTML = "";
      addBlock.classList.add("hidden");
    }

    updateModalPrice();
    document.getElementById("itemModal").classList.remove("hidden");
    document.getElementById("closeModalBtn").focus();
  }

  function updateModalPrice() {
    if (!state.modalItem) return;
    let unit = parseFloat(state.modalItem.price || "0");
    const checkedVar = document.querySelector('input[name="modalVariant"]:checked');
    if (checkedVar) unit += parseFloat(checkedVar.getAttribute("data-delta") || "0");
    document.querySelectorAll('input[name="modalAddon"]:checked').forEach((chk) => {
      unit += parseFloat(chk.getAttribute("data-price") || "0");
    });
    const currency = state.restaurant?.currency || "INR";
    document.getElementById("modalPricePreview").textContent = `${currency} ${(unit * state.modalQty).toFixed(2)}`;
  }

  function canCheckout() {
    return state.slug && state.cart.length > 0 && (state.sessionToken || state.qrToken) &&
      !state.pendingLookup && !state.isCheckingOut;
  }

  function renderCart() {
    const list = document.getElementById("cartItemsList");
    const currency = state.restaurant?.currency || "INR";
    const totalCount = state.cart.reduce((acc, c) => acc + c.quantity, 0);
    document.getElementById("cartCountBadge").textContent = `${totalCount} items`;
    document.getElementById("placeOrderBtn").disabled = !canCheckout();

    if (!state.cart.length) {
      list.innerHTML = `<p class="muted">Cart is empty. Tap any dish to customize and add.</p>`;
    } else {
      list.innerHTML = state.cart
        .map(
          (c, idx) => `
            <div class="cart-row">
              <div>
                <strong>${esc(c.quantity)}x ${esc(c.name)}</strong>
                ${c.variantName ? `<div class="muted">${esc(c.variantName)}</div>` : ""}
                ${c.addonNames.length ? `<div class="muted">+ ${esc(c.addonNames.join(", "))}</div>` : ""}
                ${c.notes ? `<div class="muted">Note: ${esc(c.notes)}</div>` : ""}
              </div>
              <div style="text-align:right">
                <div><strong>${esc(currency)} ${(c.unitPrice * c.quantity).toFixed(2)}</strong></div>
                <button type="button" class="btn btn-sm btn-secondary" data-remove-cart="${idx}">Remove</button>
              </div>
            </div>
          `
        )
        .join("");
    }

    const subtotal = state.cart.reduce((acc, c) => acc + c.unitPrice * c.quantity, 0);
    const taxRate = parseFloat(state.restaurant?.taxRatePercent || "0") / 100;
    const tax = subtotal * taxRate;
    document.getElementById("cartSubtotal").textContent = `${currency} ${subtotal.toFixed(2)}`;
    document.getElementById("cartTax").textContent = `${currency} ${tax.toFixed(2)}`;
    document.getElementById("cartTotal").textContent = `${currency} ${(subtotal + tax).toFixed(2)}`;
  }

  function renderOrderTracker(order) {
    if (!order) return;
    document.getElementById("trackerCard").classList.remove("hidden");
    document.getElementById("trackerSummary").innerHTML = `
      <p><strong>${esc(order.orderNumber)}</strong> • ${esc(order.currency)} ${esc(order.totalAmount)}</p>
      <p class="muted">Table: ${esc(order.tableName || "Walk-in / Counter")} • Status: <strong>${esc(order.status)}</strong></p>
    `;
    const activeIdx = ORDER_STEPS.indexOf(order.status);
    document.getElementById("trackerSteps").innerHTML = ORDER_STEPS.map((st, idx) => {
      const cls = idx < activeIdx ? "done" : idx === activeIdx ? "active" : "";
      return `<span class="step-chip ${cls}">${esc(st)}</span>`;
    }).join("");
    document.getElementById("trackerHistory").innerHTML = (order.statusHistory || [])
      .map((h) => `<li>${esc(h.newStatus)} — ${esc(h.createdAt)}</li>`)
      .join("");
  }

  async function refreshTrackedOrder() {
    if (!state.slug || !state.activeOrderId || !state.sessionToken) return;
    const snapSlug = state.slug;
    const snapSession = state.sessionToken;
    const snapOrderId = state.activeOrderId;
    const snapLookupGen = state.lookupGen;
    const isCurrentTracking = () =>
      snapLookupGen === state.lookupGen && state.slug === snapSlug &&
      state.sessionToken === snapSession && state.activeOrderId === snapOrderId;
    try {
      const data = await api(
        `/public/restaurants/${encodeURIComponent(snapSlug)}/orders/${snapOrderId}`,
        { headers: { "X-Session-Token": snapSession } }
      );
      if (isCurrentTracking() && data.order) renderOrderTracker(data.order);
    } catch (err) {
      if (err?.status !== 401 || err.code !== "SESSION_EXPIRED" || !isCurrentTracking()) {
        return;
      }
      // Ignore any checkout or lookup response still in flight for this context.
      ++state.lookupGen;
      state.pendingLookup = null;
      clearDiningContext();
      const toast = document.getElementById("toastBanner");
      toast.textContent = "";
      toast.classList.add("hidden");
      const notice = document.getElementById("trackingExpiredNotice");
      notice.classList.remove("hidden");
      notice.textContent = "Tracking access has expired. Your order is still saved. Scan a table QR code to start a new dining session.";
      renderCart();
    }
  }

  document.getElementById("lookupForm").addEventListener("submit", (e) => {
    e.preventDefault();
    loadByParams({
      slug: document.getElementById("slugInput").value.trim(),
    });
  });

  document.getElementById("categoryTabs").addEventListener("click", (e) => {
    const cat = e.target.getAttribute("data-cat");
    if (!cat) return;
    state.selectedCatId = cat;
    renderCategories();
    renderMenuItems();
  });

  document.getElementById("menuSearchInput").addEventListener("input", renderMenuItems);
  document.getElementById("dietFilterSelect").addEventListener("change", renderMenuItems);

  document.getElementById("menuItemsContainer").addEventListener("click", (e) => {
    const btn = e.target.closest("[data-pick-item]");
    if (!btn) return;
    const item = findItemById(btn.getAttribute("data-pick-item"));
    if (item) openItemModal(item, btn);
  });

  const modalEl = document.getElementById("itemModal");
  modalEl.addEventListener("keydown", (e) => {
    if (modalEl.classList.contains("hidden")) return;
    if (e.key === "Escape") {
      e.preventDefault();
      closeItemModal(true);
      return;
    }
    if (e.key === "Tab") {
      const focusables = modalEl.querySelectorAll(
        'button:not([disabled]), input:not([disabled]), [tabindex]:not([tabindex="-1"])'
      );
      if (!focusables.length) return;
      const first = focusables[0];
      const last = focusables[focusables.length - 1];
      if (e.shiftKey && document.activeElement === first) {
        e.preventDefault();
        last.focus();
      } else if (!e.shiftKey && document.activeElement === last) {
        e.preventDefault();
        first.focus();
      }
    }
  });

  document.getElementById("closeModalBtn").addEventListener("click", () => closeItemModal(true));
  document.getElementById("modalQtyMinus").addEventListener("click", () => {
    state.modalQty = Math.max(1, state.modalQty - 1);
    document.getElementById("modalQtyValue").textContent = String(state.modalQty);
    updateModalPrice();
  });
  document.getElementById("modalQtyPlus").addEventListener("click", () => {
    state.modalQty += 1;
    document.getElementById("modalQtyValue").textContent = String(state.modalQty);
    updateModalPrice();
  });
  modalEl.addEventListener("change", updateModalPrice);

  document.getElementById("modalAddCartBtn").addEventListener("click", () => {
    if (!state.modalItem) return;
    let unitPrice = parseFloat(state.modalItem.price || "0");
    const checkedVar = document.querySelector('input[name="modalVariant"]:checked');
    const variantId = checkedVar ? Number(checkedVar.value) : null;
    const variantName = checkedVar ? checkedVar.getAttribute("data-name") || "" : "";
    if (checkedVar) unitPrice += parseFloat(checkedVar.getAttribute("data-delta") || "0");

    const addonIds = [];
    const addonNames = [];
    document.querySelectorAll('input[name="modalAddon"]:checked').forEach((chk) => {
      addonIds.push(Number(chk.value));
      addonNames.push(chk.getAttribute("data-name") || "");
      unitPrice += parseFloat(chk.getAttribute("data-price") || "0");
    });

    state.cart.push({
      itemId: state.modalItem.itemId,
      name: state.modalItem.name,
      variantId,
      variantName,
      addonIds,
      addonNames,
      notes: document.getElementById("modalNotesInput").value.trim(),
      quantity: state.modalQty,
      unitPrice,
    });
    state.pendingIdempotencyKey = "";
    closeItemModal(true);
    renderCart();
  });

  document.getElementById("cartItemsList").addEventListener("click", (e) => {
    const idx = e.target.getAttribute("data-remove-cart");
    if (idx === null) return;
    state.cart.splice(Number(idx), 1);
    state.pendingIdempotencyKey = "";
    renderCart();
  });

  document.getElementById("checkoutForm").addEventListener("submit", async (e) => {
    e.preventDefault();
    if (!canCheckout()) return;

    const snapSlug = state.slug;
    const snapLookupGen = state.lookupGen;
    const submittedEntries = state.cart.slice();
    if (!state.pendingIdempotencyKey) {
      state.pendingIdempotencyKey = newIdempotencyKey();
      state.pendingRecoveryToken = "";
    }
    const idemKey = state.pendingIdempotencyKey;

    state.isCheckingOut = true;
    renderCart();
    try {
      const payload = {
        items: submittedEntries.map((c) => {
          const entry = { itemId: c.itemId, quantity: c.quantity };
          if (c.variantId) entry.variantId = c.variantId;
          if (c.addonIds.length) entry.addonIds = c.addonIds;
          if (c.notes) entry.notes = c.notes;
          return entry;
        }),
      };
      const headers = { "Idempotency-Key": idemKey };
      if (state.sessionToken) {
        payload.sessionToken = state.sessionToken;
      } else if (state.qrToken) {
        headers["X-QR-Token"] = state.qrToken;
        if (!state.pendingRecoveryToken) {
          const bytes = window.crypto.getRandomValues(new Uint8Array(32));
          state.pendingRecoveryToken = Array.from(bytes, (byte) => byte.toString(16).padStart(2, "0")).join("");
        }
        headers["X-Order-Recovery-Token"] = state.pendingRecoveryToken;
      }
      const notes = document.getElementById("orderNotesInput").value.trim();
      if (notes) payload.notes = notes;

      const cname = document.getElementById("custNameInput").value.trim();
      const cphone = document.getElementById("custPhoneInput").value.trim();
      if (cname || cphone) {
        payload.customer = {};
        if (cname) payload.customer.name = cname;
        if (cphone) payload.customer.phone = cphone;
      }

      const data = await api(`/public/restaurants/${encodeURIComponent(snapSlug)}/orders`, {
        method: "POST",
        headers,
        body: payload,
      });

      if (snapLookupGen !== state.lookupGen || state.slug !== snapSlug) {
        return;
      }

      const submittedSet = new Set(submittedEntries);
      state.cart = state.cart.filter((c) => !submittedSet.has(c));
      state.pendingIdempotencyKey = "";
      state.pendingRecoveryToken = "";

      if (data.sessionToken) state.sessionToken = data.sessionToken;
      state.activeOrderId = data.order?.orderId || null;
      renderCart();
      renderOrderTracker(data.order);
      showToast(`Order ${data.order?.orderNumber || ""} placed!`);

      window.clearInterval(state.trackTimer);
      state.trackTimer = window.setInterval(refreshTrackedOrder, 5000);
    } catch (err) {
      if (snapLookupGen !== state.lookupGen) return;
      if (["SESSION_EXPIRED", "SESSION_CLOSED", "INVALID_QR_OR_SESSION"].includes(err.code)) {
        clearDiningContext();
        showLandingStatus("This dining session is no longer available. Scan the current table QR code to order.", true);
      } else {
        showToast(err.message, true);
      }
    } finally {
      state.isCheckingOut = false;
      renderCart();
    }
  });

  document.getElementById("refreshTrackBtn").addEventListener("click", refreshTrackedOrder);

  const startLanding = window.startCustomerLanding;
  delete window.startCustomerLanding;
  startLanding(loadByParams);
})();

}
