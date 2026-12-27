// Local Docker/MySQL integration regression. Uses synthetic provider evidence only.
const assert = require("node:assert/strict");
const { execFileSync } = require("node:child_process");
const { createHmac, randomBytes } = require("node:crypto");

const jwtSecret = process.env.BILLING_QA_JWT_SECRET;
const webhookSecret = process.env.BILLING_QA_WEBHOOK_SECRET;
const dbPassword = process.env.BILLING_QA_DB_PASSWORD;
const account = "acct_billing_qa";
const tag = process.env.BILLING_QA_FIXTURE_TAG || "billqa-" + randomBytes(6).toString("hex");
const origin = "http://127.0.0.1:18080";
const rounds = 8;
let checks = 0;

function sql(input) {
  return execFileSync("docker", [
    "exec", "-i", "-e", "MYSQL_PWD", "restaurant-route-qa-db",
    "mysql", "-u", process.env.BILLING_QA_DB_USER || "restaurant_app", "-BN",
    process.env.BILLING_QA_DB_NAME || "restaurant_saas"
  ], { input, encoding: "utf8", env: { ...process.env, MYSQL_PWD: dbPassword } }).trim();
}

function createFixture(orderCount = 40, currency = "INR") {
  assert.match(tag, /^billqa-[a-f0-9]{12}$/);
  assert.match(currency, /^[A-Z]{3}$/);
  const values = Array.from({ length: orderCount }, (_, i) =>
    "(@tenant, '" + tag + "-" + (i + 1) + "', 'WAITER_POS', 125.50, 125.50)").join(",\n");
  const result = sql([
    "START TRANSACTION;",
    "INSERT INTO restaurants(restaurant_name,slug,currency) VALUES('Billing QA','" + tag + "','" + currency + "');",
    "SET @tenant=LAST_INSERT_ID();",
    "INSERT INTO restaurants(restaurant_name,slug,currency) VALUES('Billing QA Other','" + tag + "-other','INR');",
    "SET @other=LAST_INSERT_ID();",
    "INSERT INTO users(name,email,password_hash,status,email_verified_at) VALUES",
    "('Billing Test','" + tag + "@example.test','fixture-no-login','ACTIVE',UTC_TIMESTAMP()),",
    "('Billing Other','" + tag + "-other@example.test','fixture-no-login','ACTIVE',UTC_TIMESTAMP());",
    "SET @user=LAST_INSERT_ID();",
    "SET @otherUser=(SELECT user_id FROM users WHERE email='" + tag + "-other@example.test');",
    "INSERT INTO users(name,email,password_hash,status,email_verified_at) VALUES('Billing Approver','" + tag + "-approver@example.test','fixture-no-login','ACTIVE',UTC_TIMESTAMP());",
    "SET @approver=LAST_INSERT_ID();",
    "INSERT INTO restaurant_members(restaurant_id,user_id,role) VALUES (@tenant,@user,'OWNER'),(@other,@otherUser,'OWNER'),(@tenant,@approver,'MANAGER');",
    "INSERT INTO orders(restaurant_id,order_number,order_source,subtotal,total_amount) VALUES " + values + ";",
    "COMMIT;",
    "SELECT @tenant,@user,@other,@otherUser,@approver;",
    "SELECT order_id FROM orders WHERE restaurant_id=@tenant ORDER BY order_id;"
  ].join("\n")).split(/\s+/).map(Number);
  assert.equal(result.length, orderCount + 5);
  const [tenant, user, other, otherUser, approver, ...orders] = result;
  return { tenant, user, other, otherUser, approver, orders };
}

function bearer(userId, email) {
  const encode = value => Buffer.from(JSON.stringify(value)).toString("base64url");
  const now = Math.floor(Date.now() / 1000);
  const payload = encode({ alg: "HS256", typ: "JWT" }) + "." +
    encode({ sub: String(userId), email, type: "access", iat: now, exp: now + 900 });
  return payload + "." + createHmac("sha256", jwtSecret).update(payload).digest("base64url");
}

function signed(event) {
  const raw = JSON.stringify(event);
  return { raw, signature: createHmac("sha256", webhookSecret).update(raw).digest("hex") };
}

async function post(path, body, headers = {}) {
  const response = await fetch(origin + "/api/v1" + path, {
    method: "POST",
    headers: { "Content-Type": "application/json", ...headers },
    body: typeof body === "string" ? body : JSON.stringify(body)
  });
  return { status: response.status, body: await response.json() };
}

function check(label, results, expected) {
  const actual = results.map(result => result.status);
  assert.deepEqual(actual, expected, label + " " + JSON.stringify(results.map(result => result.body.error)));
  checks++;
  console.log(label + " => " + actual.join(", "));
}

async function main() {
  assert.ok(jwtSecret?.length >= 32 && webhookSecret?.length >= 32 && dbPassword);
  const health = await fetch(origin + "/api/v1/health").then(response => response.json());
  assert.equal(health.environment, process.env.BILLING_QA_APP_ENV || "development");
  assert.equal(health.database, "connected");

  const { tenant, user, other, otherUser, approver, orders } = createFixture();
  const auth = { Authorization: "Bearer " + bearer(user, tag + "@example.test"), "X-Restaurant-Id": String(tenant) };
  const otherAuth = { Authorization: "Bearer " + bearer(otherUser, tag + "-other@example.test"),
                      "X-Restaurant-Id": String(other) };
  const create = (orderId, method, extra = {}, headers = auth) =>
    post("/payments/create", { orderId, method, ...extra }, headers);
  const approverAuth = { Authorization: "Bearer " + bearer(approver, tag + "-approver@example.test"), "X-Restaurant-Id": String(tenant) };
  const refund = async (paymentId, headers = auth, body = {}) => {
    const request = await post("/payments/" + paymentId + "/refund-requests", {reason:"QA offline refund",...body}, headers);
    if (request.status !== 201) return request;
    return post("/payments/" + paymentId + "/refund-requests/" + request.body.request.requestId + "/decision",
      {decision:"APPROVE",note:"Synthetic QA settlement"},approverAuth);
  };
  let eventNo = 0;
  const event = (payment, extra = {}) => ({
    eventId: tag + "-event-" + (++eventNo), eventType: "payment.captured", provider: "RAZORPAY",
    providerAccountId: account, providerOrderId: payment.providerOrderId,
    providerPaymentId: tag + "-capture-" + payment.paymentId, amount: payment.amount,
    currency: payment.currency, ...extra
  });
  const webhook = input => {
    const { raw, signature } = signed(input);
    return post("/payments/webhook", raw, { "X-Payment-Signature": signature });
  };
  const verify = (payment, input, headers = auth) => {
    const { raw, signature } = signed(input);
    return post("/payments/verify", { paymentId: payment.paymentId, providerEvent: raw, signature }, headers);
  };
  const startOnline = async orderId => {
    const result = await create(orderId, "ONLINE");
    check("ONLINE attempt remains pending", [result], [201]);
    assert.equal(result.body.payment.status, "PENDING");
    return result.body.payment;
  };
  const race = (label, results, success, conflict) =>
    check(label, results.sort((a, b) => a.status - b.status), [success, conflict]);

  let index = 0;
  const cashOrder = orders[index++];
  const cash = await create(cashOrder, "CASH");
  check("CASH settles unpaid order and rejects duplicate", [cash, await create(cashOrder, "CASH")], [201, 409]);
  assert.equal(cash.body.invoice.status, "PAID");
  assert.equal(cash.body.payment.amount, "125.50");
  check("cross-tenant create and refund", [
    await create(cashOrder, "CASH", {}, otherAuth), await refund(cash.body.payment.paymentId, otherAuth)
  ], [404, 404]);
  check("reject partial request to offline full-refund route", [
    await refund(cash.body.payment.paymentId, auth, { amount: "126.00" })
  ], [400]);
  race("concurrent duplicate offline refund", await Promise.all([
    refund(cash.body.payment.paymentId), refund(cash.body.payment.paymentId)
  ]), 200, 409);

  const mixed = orders[index++];
  const pending = await startOnline(mixed);
  const paidCash = await create(mixed, "CASH");
  check("CASH wins and late ONLINE verification and webhook both conflict", [
    paidCash, await verify(pending, event(pending)), await webhook(event(pending))
  ], [201, 409, 409]);
  check("wrong pending payment cannot void a paid invoice", [await refund(pending.paymentId)], [409]);

  const validated = await startOnline(orders[index++]);
  const proof = event(validated);
  check("capture amount, currency, account, provider and tenant", [
    await verify(validated, { ...proof, eventId: proof.eventId + "-bad-amount", amount: "125.49" }),
    await webhook({ ...proof, eventId: proof.eventId + "-bad-currency", currency: "USD" }),
    await webhook({ ...proof, providerAccountId: "wrong_account" }),
    await webhook({ ...proof, provider: "MANUAL" }),
    await verify(validated, proof, otherAuth)
  ], [400, 400, 401, 401, 404]);
  check("legacy browser verification cannot assert capture", [
    await post("/payments/verify", {
      paymentId: validated.paymentId, providerOrderId: validated.providerOrderId,
      providerPaymentId: proof.providerPaymentId, signature: "0".repeat(64)
    }, auth)
  ], [400]);
  const doubleEvent = await Promise.all([verify(validated, proof), webhook(proof)]);
  check("same capture event through verify and webhook is idempotent", doubleEvent, [200, 200]);
  assert.deepEqual(doubleEvent.map(x => x.body.idempotentReplay === true).sort(), [false, true]);
  const providerRefund = event(validated, { eventType: "refund.processed" });
  check("ONLINE needs signed full refund and rejects excessive amount", [
    await refund(validated.paymentId),
    await webhook({ ...providerRefund, eventId: providerRefund.eventId + "-bad-amount", amount: "126.00" }),
    await webhook(providerRefund),
    await webhook(providerRefund)
  ], [409, 400, 200, 200]);

  const failed = await startOnline(orders[index++]);
  check("provider failure permits later capture and ONLINE refund still needs signed evidence", [
    await webhook(event(failed, { eventType: "payment.failed" })),
    await verify(failed, event(failed)),
    await refund(failed.paymentId)
  ], [200, 200, 409]);

  const cashRace = orders[index++];
  race("two simultaneous CASH settlements", await Promise.all([
    create(cashRace, "CASH"), create(cashRace, "CASH")
  ]), 201, 409);
  for (let round = 0; round < rounds; round++) {
    const verifyOrder = orders[index++];
    const verifyAttempt = await startOnline(verifyOrder);
    const verifyRace = await Promise.all([
      create(verifyOrder, "CASH"), verify(verifyAttempt, event(verifyAttempt))
    ]);
    assert.deepEqual(verifyRace.map(r => r.status).sort((a,b) => a-b),
      verifyRace[0].status === 201 ? [201, 409] : [200, 409]);
    check("CASH / verify race " + (round + 1), verifyRace,
      verifyRace[0].status === 201 ? [201, 409] : [409, 200]);

    const webhookOrder = orders[index++];
    const webhookAttempt = await startOnline(webhookOrder);
    const webhookRace = await Promise.all([
      create(webhookOrder, "CASH"), webhook(event(webhookAttempt))
    ]);
    check("CASH / webhook race " + (round + 1), webhookRace,
      webhookRace[0].status === 201 ? [201, 409] : [409, 200]);

    const twoPending = orders[index++];
    const first = await startOnline(twoPending);
    const second = await startOnline(twoPending);
    race("two ONLINE captures " + (round + 1), await Promise.all([
      verify(first, event(first)), webhook(event(second))
    ]), 200, 409);

    const refundOrder = orders[index++];
    const refundAttempt = await startOnline(refundOrder);
    const refundWinner = await create(refundOrder, "CASH");
    assert.equal(refundWinner.status, 201);
    check("concurrent refund and losing capture " + (round + 1), await Promise.all([
      refund(refundWinner.body.payment.paymentId), webhook(event(refundAttempt))
    ]), [200, 409]);
  }

  const evidence = sql([
    "SELECT 'orders', payment_status, COUNT(*) FROM orders WHERE restaurant_id=" + tenant + " GROUP BY payment_status;",
    "SELECT 'payments', status, COUNT(*), SUM(amount) FROM payments WHERE restaurant_id=" + tenant + " GROUP BY status;",
    "SELECT 'invoices', status, COUNT(*), SUM(total_amount) FROM invoices WHERE restaurant_id=" + tenant + " GROUP BY status;",
    "SELECT 'refund_events', COUNT(*), SUM(CAST(JSON_UNQUOTE(JSON_EXTRACT(e.payload_json,'$.amount')) AS DECIMAL(12,2)))",
    "FROM payment_events e WHERE restaurant_id=" + tenant + " AND e.event_type IN ('payment.refunded','refund.processed') " +
      "AND e.processing_status IN ('LEGACY','RESOLVED');",
    "SELECT 'duplicate_settlements', COUNT(*) FROM (SELECT order_id FROM payments WHERE restaurant_id=" + tenant +
      " AND status IN ('SUCCEEDED','REFUNDED') GROUP BY order_id HAVING COUNT(*)>1) d;",
    "SELECT 'invalid_invoice_state', COUNT(*) FROM orders o LEFT JOIN invoices i ON i.restaurant_id=o.restaurant_id AND i.order_id=o.order_id",
    "WHERE o.restaurant_id=" + tenant + " AND ((o.payment_status='PAID' AND (i.status IS NULL OR i.status<>'PAID')) OR " +
      "(o.payment_status='REFUNDED' AND (i.status IS NULL OR i.status<>'VOID')));",
    "SELECT 'orphans_or_total_mismatches', COUNT(*) FROM payments p LEFT JOIN invoices i ON i.restaurant_id=p.restaurant_id " +
      "AND i.order_id=p.order_id AND i.invoice_id=p.invoice_id LEFT JOIN orders o ON o.restaurant_id=p.restaurant_id AND o.order_id=p.order_id " +
      "WHERE p.restaurant_id=" + tenant + " AND (i.invoice_id IS NULL OR o.order_id IS NULL OR p.amount<>i.total_amount OR p.amount<>o.total_amount);",
    "SELECT 'invalid_success_count', COUNT(*) FROM orders o WHERE o.restaurant_id=" + tenant +
      " AND o.payment_status='PAID' AND (SELECT COUNT(*) FROM payments p WHERE p.restaurant_id=o.restaurant_id AND p.order_id=o.order_id AND p.status='SUCCEEDED')<>1;",
    "SELECT 'other_tenant_payments', COUNT(*) FROM payments WHERE restaurant_id=" + other + ";"
  ].join("\n"));
  console.log(evidence);
  for (const label of ["duplicate_settlements", "invalid_invoice_state", "orphans_or_total_mismatches",
                       "invalid_success_count", "other_tenant_payments"]) {
    assert.ok(evidence.split("\n").includes(label + "\t0"), label);
  }
  assert.ok(evidence.includes("refund_events\t10\t1255.00"));
  console.log("Fixture " + tag + " retained. " + checks + " HTTP regression checks passed.");
}

if (require.main === module) {
  main().catch(error => { console.error(error.message); process.exitCode = 1; });
}
module.exports = { account, bearer, createFixture, signed, sql, tag };
