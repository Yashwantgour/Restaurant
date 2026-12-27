(() => {
  const els = {
    healthBadge: document.getElementById("healthBadge"),
    authNotice: document.getElementById("authNotice"),
    authError: document.getElementById("authError"),
    registerTab: document.getElementById("registerTab"),
    loginTab: document.getElementById("loginTab"),
    verifyTab: document.getElementById("verifyTab"),
    forgotTab: document.getElementById("forgotTab"),
    requestResetOtpForm: document.getElementById("requestResetOtpForm"),
    resetOtpForm: document.getElementById("resetOtpForm"),
    loginSessionResult: document.getElementById("loginSessionResult"),
    verifyEmailForm: document.getElementById("verifyEmailForm"),
    resendVerificationForm: document.getElementById("resendVerificationForm"),
    acceptInviteForm: document.getElementById("acceptInviteForm"),
    customerLaunchForm: document.getElementById("customerLaunchForm"),
  };

  function escapeHtml(str) {
    return String(str ?? "")
      .replace(/&/g, "&amp;")
      .replace(/</g, "&lt;")
      .replace(/>/g, "&gt;")
      .replace(/"/g, "&quot;")
      .replace(/'/g, "&#39;");
  }

  function showNotice(msg) {
    els.authError.classList.add("hidden");
    els.authNotice.textContent = msg;
    els.authNotice.classList.remove("hidden");
  }

  function showError(msg) {
    els.authNotice.classList.add("hidden");
    els.authError.textContent = msg;
    els.authError.classList.remove("hidden");
  }

  async function api(path, options = {}) {
    const headers = { ...(options.headers || {}) };
    if (options.body && !headers["Content-Type"]) {
      headers["Content-Type"] = "application/json";
    }
    const resp = await fetch(`/api/v1${path}`, { ...options, headers });
    const data = await resp.json().catch(() => ({}));
    if (!resp.ok) {
      throw new Error(data?.error?.message || `Request failed (${resp.status})`);
    }
    return data;
  }

  async function checkHealth() {
    try {
      const resp = await fetch("/api/v1/health");
      const data = await resp.json().catch(() => ({}));
      if (resp.ok) {
        els.healthBadge.textContent = `Backend Online • ${data.status || "OK"}`;
        els.healthBadge.className = "status-pill ok";
      } else {
        els.healthBadge.textContent = `Backend Degraded (${resp.status})`;
        els.healthBadge.className = "status-pill err";
      }
    } catch {
      els.healthBadge.textContent = "Backend Unreachable";
      els.healthBadge.className = "status-pill err";
    }
  }

  document.getElementById("heroRegisterBtn")?.addEventListener("click", (e) => {
    e.preventDefault();
    const regTabBtn = document.querySelector('.tab-btn[data-tab="registerTab"]');
    if (regTabBtn) regTabBtn.click();
    const nameInput = document.getElementById("regName");
    if (nameInput) {
      nameInput.scrollIntoView({ behavior: "smooth", block: "center" });
      nameInput.focus();
    }
  });

  let resetEmailRequested = "";
  document.querySelectorAll(".tab-btn").forEach((btn) => {
    btn.addEventListener("click", () => {
      document.querySelectorAll(".tab-btn").forEach((b) => b.classList.remove("active"));
      btn.classList.add("active");
      const target = btn.getAttribute("data-tab");
      if (target !== "forgotTab") {
        resetEmailRequested = "";
        els.resetOtpForm.reset();
        els.resetOtpForm.classList.add("hidden");
      }
      [els.registerTab, els.loginTab, els.verifyTab, els.forgotTab].forEach((panel) => {
        panel.classList.toggle("hidden", panel.id !== target);
      });
      els.authError.classList.add("hidden");
      els.authNotice.classList.add("hidden");
    });
  });

  els.registerTab.addEventListener("submit", async (e) => {
    e.preventDefault();
    try {
      const payload = {
        name: document.getElementById("regName").value.trim(),
        email: document.getElementById("regEmail").value.trim(),
        password: document.getElementById("regPassword").value,
        restaurantName: document.getElementById("regRestaurantName").value.trim(),
        currency: document.getElementById("regCurrency").value.trim().toUpperCase() || "INR",
        timezone: document.getElementById("regTimezone").value.trim() || "UTC",
      };
      const phone = document.getElementById("regPhone").value.trim();
      const slug = document.getElementById("regRestaurantSlug").value.trim();
      if (phone) payload.phone = phone;
      if (slug) payload.restaurantSlug = slug;

      const data = await api("/auth/register", {
        method: "POST",
        body: JSON.stringify(payload),
      });
      els.registerTab.reset();
      document.getElementById("resendVerificationEmail").value = payload.email;
      document.querySelector('.tab-btn[data-tab="verifyTab"]').click();
      showNotice(data.message);
    } catch (err) {
      showError(err.message);
    }
  });

  els.loginTab.addEventListener("submit", async (e) => {
    e.preventDefault();
    try {
      const data = await api("/auth/login", {
        method: "POST",
        body: JSON.stringify({
          email: document.getElementById("loginEmail").value.trim(),
          password: document.getElementById("loginPassword").value,
        }),
      });
      const memberships = data.memberships || [];
      const first = memberships.find((m) => m.status === "ACTIVE") || memberships[0];
      sessionStorage.removeItem("owner_access_token");
      sessionStorage.removeItem("owner_refresh_token");
      sessionStorage.removeItem("owner_user");
      sessionStorage.removeItem("owner_memberships");
      sessionStorage.removeItem("owner_restaurant_id");
      if (first) {
        sessionStorage.setItem("owner_access_token", data.accessToken || "");
        sessionStorage.setItem("owner_refresh_token", data.refreshToken || "");
        sessionStorage.setItem("owner_user", JSON.stringify(data.user || {}));
        sessionStorage.setItem("owner_memberships", JSON.stringify(memberships));
        sessionStorage.setItem("owner_restaurant_id", String(first.restaurantId));
      }
      const listHtml = memberships.length
        ? memberships
            .map(
              (m) =>
                `<li><strong>${escapeHtml(m.restaurantName)}</strong> (<code>${escapeHtml(
                  m.restaurantSlug
                )}</code>) — ${escapeHtml(m.role)} [${escapeHtml(m.status)}]</li>`
            )
            .join("")
        : "<li>Platform-level account (no restaurant memberships)</li>";
      els.loginSessionResult.innerHTML = `
        <p><strong>Signed in as:</strong> ${escapeHtml(data.user?.name || data.user?.email)}</p>
        <ul style="margin:6px 0 10px 18px">${listHtml}</ul>
        ${
          first
            ? '<a href="/owner/" class="btn btn-primary btn-full">Launch Owner Dashboard →</a>'
            : '<a href="/admin/" class="btn btn-secondary btn-full">Open Super Admin Console →</a>'
        }
      `;
      els.loginSessionResult.classList.remove("hidden");
      showNotice(
        first
          ? "Authenticated successfully. Your Owner Console session is primed."
          : "Authenticated without restaurant memberships."
      );
    } catch (err) {
      els.loginSessionResult.classList.add("hidden");
      showError(err.message);
    }
  });

  const resetEmailInput = document.getElementById("resetEmail");
  const resendOtpBtn = document.getElementById("resendResetOtp");
  const requestOtpBtn = els.requestResetOtpForm.querySelector("button[type=submit]");
  const resetSubmitBtn = els.resetOtpForm.querySelector("button[type=submit]");
  let otpRequestBusy = false;

  function openForgotPassword() {
    document.querySelector('.tab-btn[data-tab="forgotTab"]').click();
    resetEmailInput.value = document.getElementById("loginEmail").value.trim();
    resetEmailInput.focus();
  }
  document.getElementById("forgotPasswordBtn").addEventListener("click", openForgotPassword);
  document.getElementById("resetBackToLogin").addEventListener("click", () => {
    document.querySelector('.tab-btn[data-tab="loginTab"]').click();
  });
  resetEmailInput.addEventListener("input", () => {
    if (resetEmailInput.value.trim() !== resetEmailRequested) {
      resetEmailRequested = "";
      els.resetOtpForm.reset();
      els.resetOtpForm.classList.add("hidden");
    }
  });

  async function requestResetOtp() {
    if (otpRequestBusy || !els.requestResetOtpForm.reportValidity()) return;
    const email = resetEmailInput.value.trim();
    otpRequestBusy = true;
    requestOtpBtn.disabled = true;
    resendOtpBtn.disabled = true;
    resetSubmitBtn.disabled = true;
    try {
      const data = await api("/auth/forgot-password", {
        method: "POST",
        body: JSON.stringify({ email }),
      });
      if (resetEmailInput.value.trim() !== email || els.forgotTab.classList.contains("hidden")) return;
      resetEmailRequested = email;
      document.getElementById("resetRecipient").textContent = email;
      els.resetOtpForm.reset();
      els.resetOtpForm.classList.remove("hidden");
      showNotice(data.message);
      document.getElementById("resetOtp").focus();
    } catch (err) {
      showError(err.message);
    } finally {
      otpRequestBusy = false;
      requestOtpBtn.disabled = false;
      resendOtpBtn.disabled = false;
      resetSubmitBtn.disabled = false;
    }
  }
  els.requestResetOtpForm.addEventListener("submit", (e) => {
    e.preventDefault();
    requestResetOtp();
  });
  resendOtpBtn.addEventListener("click", requestResetOtp);
  els.resetOtpForm.addEventListener("submit", async (e) => {
    e.preventDefault();
    if (otpRequestBusy || !resetEmailRequested || resetSubmitBtn.disabled) return;
    const password = document.getElementById("resetNewPassword").value;
    if (password !== document.getElementById("resetConfirmPassword").value) {
      showError("Passwords do not match.");
      return;
    }
    resetSubmitBtn.disabled = true;
    requestOtpBtn.disabled = true;
    resendOtpBtn.disabled = true;
    const email = resetEmailRequested;
    try {
      const data = await api("/auth/reset-password", {
        method: "POST",
        body: JSON.stringify({ email, otp: document.getElementById("resetOtp").value.trim(), newPassword: password }),
      });
      els.resetOtpForm.reset();
      resetEmailRequested = "";
      els.resetOtpForm.classList.add("hidden");
      els.requestResetOtpForm.reset();
      document.getElementById("loginEmail").value = email;
      document.getElementById("loginPassword").value = "";
      document.querySelector('.tab-btn[data-tab="loginTab"]').click();
      showNotice(data.message);
    } catch (err) {
      showError(err.message);
    } finally {
      resetSubmitBtn.disabled = false;
      requestOtpBtn.disabled = false;
      resendOtpBtn.disabled = false;
    }
  });

  els.verifyEmailForm.addEventListener("submit", async (e) => {
    e.preventDefault();
    try {
      const token = document.getElementById("verifyTokenInput").value.trim();
      const data = await api("/auth/verify-email", {
        method: "POST",
        body: JSON.stringify({ token }),
      });
      els.verifyEmailForm.reset();
      document.querySelector('.tab-btn[data-tab="loginTab"]').click();
      showNotice(data.message || "Email verified! You can now sign in.");
    } catch (err) {
      showError(err.message);
    }
  });

  els.resendVerificationForm.addEventListener("submit", async (e) => {
    e.preventDefault();
    const button = els.resendVerificationForm.querySelector("button[type=submit]");
    button.disabled = true;
    try {
      const email = document.getElementById("resendVerificationEmail").value.trim();
      const data = await api("/auth/resend-verification", {
        method: "POST",
        body: JSON.stringify({ email }),
      });
      showNotice(data.message);
    } catch (err) {
      showError(err.message);
    } finally {
      button.disabled = false;
    }
  });

  els.acceptInviteForm.addEventListener("submit", async (e) => {
    e.preventDefault();
    try {
      const data = await api("/employees/accept-invite", {
        method: "POST",
        body: JSON.stringify({
          token: document.getElementById("inviteTokenInput").value.trim(),
          password: document.getElementById("invitePasswordInput").value,
        }),
      });
      els.acceptInviteForm.reset();
      showNotice(data.message || "Invitation accepted! Sign in from your role portal.");
    } catch (err) {
      showError(err.message);
    }
  });

  els.customerLaunchForm.addEventListener("submit", (e) => {
    e.preventDefault();
    const slug = document.getElementById("launchSlugInput").value.trim();
    const params = new URLSearchParams();
    if (slug) params.set("slug", slug);
    const landing = new URL("/customer/", window.location.origin);
    landing.search = params.toString();
    window.location.href = landing.href;
  });

  const verificationToken = new URLSearchParams(window.location.hash.slice(1)).get("verify-token");
  if (verificationToken) {
    window.history.replaceState(null, "", window.location.pathname + window.location.search);
    document.querySelector('.tab-btn[data-tab="verifyTab"]').click();
    document.getElementById("verifyTokenInput").value = verificationToken;
    els.verifyEmailForm.querySelector("button[type=submit]").focus();
  }
  if (window.location.hash === "#forgot-password") {
    document.querySelector('.tab-btn[data-tab="forgotTab"]').click();
    resetEmailInput.scrollIntoView({ block: "center" });
    resetEmailInput.focus();
  }
  checkHealth();
})();
