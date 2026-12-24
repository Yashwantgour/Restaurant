// Local, synthetic provider fixtures. No outbound provider calls.
const assert = require("node:assert/strict");
const { createHmac, createHash } = require("node:crypto");
const { readFileSync } = require("node:fs");
const { join } = require("node:path");
const { account, bearer, createFixture, sql, tag } = require("./billing_settlement_qa.cjs");

const accountB = "acct_billing_qa_second";
const secretA = process.env.BILLING_QA_WEBHOOK_SECRET;
const secretB = process.env.BILLING_QA_WEBHOOK_SECRET_SECOND;

function migration() {
  const marker = "SELECT COUNT(*) FROM schema_migrations WHERE version='008';";
  const ddl = `SELECT COUNT(*) FROM information_schema.statistics WHERE table_schema=DATABASE()
    AND table_name='payment_events' AND index_name='uq_payment_event_scope';`;
  const queryEvents = `SELECT event_id,restaurant_id,payment_id,provider_event_id,event_type,
    payload_json,processed_at FROM payment_events ORDER BY event_id;`;
  const queryPayments = "SELECT * FROM payments ORDER BY payment_id;";
  const queryInvoices = "SELECT * FROM invoices ORDER BY invoice_id;";
  const queryAudit = "SELECT COUNT(*) FROM audit_logs;";
  const original = sql(queryEvents);
  const originalPayments = sql(queryPayments);
  const originalInvoices = sql(queryInvoices);
  const originalAudit = sql(queryAudit);
  assert.ok(original.length > 0 && originalPayments.length > 0 && originalInvoices.length > 0);
  assert.equal(sql(marker), "0");
  assert.equal(sql(ddl), "0");
  const script = readFileSync(join(__dirname, "../../migrations/008_payment_webhook_reconciliation.sql"), "utf8");

  sql(script.split("CREATE TABLE IF NOT EXISTS payment_event_security_conflicts")[0]);
  assert.equal(sql(ddl), "3");
  assert.equal(sql(marker), "0");
  assert.equal(sql(`SELECT COUNT(*) FROM information_schema.tables WHERE table_schema=DATABASE()
    AND table_name IN ('payment_reconciliations','payment_event_security_conflicts');`), "0");
  console.log("Interrupted after ALTER => scoped index present, both tables and migration marker absent");

  sql(script);
  assert.equal(sql(marker), "1");
  assert.ok(Number(sql("SELECT COUNT(*) FROM payment_reconciliations WHERE status='REQUIRES_COMPENSATION';")) > 0);
  const snapshotQuery = "SELECT * FROM payment_reconciliations ORDER BY reconciliation_id;";
  const reconciliations = sql(snapshotQuery);
  sql(script);
  assert.ok(sql(queryEvents) === original, "original event fields preserved");
  assert.ok(sql(queryPayments) === originalPayments, "payment data and bindings preserved");
  assert.ok(sql(queryInvoices) === originalInvoices, "invoice data preserved");
  assert.equal(sql(queryAudit), originalAudit);
  assert.ok(sql(snapshotQuery) === reconciliations, "reapplication preserves reconciliation data");
  console.log("Migration resumed and replayed => existing events, payments, invoices and audit count preserved");
  console.log(sql("SELECT 'historical_reconciliation',status,COUNT(*) FROM payment_reconciliations GROUP BY status;"));
}

async function http() {
  const { tenant, user, other, otherUser, orders } = createFixture(21);
  const auth = { Authorization: "Bearer " + bearer(user, tag + "@example.test"), "X-Restaurant-Id": String(tenant) };
  const otherAuth = { Authorization: "Bearer " + bearer(otherUser, tag + "-other@example.test"),
    "X-Restaurant-Id": String(other) };
  let index = 0;
  let eventIndex = 0;
  let checks = 0;

  async function request(path, body, headers, second = false) {
    const response = await fetch(`http://127.0.0.1:${second ? 18082 : 18080}/api/v1${path}`, {
      method: "POST", headers: { "Content-Type": "application/json", ...headers },
      body: typeof body === "string" ? body : JSON.stringify(body)
    });
    return { status: response.status, body: await response.json() };
  }

  function check(label, actual, expected, status) {
    assert.equal(actual.status, expected, label + " " + JSON.stringify(actual.body));
    if (status) assert.equal(actual.body.providerEventStatus, status, label);
    checks++;
    console.log(`${label} => ${actual.status}${status ? " " + status : ""}`);
    return actual.body;
  }

  const create = (orderId, method, second = false) => request("/payments/create", { orderId, method }, auth, second);
  async function start(orderId = orders[index++], second = false) {
    const result = await create(orderId, "ONLINE", second);
    assert.equal(result.status, 201);
    return result.body.payment;
  }

  function event(payment, fields = {}) {
    return { eventId: `${tag}-event-${++eventIndex}`, eventType: "payment.captured", provider: "RAZORPAY",
      providerAccountId: account, providerOrderId: payment.providerOrderId,
      providerPaymentId: `${tag}-capture-${payment.paymentId}`, amount: payment.amount, currency: payment.currency,
      ...fields };
  }

  const refund = (payment, fields) => event(payment, { eventType: "refund.processed", ...fields });
  function sign(raw, second) {
    return createHmac("sha256", second ? secretB : secretA).update(raw).digest("hex");
  }
  function webhook(value, second = false, invalidSignature = false) {
    const raw = typeof value === "string" ? value : JSON.stringify(value);
    return request("/payments/webhook", raw, { "X-Payment-Signature": invalidSignature ? "0".repeat(64) : sign(raw, second) }, second);
  }

  const a = await start();
  const proof = event(a);
  check("Unauthenticated identity is not reserved", await webhook(proof, false, true), 401);
  check("Mismatched provider account", await webhook({ ...proof, providerAccountId: accountB }), 401);
  check("Unknown provider order", await webhook({ ...proof, providerOrderId: "unknown" }), 404);
  const raw = JSON.stringify(proof);
  const verify = { paymentId: a.paymentId, providerEvent: raw, signature: sign(raw, false) };
  check("Cross-tenant verification is rejected", await request("/payments/verify", verify, otherAuth), 404);
  const deliveries = await Promise.all(Array.from({ length: 8 }, () => webhook(proof)));
  for (const delivery of deliveries) check("Concurrent identical capture", delivery, 200, "SETTLED");
  assert.equal(deliveries.filter(x => x.body.idempotentReplay === true).length, 7);
  const changed = { ...proof, currency: "USD" };
  check("Authenticated same identity with changed fields", await webhook(changed), 409);
  check("Changed-field conflict replay", await webhook(changed), 409);
  check("Authenticated same identity with differently formatted bytes", await webhook(raw + " "), 409);
  check("Provider event ID casing is significant", await webhook({ ...proof, eventId: proof.eventId.toUpperCase() }),
    200, "DUPLICATE");
  const digest = createHash("sha256").update(raw).digest("hex");
  assert.equal(sql(`SELECT CONCAT(COUNT(*),':',MIN(payload_sha256)) FROM payment_events
    WHERE provider_account_id='${account}' AND event_key='${proof.eventId}';`), "1:" + digest);
  assert.equal(sql(`SELECT COUNT(*) FROM payment_event_security_conflicts c JOIN payment_events e ON e.event_id=c.event_id
    WHERE e.event_key='${proof.eventId}';`), "2");
  check("Separate identity with wrong currency", await webhook(event(a, { currency: "USD" })), 400);
  check("Separate identity with wrong amount", await webhook(event(a, { amount: "125.49" })), 400);
  const b = await start(undefined, true);
  check("Same event ID and capture ID in a second independently signed account", await webhook(event(b, {
    eventId: proof.eventId, providerAccountId: accountB, providerPaymentId: proof.providerPaymentId
  }), true), 200, "SETTLED");
  const wrongBinding = await start();
  check("Capture ID cannot be rebound within its provider account", await webhook(event(wrongBinding, {
    providerPaymentId: proof.providerPaymentId
  })), 409);
  const competingIdentity = [await start(), await start()];
  const firstIdentity = event(competingIdentity[0]);
  const contested = await Promise.all([
    webhook(firstIdentity), webhook(event(competingIdentity[1], { eventId: firstIdentity.eventId }))
  ]);
  contested.sort((x, y) => x.status - y.status);
  check("Concurrent reuse across orders, first committed identity", contested[0], 200, "SETTLED");
  check("Concurrent reuse across orders, conflicting identity", contested[1], 409);
  assert.equal(sql(`SELECT COUNT(*) FROM payment_event_security_conflicts c JOIN payment_events e ON e.event_id=c.event_id
    WHERE e.event_key='${firstIdentity.eventId}';`), "1");
  check("Capture followed by refund", await webhook(refund(a)), 200, "RESOLVED");
  check("Second refund ID for the same capture", await webhook(refund(a)), 200, "DUPLICATE");

  const early = await start();
  const earlyRefund = refund(early);
  const waiting = check("Refund before capture", await webhook(earlyRefund), 200, "PENDING");
  assert.equal(waiting.payment.status, "PENDING");
  assert.equal(waiting.invoice.status, "ISSUED");
  const reconciled = check("Capture reconciles early refund", await webhook(event(early)), 200, "RESOLVED");
  assert.equal(reconciled.payment.status, "REFUNDED");
  assert.equal(reconciled.invoice.status, "VOID");
  const cashBetweenOrder = orders[index++];
  const cashBetweenAttempt = await start(cashBetweenOrder);
  check("Refund waiting on a second order", await webhook(refund(cashBetweenAttempt)), 200, "PENDING");
  const cashBetween = check("CASH during pending refund", await create(cashBetweenOrder, "CASH"), 201).payment;
  check("Matching capture resolves pending refund without undoing CASH", await webhook(event(cashBetweenAttempt)),
    200, "RESOLVED");
  assert.equal(sql(`SELECT status FROM payments WHERE payment_id=${cashBetween.paymentId};`), "SUCCEEDED");

  const cashOrder = orders[index++];
  const afterCash = await start(cashOrder);
  const cash = check("CASH wins", await create(cashOrder, "CASH"), 201).payment;
  const lateCapture = event(afterCash);
  check("Losing capture after CASH", await webhook(lateCapture), 409);
  check("Losing capture retry", await webhook(lateCapture), 409);
  check("Losing capture with a new event ID", await webhook(event(afterCash)), 409);
  const idFilter = `restaurant_id=${tenant} AND payment_id=${afterCash.paymentId}`;
  assert.equal(sql(`SELECT CONCAT(COUNT(*),':',MIN(status),':',COUNT(refund_event_id)) FROM payment_reconciliations
    WHERE ${idFilter};`), "1:REQUIRES_COMPENSATION:0");
  // An operator can mark a verified external submission as pending. This simulates that state, without an API call.
  sql(`UPDATE payment_reconciliations SET status='COMPENSATION_PENDING'
    WHERE ${idFilter} AND status='REQUIRES_COMPENSATION';`);
  const compensation = refund(afterCash);
  check("Compensation requires a provider signature", await webhook(compensation, false, true), 401);
  check("Compensation in wrong currency is rejected", await webhook(refund(afterCash, { currency: "USD" })), 400);
  check("Authenticated full compensation resolves item", await webhook(compensation), 200, "RESOLVED");
  check("Compensation retry returns committed result", await webhook(compensation), 200, "RESOLVED");
  assert.equal(sql(`SELECT status FROM payments WHERE payment_id=${cash.paymentId};`), "SUCCEEDED");

  const onlineOrder = orders[index++];
  const winner = await start(onlineOrder);
  const loser = await start(onlineOrder);
  check("First ONLINE capture wins", await webhook(event(winner)), 200, "SETTLED");
  check("Losing capture after another ONLINE settlement", await webhook(event(loser)), 409);
  check("Authenticated refund of losing ONLINE capture", await webhook(refund(loser)), 200, "RESOLVED");
  assert.equal(sql(`SELECT status FROM payments WHERE payment_id=${winner.paymentId};`), "SUCCEEDED");

  const failure = await start();
  const failed = check("Failure before capture", await webhook(event(failure, { eventType: "payment.failed" })), 200, "APPLIED");
  assert.equal(failed.payment.status, "FAILED");
  check("Later confirmed capture", await webhook(event(failure)), 200, "SETTLED");
  check("Later failure preserves capture", await webhook(event(failure, { eventType: "payment.failed" })), 200, "DUPLICATE");

  for (let round = 1; round <= 8; ++round) {
    const racing = await start();
    const captureProof = webhook(event(racing));
    const refundProof = webhook(refund(racing));
    const both = await Promise.all([captureProof, refundProof]);
    check(`Concurrent capture, round ${round}`, both[0], 200);
    check(`Concurrent refund, round ${round}`, both[1], 200);
    assert.equal(sql(`SELECT CONCAT(p.status,':',i.status,':',o.payment_status) FROM payments p
      JOIN invoices i ON p.restaurant_id=i.restaurant_id AND p.invoice_id=i.invoice_id
      JOIN orders o ON o.restaurant_id=p.restaurant_id AND o.order_id=p.order_id WHERE p.payment_id=${racing.paymentId};`),
      "REFUNDED:VOID:REFUNDED");
  }

  const legacy = sql(`SELECT CAST(payload_json AS CHAR) FROM payment_events WHERE provider_account_id='${account}'
    AND processing_status='LEGACY' AND event_type='payment.captured' AND payload_sha256 IS NULL ORDER BY event_id LIMIT 1;`);
  assert.ok(legacy);
  const legacyReplay = check("Migrated historical event replay", await webhook(legacy), 200, "APPLIED");
  assert.equal(legacyReplay.idempotentReplay, true);
  check("Pinned historical replay rejects changed bytes", await webhook(legacy + " "), 409);

  const integrity = sql(`
    SELECT 'duplicate_successful_settlements',COUNT(*) FROM (SELECT order_id FROM payments WHERE restaurant_id=${tenant}
      AND status IN ('SUCCEEDED','REFUNDED') GROUP BY order_id HAVING COUNT(*)>1) d;
    SELECT 'orphan_or_wrong_order_refs',COUNT(*) FROM payment_reconciliations r
      LEFT JOIN payments p ON p.restaurant_id=r.restaurant_id AND p.order_id=r.order_id AND p.payment_id=r.payment_id
      LEFT JOIN invoices i ON i.restaurant_id=p.restaurant_id AND i.order_id=p.order_id AND i.invoice_id=p.invoice_id
      LEFT JOIN payment_events e ON e.restaurant_id=r.restaurant_id AND e.payment_id=r.payment_id AND e.event_id=r.refund_event_id
      WHERE r.restaurant_id=${tenant} AND (p.payment_id IS NULL OR i.invoice_id IS NULL OR r.currency<>p.currency
        OR r.amount<>p.amount OR (r.refund_event_id IS NOT NULL AND (e.event_id IS NULL OR
          BINARY JSON_UNQUOTE(JSON_EXTRACT(e.payload_json,'$.currency'))<>BINARY r.currency OR
          BINARY JSON_UNQUOTE(JSON_EXTRACT(e.payload_json,'$.providerPaymentId'))<>r.provider_payment_id)));
    SELECT 'orphan_events',COUNT(*) FROM payment_events e LEFT JOIN payments p
      ON p.restaurant_id=e.restaurant_id AND p.payment_id=e.payment_id WHERE p.payment_id IS NULL;
    SELECT 'untracked_losing_captures',COUNT(*) FROM payment_events e
      LEFT JOIN payment_reconciliations r ON r.restaurant_id=e.restaurant_id AND r.payment_id=e.payment_id
        AND r.provider=e.provider AND r.provider_account_id=e.provider_account_id
        AND r.provider_payment_id=BINARY JSON_UNQUOTE(JSON_EXTRACT(e.payload_json,'$.providerPaymentId'))
      WHERE e.restaurant_id=${tenant} AND e.processing_status='REQUIRES_COMPENSATION' AND r.reconciliation_id IS NULL;
    SELECT 'false_or_duplicate_refunds',COUNT(*) FROM payment_reconciliations r WHERE r.restaurant_id=${tenant}
      AND ((r.status='RESOLVED' AND (r.refund_event_id IS NULL OR r.capture_event_id IS NULL)) OR
           (r.refund_event_id IS NOT NULL AND EXISTS(SELECT 1 FROM payment_reconciliations r2
             WHERE r2.refund_event_id=r.refund_event_id AND r2.reconciliation_id<>r.reconciliation_id)));
    SELECT 'cross_tenant_payments',COUNT(*) FROM payments WHERE restaurant_id=${other};`);
  for (const line of integrity.split(/\r?\n/)) assert.match(line, /\t0$/);
  console.log(integrity);
  console.log(`Fixture ${tag} retained. ${checks} webhook HTTP checks passed.`);
}

Promise.resolve().then(process.argv.includes("--migrate") ? migration : http)
  .catch(error => { console.error(error.message); process.exitCode = 1; });
