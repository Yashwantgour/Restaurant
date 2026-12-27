// Run with a disposable development backend and its local Mailpit instance.
const assert = require("node:assert/strict");
const { randomBytes, randomUUID } = require("node:crypto");
const { writeFileSync } = require("node:fs");
const { setTimeout: delay } = require("node:timers/promises");

const app = new URL(process.env.QR_QA_APP_URL || "http://localhost:8080");
const inbox = new URL(process.env.QR_QA_MAILPIT_URL || "http://localhost:8025");
for (const url of [app, inbox]) assert.ok(["localhost", "127.0.0.1"].includes(url.hostname));

async function api(path, { method = "GET", headers = {}, body } = {}) {
  const response = await fetch(new URL(`/api/v1${path}`, app), {
    method, headers: { "Content-Type": "application/json", ...headers },
    body: JSON.stringify(body), signal: AbortSignal.timeout(10000),
  });
  return { status: response.status, body: await response.json() };
}

const post = (path, body, headers) => api(path, { method: "POST", body, headers });

async function owner(label) {
  const id = randomBytes(5).toString("hex");
  const slug = `scan-qa-${label.toLowerCase()}-${id}`;
  const email = `${slug}@example.test`;
  const password = randomBytes(20).toString("hex") + "Aa1!";
  const restaurantName = `Scan QA ${label} ${id}`;
  const register = await post("/auth/register", { name: "Scan QA Owner", email, password,
    restaurantName, restaurantSlug: slug });
  assert.equal(register.status, 201, register.body.error?.code);
  let mail;
  for (let attempt = 0; attempt < 20 && !mail; ++attempt) {
    const list = await fetch(new URL("/api/v1/messages", inbox)).then(response => response.json());
    mail = list.messages.find(message => message.To.some(recipient => recipient.Address === email));
    if (!mail) await delay(250);
  }
  assert.ok(mail, "Owner verification email was not delivered to the local inbox");
  const message = await fetch(new URL(`/view/${mail.ID}.txt`, inbox)).then(response => response.text());
  const token = message.match(/#verify-token=([a-f0-9]{64})/)?.[1];
  assert.ok(token, "Owner verification email is missing a link");
  assert.equal((await post("/auth/verify-email", { token })).status, 200);
  const login = await post("/auth/login", { email, password });
  assert.equal(login.status, 200);
  const headers = { Authorization: `Bearer ${login.body.accessToken}`,
    "X-Restaurant-Id": String(register.body.restaurant.restaurantId) };
  const category = await post("/menu/categories", { name: "Main dishes", displayOrder: 0 }, headers);
  assert.equal(category.status, 201, category.body.error?.code);
  const itemName = `Tasting plate ${label}`;
  const item = await post("/menu/items", { categoryId: category.body.category.categoryId, name: itemName,
    price: "120.00", availabilityStatus: "AVAILABLE", dietaryLabel: "VEG" }, headers);
  assert.equal(item.status, 201, item.body.error?.code);
  return { headers, email, password, slug, restaurantName, itemName, itemId: item.body.item.itemId };
}

async function table(restaurant, name, status = "AVAILABLE") {
  const created = await post("/tables", { tableName: name, capacity: 4, status }, restaurant.headers);
  assert.equal(created.status, 201, created.body.error?.code);
  return created.body;
}

function scan(link) {
  const url = new URL(link);
  assert.equal(url.pathname, "/customer/");
  assert.equal(url.search, "");
  const qr = new URLSearchParams(url.hash.slice(1)).get("qr");
  assert.ok(/^[a-f0-9]{64}$/.test(qr), "Expected a scan credential in the URL fragment");
  return qr;
}

const validate = qr => api("/public/qr/validate", { headers: { "X-QR-Token": qr } });
const open = (slug, qr) => post(`/public/restaurants/${slug}/table-session`, {}, { "X-QR-Token": qr });

async function main() {
  const first = await owner("A");
  const second = await owner("B");
  const a1 = await table(first, "Table A1");
  const a2 = await table(first, "Table A2");
  const b1 = await table(second, "Table B1");
  assert.ok(a1.table.hasQrCode && a2.table.hasQrCode && b1.table.hasQrCode);
  assert.equal(new Set([scan(a1.scanUrl), scan(a2.scanUrl), scan(b1.scanUrl)]).size, 3);
  const landing = await fetch(a1.scanUrl);
  assert.equal(landing.status, 200);
  assert.equal(landing.headers.get("cache-control"), "no-store");
  assert.equal(landing.headers.get("referrer-policy"), "no-referrer");
  assert.match(await landing.text(), /id="menuLayout"/);

  for (const [restaurant, record] of [[first, a1], [second, b1]]) {
    const check = await validate(scan(record.scanUrl));
    assert.equal(check.status, 200);
    assert.equal(check.body.restaurant.slug, restaurant.slug);
    assert.equal(check.body.table.tableName, record.table.tableName);
    assert.equal(check.body.table.tableId, undefined);
    const menu = await api(`/public/restaurants/${restaurant.slug}/menu`);
    assert.equal(menu.status, 200);
    assert.deepEqual(menu.body.categories.flatMap(c => c.items).map(i => i.name), [restaurant.itemName]);
  }

  assert.equal((await validate(randomBytes(32).toString("hex"))).body.error.code, "INVALID_QR_CODE");
  assert.equal((await open(first.slug, scan(b1.scanUrl))).status, 401);
  const rotated = await post(`/tables/${a2.table.tableId}/qr-code/rotate`, {}, first.headers);
  assert.equal(rotated.status, 200);
  assert.equal((await validate(scan(a2.scanUrl))).status, 401);
  assert.equal((await validate(scan(rotated.body.scanUrl))).status, 200);
  const disabled = await api(`/tables/${a2.table.tableId}`, { method: "PATCH", headers: first.headers,
    body: { status: "INACTIVE" } });
  assert.equal(disabled.status, 200);
  const disabledQr = await validate(scan(rotated.body.scanUrl));
  assert.equal(disabledQr.status, 401);
  assert.equal(disabledQr.body.error.code, "QR_DISABLED");

  const session = await open(first.slug, scan(a1.scanUrl));
  assert.equal(session.status, 201);
  assert.equal(session.body.session.tableName, a1.table.tableName);
  assert.equal(session.body.session.tableId, undefined);
  assert.equal(session.body.session.sessionId, undefined);
  const orderPath = `/public/restaurants/${first.slug}/orders`;
  const order = await post(orderPath, { sessionToken: session.body.sessionToken,
    items: [{ itemId: first.itemId, quantity: 1 }] }, { "Idempotency-Key": randomUUID() });
  assert.equal(order.status, 201, order.body.error?.code);
  assert.equal(order.body.order.tableName, a1.table.tableName);
  assert.equal(order.body.order.items[0].itemName, first.itemName);
  const tracking = await api(`${orderPath}/${order.body.order.orderId}`, {
    headers: { "X-Session-Token": session.body.sessionToken },
  });
  assert.equal(tracking.status, 200);
  const crossTenant = await post(`/public/restaurants/${second.slug}/orders`, {
    sessionToken: session.body.sessionToken, items: [{ itemId: second.itemId, quantity: 1 }],
  }, { "Idempotency-Key": randomUUID() });
  assert.equal(crossTenant.status, 401);
  console.log("QR creation, private landing, table and menu lookup, rotation, disabled codes, tenant isolation, checkout and tracking passed.");

  if (process.env.QR_QA_BROWSER_FIXTURE) {
    // A private disposable fixture for the browser check. Never print credentials or scan URLs.
    writeFileSync(process.env.QR_QA_BROWSER_FIXTURE, JSON.stringify({ first, second, bScanUrl: b1.scanUrl,
      aScanUrl: a1.scanUrl, expiredScanUrl: a2.scanUrl, disabledScanUrl: rotated.body.scanUrl }), { mode: 0o600 });
  }
}

main().catch(error => { console.error(error.message); process.exitCode = 1; });
