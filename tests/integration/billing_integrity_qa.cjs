// Isolated MySQL/HTTP fixtures. Provider proof is synthetic and no gateway is called.
const assert = require("node:assert/strict");
const { readFileSync } = require("node:fs");
const { join } = require("node:path");
const { account, bearer, createFixture, signed, sql, tag } = require("./billing_settlement_qa.cjs");

function migration() {
  const marker = "SELECT COUNT(*) FROM schema_migrations WHERE version='009';";
  const history = [
    "SELECT restaurant_id,order_id,invoice_id,payment_id,provider,provider_account_id,provider_order_id,provider_payment_id,amount,currency,status FROM payments ORDER BY payment_id;",
    "SELECT restaurant_id,order_id,invoice_id,invoice_number,total_amount,currency,status FROM invoices ORDER BY invoice_id;",
    "SELECT event_id,provider_event_id,event_type,payload_json,payload_sha256,processing_status FROM payment_events ORDER BY event_id;",
    "SELECT * FROM payment_reconciliations ORDER BY reconciliation_id;"
  ];
  const before = history.map(sql);
  const source = readFileSync(join(__dirname, "../../migrations/009_billing_writer_integrity.sql"), "utf8");
  const triggerCount = "SELECT COUNT(*) FROM information_schema.triggers WHERE trigger_schema=DATABASE() AND trigger_name LIKE 'billing009%';";
  assert.equal(sql(marker), "0");
  assert.equal(Number(sql(`SELECT COUNT(*) FROM payments p LEFT JOIN invoices i ON p.invoice_id=i.invoice_id
    AND p.restaurant_id=i.restaurant_id AND p.order_id=i.order_id WHERE p.invoice_id IS NOT NULL AND i.invoice_id IS NULL;`)), 0);
  sql(source.split("\nSET @ddl").slice(0, 2).join("\nSET @ddl"));
  assert.equal(sql(marker), "0");
  assert.equal(sql(triggerCount), "0");
  assert.equal(sql(`SELECT COUNT(*) FROM information_schema.columns WHERE table_schema=DATABASE()
    AND table_name='orders' AND column_name='billing_revision';`), "1");
  console.log("Interrupted after first ALTER => order revision present, 009 and triggers absent");
  sql(source);
  assert.equal(sql(marker), "1");
  assert.equal(sql(triggerCount), "10");
  assert.ok(Number(sql("SELECT COUNT(*) FROM billing_order_settlement_claims WHERE historical_conflict;")) > 0);
  const claims = sql("SELECT * FROM billing_order_settlement_claims ORDER BY restaurant_id,order_id;");
  sql(source);
  assert.equal(sql("SELECT * FROM billing_order_settlement_claims ORDER BY restaurant_id,order_id;") === claims, true);
  for (const [index, query] of history.entries()) assert.equal(sql(query) === before[index], true, `history ${index}`);
  console.log(sql("SELECT 'historical_claims', COUNT(*), SUM(historical_conflict) FROM billing_order_settlement_claims;"));
  console.log("Resumed 009 and replayed safely => ten guards, all sampled original fields preserved");
}

async function http() {
  const { tenant, user, orders } = createFixture(15);
  const auth = { Authorization: "Bearer " + bearer(user, tag + "@example.test"), "X-Restaurant-Id": String(tenant) };
  let index = 0;
  let checks = 0;

  async function request(path, body, headers = auth, port = 18080, method = "POST") {
    const response = await fetch(`http://127.0.0.1:${port}/api/v1${path}`, {
      method, headers: { "Content-Type": "application/json", ...headers },
      body: typeof body === "string" ? body : JSON.stringify(body)
    });
    return { status: response.status, body: await response.json() };
  }
  function check(label, result, expected, disposition) {
    assert.equal(result.status, expected, label + " " + JSON.stringify(result.body.error));
    if (disposition) assert.equal(result.body.providerEventStatus, disposition, label);
    checks++;
    console.log(`${label} => ${result.status}${disposition ? " " + disposition : ""}`);
    return result.body;
  }
  function blocked(label, statement, dbError) {
    let failure;
    try { sql(statement); } catch (error) { failure = error; }
    assert.ok(failure && dbError.test(String(failure.stderr)), label);
    checks++;
    console.log(`${label} => rejected by MySQL`);
  }
  function invariant() {
    assert.equal(sql(`SELECT COUNT(*) FROM (
      SELECT p.order_id FROM payments p WHERE p.restaurant_id=${tenant}
      AND p.status IN ('SUCCEEDED','REFUNDED') GROUP BY p.order_id HAVING COUNT(*)>1
      UNION ALL SELECT p.order_id FROM payments p WHERE p.restaurant_id=${tenant} AND NOT EXISTS (
        SELECT 1 FROM invoices i WHERE i.restaurant_id=p.restaurant_id AND i.order_id=p.order_id AND i.invoice_id=p.invoice_id)
      UNION ALL SELECT p.order_id FROM payments p LEFT JOIN billing_order_settlement_claims c
        ON c.restaurant_id=p.restaurant_id AND c.order_id=p.order_id AND c.payment_id=p.payment_id
        WHERE p.restaurant_id=${tenant} AND p.status IN ('SUCCEEDED','REFUNDED') AND c.payment_id IS NULL
      UNION ALL SELECT r.order_id FROM payment_reconciliations r WHERE r.restaurant_id=${tenant}
        AND r.status='RESOLVED' AND (r.capture_event_id IS NULL OR r.refund_event_id IS NULL)
    ) anomalies;`), "0");
  }
  const create = (orderId, method, port) => request("/payments/create", { orderId, method }, auth, port);
  const price = (orderId) => request(`/billing/orders/${orderId}/invoice`, { discountAmount: "5.00" });
  const start = async (orderId) => check("Start ONLINE attempt", await create(orderId, "ONLINE"), 201).payment;
  const proof = (p, key, fields = {}) => ({ eventId: `${tag}-${key}`, eventType: "payment.captured", provider: "RAZORPAY",
    providerAccountId: account, providerOrderId: p.providerOrderId, providerPaymentId: `${tag}-Capture-${p.paymentId}`,
    amount: p.amount, currency: p.currency, ...fields });
  const webhook = (event, port) => {
    const { raw, signature } = signed(event);
    return request("/payments/webhook", raw, { "X-Payment-Signature": signature }, port);
  };
  const refund = (p, key, fields) => webhook(proof(p, key, { eventType: "refund.processed", ...fields }));

  const originalOrder = orders[index++];
  const original = await start(originalOrder);
  check("Pending attempt freezes invoice amount", await price(originalOrder), 409);
  check("Profile currency change", await request("/restaurants/current", { currency: "USD" }, auth, 18080, "PATCH"), 200);
  blocked("Direct writer cannot replace invoice currency", `UPDATE invoices SET currency='USD', billing_revision=billing_revision+1
    WHERE invoice_id=${original.invoiceId}`, /changes its identity/);
  blocked("Direct writer cannot reprice pending order", `UPDATE orders SET total_amount=120.50, billing_revision=billing_revision+1
    WHERE order_id=${originalOrder}`, /pricing is frozen/);
  blocked("Direct writer cannot void the invoice while its attempt is pending", `UPDATE invoices SET status='VOID',
    billing_revision=billing_revision+1 WHERE invoice_id=${original.invoiceId}`, /status requires its settlement claim/);
  blocked("Direct writer cannot change the payment snapshot", `UPDATE payments SET amount=120.50,
    billing_revision=billing_revision+1 WHERE payment_id=${original.paymentId}`, /changes the attempt snapshot/);
  const firstProof = proof(original, "original");
  check("Capture retains original INR snapshot after profile change", await webhook(firstProof), 200, "SETTLED");
  check("Confirmed capture freezes later repricing", await price(originalOrder), 409);
  assert.equal(sql(`SELECT CONCAT(i.currency,':',p.currency,':',p.amount) FROM payments p JOIN invoices i
    ON i.invoice_id=p.invoice_id WHERE p.payment_id=${original.paymentId};`), "INR:INR:125.50");
  invariant();

  const other = await start(orders[index++]);
  check("Refund of another attempt's capture is rejected", await refund(other, "wrong-attempt", {
    providerPaymentId: firstProof.providerPaymentId
  }), 409);
  check("Refund for unrelated capture is rejected", await refund(original, "unrelated-refund", {
    providerPaymentId: `${tag}-unrelated`
  }), 409);
  const distinctRef = firstProof.providerPaymentId.toLowerCase();
  check("Case-distinct refund before any matching capture is rejected", await refund(original, "different-case-refund", {
    providerPaymentId: distinctRef
  }), 409);
  check("Case-distinct capture is recorded independently as a losing capture", await webhook(proof(original, "case-capture", {
    providerPaymentId: distinctRef
  })), 409);
  check("Refund of case-distinct losing capture resolves only compensation", await refund(original, "case-refund-confirmed", {
    providerPaymentId: distinctRef
  }), 200, "RESOLVED");
  assert.equal(sql(`SELECT status FROM payments WHERE payment_id=${original.paymentId};`), "SUCCEEDED");
  check("Exact winning reference refunds its own payment", await refund(original, "exact-refund"), 200, "RESOLVED");
  invariant();

  const revisedOrder = orders[index++];
  const revised = await start(revisedOrder);
  check("Provider failure closes the pending pricing hold", await webhook(proof(revised, "failure", {
    eventType: "payment.failed"
  })), 200, "APPLIED");
  check("Reprice after failed attempt", await price(revisedOrder), 200);
  const late = proof(revised, "late-capture");
  check("Original capture after repricing requires compensation", await webhook(late), 409);
  check("Late capture replay remains idempotent", await webhook(late), 409);
  assert.equal(sql(`SELECT CONCAT(reason,':',amount,':',currency,':',COUNT(*)) FROM payment_reconciliations
    WHERE payment_id=${revised.paymentId} GROUP BY reason,amount,currency;`), "INVOICE_SNAPSHOT_CHANGED:125.50:USD:1");
  check("Wrong refund amount goes to manual review", await refund(revised, "wrong-refund", { amount: "120.50" }), 400);
  assert.equal(sql(`SELECT status FROM payment_reconciliations WHERE payment_id=${revised.paymentId};`), "REQUIRES_COMPENSATION");
  check("Signed refund resolves using original attempt amount", await refund(revised, "late-refund"), 200, "RESOLVED");
  invariant();

  const cancelledOrder = orders[index++];
  const cancelled = await start(cancelledOrder);
  check("Operational cancellation retains the pending attempt", await request(`/orders/${cancelledOrder}/cancel`,
    { reason: "QA fixture cancellation" }), 200);
  check("Capture after cancellation queues compensation", await webhook(proof(cancelled, "cancelled-capture")), 409);
  assert.equal(sql(`SELECT CONCAT(o.status,':',o.payment_status,':',r.status) FROM payment_reconciliations r
    JOIN orders o ON o.restaurant_id=r.restaurant_id AND o.order_id=r.order_id WHERE r.payment_id=${cancelled.paymentId};`),
    "CANCELLED:UNPAID:REQUIRES_COMPENSATION");
  invariant();

  const simultaneousOrder = orders[index++];
  const simultaneous = await start(simultaneousOrder);
  const sameProof = proof(simultaneous, "concurrent");
  const concurrent = await Promise.all([price(simultaneousOrder), webhook(sameProof), webhook(sameProof)]);
  check("Concurrent repricing loses against the active attempt", concurrent[0], 409);
  check("Concurrent capture", concurrent[1], 200, "SETTLED");
  check("Concurrent duplicate capture", concurrent[2], 200, "SETTLED");
  assert.equal(concurrent.slice(1).filter(r => r.body.idempotentReplay === true).length, 1);
  invariant();

  const crossInstance = orders[index++];
  const started = await start(crossInstance);
  const race = await Promise.all([create(crossInstance, "CASH", 18080), create(crossInstance, "CASH", 18082)]);
  race.sort((a, b) => a.status - b.status);
  check("Two backends settle CASH exactly once", race[0], 201);
  check("Second backend loses the settlement race", race[1], 409);
  blocked("Alternate compatible update cannot acquire a second settlement claim", `UPDATE payments
    SET status='SUCCEEDED',provider_payment_id='${tag}-direct',billing_revision=billing_revision+1
    WHERE payment_id=${started.paymentId};`, /Duplicate entry/);
  blocked("Alternate writer cannot insert a second successful payment", `INSERT INTO payments
    (restaurant_id,order_id,invoice_id,amount,currency,status,billing_revision)
    VALUES(${tenant},${crossInstance},${started.invoiceId},125.50,'USD','SUCCEEDED',1);`, /payable invoice snapshot/);

  const badOrder = orders[index++];
  blocked("Same-tenant invoice tied to a different order is rejected", `INSERT INTO payments
    (restaurant_id,order_id,invoice_id,amount,currency,status,billing_revision)
    VALUES(${tenant},${badOrder},${started.invoiceId},125.50,'USD','SUCCEEDED',1);`, /payable invoice snapshot|foreign key constraint/);
  blocked("Unversioned legacy insert fails", `INSERT INTO invoices (restaurant_id,order_id,invoice_number,subtotal,
    tax_amount,discount_amount,total_amount,currency) VALUES(${tenant},${badOrder},'${tag}-legacy',125.50,0,0,125.50,'USD');`,
    /compatible writer/);
  check("Previous backend binary cannot write an invoice or payment", await create(badOrder, "CASH", 18083), 500);
  assert.equal(sql(`SELECT COUNT(*) FROM invoices WHERE restaurant_id=${tenant} AND order_id=${badOrder};`), "0");
  const unknown = proof(started, "unknown", { providerOrderId: `${tag}-unknown` });
  check("Unknown authenticated capture is retained for review", await webhook(unknown), 404);
  check("Unknown capture retry does not multiply reviews", await webhook(unknown), 404);
  assert.equal(sql(`SELECT COUNT(*) FROM payment_reconciliation_reviews WHERE provider_event_key='${unknown.eventId}'
    AND reason='UNKNOWN_PROVIDER_ORDER' AND event_id IS NULL;`), "1");
  assert.equal(sql(`SELECT COUNT(*) FROM payment_reconciliation_reviews r JOIN payment_events e ON e.event_id=r.event_id
    WHERE e.restaurant_id=${tenant} AND r.reason IN ('BINDING_CONFLICT','INVALID_AMOUNT');`), "4");
  invariant();
  console.log(`Fixture ${tag} retained. ${checks} billing integrity checks passed; scenario invariants held.`);
}

Promise.resolve().then(process.argv.includes("--migrate") ? migration : http)
  .catch(error => { console.error(error.message); process.exitCode = 1; });
