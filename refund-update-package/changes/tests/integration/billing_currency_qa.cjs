// Local MySQL and HTTP regression. All tenants and provider events are synthetic.
const assert = require("node:assert/strict");
const { readFileSync } = require("node:fs");
const { join } = require("node:path");
const { account, bearer, createFixture, signed, sql, tag } = require("./billing_settlement_qa.cjs");

const shapeQuery = `SELECT column_type, is_nullable, collation_name, column_default
  FROM information_schema.columns WHERE table_schema=DATABASE()
  AND table_name='invoices' AND column_name='currency';`;
const migrationQuery = "SELECT version FROM schema_migrations WHERE version IN ('006','007') ORDER BY version;";
let checks = 0;

function migrate() {
  assert.equal(sql(migrationQuery), "006");
  assert.equal(sql(shapeQuery), "");
  const { tenant, orders } = createFixture(4, "USD");
  const [recoverable, missing, ambiguous, pending] = orders;
  sql(`START TRANSACTION;
    UPDATE orders SET payment_status='PAID' WHERE restaurant_id=${tenant} AND order_id IN (${recoverable},${ambiguous});
    INSERT INTO invoices(restaurant_id,order_id,invoice_number,subtotal,tax_amount,discount_amount,total_amount,status)
      SELECT restaurant_id,order_id,CONCAT('legacy-',order_id),125.50,0,0,125.50,
        IF(payment_status='PAID','PAID','ISSUED') FROM orders WHERE restaurant_id=${tenant};
    INSERT INTO payments(restaurant_id,order_id,invoice_id,amount,currency,status)
      SELECT restaurant_id,order_id,invoice_id,125.50,'INR','SUCCEEDED' FROM invoices
        WHERE restaurant_id=${tenant} AND order_id IN (${recoverable},${ambiguous});
    INSERT INTO payments(restaurant_id,order_id,invoice_id,amount,currency,status)
      SELECT restaurant_id,order_id,invoice_id,125.50,'USD',IF(order_id=${pending},'PENDING','REFUNDED')
        FROM invoices WHERE restaurant_id=${tenant} AND order_id IN (${pending},${ambiguous});
    COMMIT;`);
  const paymentRows = `SELECT payment_id,restaurant_id,order_id,invoice_id,amount,currency,status,
    provider_account_id,provider_order_id,provider_payment_id,updated_at FROM payments ORDER BY payment_id;`;
  const before = sql(paymentRows);
  const migration = readFileSync(join(__dirname, "../../migrations/007_invoice_currency_snapshot.sql"), "utf8");
  const snapshots = `SELECT COALESCE(currency,'UNKNOWN') FROM invoices WHERE restaurant_id=${tenant} ORDER BY order_id;`;

  // End this client after the DDL boundary, with neither the backfill nor the marker committed.
  sql(migration.split("START TRANSACTION;")[0]);
  assert.equal(sql(migrationQuery), "006");
  assert.equal(sql(shapeQuery), "char(3)\tYES\tascii_bin\tNULL");
  assert.equal(sql(snapshots), Array(4).fill("UNKNOWN").join("\n"));
  console.log("Interruption after DDL => column present, 007 absent, four fixture currencies NULL");
  sql(migration);
  assert.equal(sql(migrationQuery), "006\n007");
  assert.equal(sql(snapshots), "INR\nUNKNOWN\nUNKNOWN\nUNKNOWN");
  assert.equal(sql(paymentRows) === before, true, "migration must preserve all existing payment rows and bindings");
  sql(migration);
  assert.equal(sql(snapshots), "INR\nUNKNOWN\nUNKNOWN\nUNKNOWN");
  assert.equal(sql(paymentRows) === before, true, "migration replay must preserve payment rows");
  console.log("Resume and harmless replay => INR, NULL, NULL, NULL; all existing payments and bindings unchanged");
  console.log("Migration fixture " + tag + " retained.");
}

async function request(path, headers, method = "GET", body, port = 18080) {
  const response = await fetch(`http://127.0.0.1:${port}/api/v1${path}`, {
    method,
    headers: { "Content-Type": "application/json", ...headers },
    body: typeof body === "string" ? body : JSON.stringify(body)
  });
  return { status: response.status, body: await response.json() };
}

function check(label, result, expectedStatus, currencyField, expectedCurrency) {
  assert.equal(result.status, expectedStatus, label + " " + JSON.stringify(result.body.error));
  if (currencyField) {
    assert.equal(result.body[currencyField].currency, expectedCurrency, label);
  }
  checks++;
  console.log(`${label} => ${result.status}${currencyField ? " " + expectedCurrency : ""}`);
  return result.body;
}

function authHeaders(tenant, user, email) {
  return { Authorization: "Bearer " + bearer(user, email), "X-Restaurant-Id": String(tenant) };
}

async function http() {
  const fixture = createFixture(4);
  const { tenant, user, other, otherUser, approver, orders: [cash, online, newInvoice, disabled] } = fixture;
  const auth = authHeaders(tenant, user, tag + "@example.test");
  const otherAuth = authHeaders(other, otherUser, tag + "-other@example.test");
  const invoicePath = order => `/billing/orders/${order}/invoice`;
  const paymentPath = payment => `/payments/${payment}`;
  const create = (orderId, method, port) => request("/payments/create", auth, "POST", { orderId, method }, port);
  const webhook = event => {
    const { raw, signature } = signed(event);
    return request("/payments/webhook", { "X-Payment-Signature": signature }, "POST", raw);
  };

  check("Issue CASH invoice", await request(invoicePath(cash), auth, "POST", {}), 200, "invoice", "INR");
  const cashPayment = check("Settle CASH", await create(cash, "CASH"), 201, "payment", "INR").payment;
  const onlinePayment = check("Start ONLINE", await create(online, "ONLINE"), 201, "payment", "INR").payment;
  assert.equal(onlinePayment.status, "PENDING");
  check("Change restaurant profile", await request("/restaurants/current", auth, "PATCH", { currency: "USD" }),
    200, "restaurant", "USD");
  check("Existing receipt", await request(invoicePath(cash), auth), 200, "invoice", "INR");
  check("Existing payment", await request(paymentPath(cashPayment.paymentId), auth), 200, "payment", "INR");
  check("New invoice after profile change", await request(invoicePath(newInvoice), auth, "POST", {}),
    200, "invoice", "USD");
  const approvalAuth = authHeaders(tenant,approver,tag + "-approver@example.test");
  const refundRequest = check("Request original cash refund", await request(paymentPath(cashPayment.paymentId) + "/refund-requests",
    auth,"POST",{reason:"QA historical currency refund"}),201).request;
  check("Approve original cash refund",await request(paymentPath(cashPayment.paymentId) + "/refund-requests/" + refundRequest.requestId + "/decision",
    approvalAuth,"POST",{decision:"APPROVE",note:"QA approval"}),200);
  const offlineRefund = {
    payment:check("Read refunded historical payment",await request(paymentPath(cashPayment.paymentId),auth),200,"payment","INR").payment,
    invoice:check("Read void historical invoice",await request(invoicePath(cash),auth),200,"invoice","INR").invoice
  };
  assert.equal(offlineRefund.invoice.currency, "INR");
  assert.equal(offlineRefund.payment.status, "REFUNDED");

  const evidence = {
    eventId: tag + "-capture", eventType: "payment.captured", provider: "RAZORPAY",
    providerAccountId: account, providerOrderId: onlinePayment.providerOrderId,
    providerPaymentId: tag + "-capture-id", amount: onlinePayment.amount, currency: "INR"
  };
  check("Reject signed capture in current profile currency", await webhook({ ...evidence,
    eventId: evidence.eventId + "-bad-currency", currency: "USD" }), 400);
  check("Reject signed capture with incorrect amount", await webhook({ ...evidence,
    eventId: evidence.eventId + "-bad-amount", amount: "125.49" }), 400);
  check("Accept signed capture in original currency", await webhook(evidence), 200, "payment", "INR");
  check("Accept signed refund in original currency", await webhook({ ...evidence, eventId: tag + "-refund",
    eventType: "refund.processed" }), 200, "payment", "INR");
  check("Other tenant cannot read invoice", await request(invoicePath(cash), otherAuth), 404);
  check("Other tenant cannot read payment", await request(paymentPath(cashPayment.paymentId), otherAuth), 404);
  check("Other tenant cannot refund payment", await request(paymentPath(cashPayment.paymentId) + "/refund",
    otherAuth, "POST", {}), 404);

  const legacyTag = process.env.BILLING_QA_LEGACY_TAG;
  assert.match(legacyTag, /^billqa-[a-f0-9]{12}$/);
  const [legacyTenant, legacyUser, ...legacyOrders] = sql(`
    SELECT r.restaurant_id,m.user_id FROM restaurants r JOIN restaurant_members m
      ON m.restaurant_id=r.restaurant_id WHERE r.slug='${legacyTag}';
    SELECT order_id FROM orders WHERE restaurant_id=(SELECT restaurant_id FROM restaurants WHERE slug='${legacyTag}')
      ORDER BY order_id;`).split(/\s+/).map(Number);
  assert.equal(legacyOrders.length, 4);
  const legacyAuth = authHeaders(legacyTenant, legacyUser, legacyTag + "@example.test");
  const [recovered, missing, ambiguous, pending] = legacyOrders;
  for (const [label, order, currency] of [
    ["unambiguous", recovered, "INR"], ["missing", missing, null],
    ["ambiguous", ambiguous, null], ["pending-only", pending, null]
  ]) {
    check("Historical invoice " + label, await request(invoicePath(order), legacyAuth), 200, "invoice", currency);
  }
  const blocked = check("Unresolved invoice blocks new payment", await request("/payments/create", legacyAuth,
    "POST", { orderId: missing, method: "CASH" }), 409);
  assert.equal(blocked.message ?? blocked.error?.message, "Historical invoice currency is unavailable");
  check("Unresolved invoice blocks discount mutation", await request(invoicePath(missing), legacyAuth,
    "POST", { discountAmount: "1.00" }), 409);
  check("Other tenant cannot read a legacy invoice", await request(invoicePath(recovered), otherAuth), 404);

  const disabledHealth = await request("/health", {}, "GET", undefined, 18081);
  check("Provider-disabled production backend health", disabledHealth, 200);
  assert.equal(disabledHealth.body.environment, "production");
  assert.equal(disabledHealth.body.database, "connected");
  check("Provider-disabled ONLINE", await create(disabled, "ONLINE", 18081), 400);
  check("Provider-disabled webhook", await request("/payments/webhook", { "X-Payment-Signature": "0".repeat(64) },
    "POST", "{}", 18081), 401);
  check("Provider-disabled CASH", await create(disabled, "CASH", 18081), 201, "payment", "USD");

  const evidenceRows = sql(`
    SELECT 'settlement',o.payment_status,i.status,i.currency,p.status,p.currency,p.amount FROM orders o
    JOIN invoices i ON i.restaurant_id=o.restaurant_id AND i.order_id=o.order_id
    JOIN payments p ON p.restaurant_id=i.restaurant_id AND p.order_id=i.order_id AND p.invoice_id=i.invoice_id
    WHERE o.restaurant_id=${tenant} ORDER BY o.order_id;
    SELECT 'refund_currency',JSON_UNQUOTE(JSON_EXTRACT(e.payload_json,'$.currency')) FROM payment_events e
    WHERE e.restaurant_id=${tenant} AND e.event_type IN ('payment.refunded','refund.processed') ORDER BY e.event_id;
    SELECT 'wrong_tenant_payments',COUNT(*) FROM payments WHERE restaurant_id=${other};
    SELECT 'missing_or_mismatched', COUNT(*) FROM payments p
    LEFT JOIN invoices i ON i.restaurant_id=p.restaurant_id AND i.order_id=p.order_id AND i.invoice_id=p.invoice_id
    LEFT JOIN orders o ON o.restaurant_id=p.restaurant_id AND o.order_id=p.order_id
    WHERE p.restaurant_id=${tenant} AND (i.invoice_id IS NULL OR o.order_id IS NULL OR i.currency IS NULL
      OR i.currency<>p.currency OR i.total_amount<>p.amount OR o.total_amount<>p.amount);
    SELECT 'duplicate_settlements',COUNT(*) FROM (SELECT order_id FROM payments WHERE restaurant_id=${tenant}
      AND status IN ('SUCCEEDED','REFUNDED') GROUP BY order_id HAVING COUNT(*)>1) duplicates;`);
  assert.deepEqual(evidenceRows.split(/\r?\n/), [
    "settlement\tREFUNDED\tVOID\tINR\tREFUNDED\tINR\t125.50",
    "settlement\tREFUNDED\tVOID\tINR\tREFUNDED\tINR\t125.50",
    "settlement\tPAID\tPAID\tUSD\tSUCCEEDED\tUSD\t125.50",
    "refund_currency\tINR", "refund_currency\tINR", "wrong_tenant_payments\t0",
    "missing_or_mismatched\t0", "duplicate_settlements\t0"
  ]);
  console.log(evidenceRows);
  console.log(`Fixture ${tag} retained. ${checks} HTTP checks passed.`);
}

Promise.resolve().then(process.argv.includes("--migrate") ? migrate : http)
  .catch(error => { console.error(error.message); process.exitCode = 1; });
