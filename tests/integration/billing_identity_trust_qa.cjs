// Requires the isolated upgraded QA database, a running QA backend and restricted QA credentials.
const assert = require("node:assert/strict");
const { execFileSync } = require("node:child_process");
const { createHash, createHmac, randomBytes } = require("node:crypto");
const { account, bearer, createFixture, signed, sql, tag } = require("./billing_settlement_qa.cjs");

const origin = "http://127.0.0.1:18080/api/v1";
const simpleHash = input => createHash("sha256").update(input).digest("hex");
const password = randomBytes(20).toString("hex") + "aA1!";
let checks = 0;

function restricted(role, statement) {
  const user = process.env[`DB_${role}_USER`];
  const pass = process.env[`DB_${role}_PASSWORD`];
  assert.match(user, /^billing_qa_/);
  return execFileSync("docker", ["exec", "-i", "-e", "MYSQL_PWD", "restaurant-route-qa-db", "mysql",
    "-u", user, "-BN", "restaurant_saas"], { input: statement + "\n", encoding: "utf8",
    env: { ...process.env, MYSQL_PWD: pass }, stdio: ["pipe", "pipe", "pipe"] }).trim();
}

function deny(label, role, statement, code = /ERROR (1142|1143|1370)\b/) {
  assert.throws(() => restricted(role, statement), error => code.test(String(error.stderr)), label);
  console.log(label + " => denied");
  ++checks;
}

function auth(user, email, tenant) {
  return { Authorization: "Bearer " + bearer(user, email), "X-Restaurant-Id": String(tenant) };
}

async function request(path, data, headers = {}, method = "POST") {
  const response = await fetch(origin + path, { method, headers: { "Content-Type": "application/json", ...headers },
    body: data === undefined || typeof data === "string" ? data : JSON.stringify(data) });
  return { status: response.status, body: await response.json() };
}

function check(label, result, expected) {
  assert.equal(result.status, expected, label + " " + (result.body.error?.code ?? ""));
  console.log(label + " => " + result.status);
  ++checks;
  return result.body;
}

async function identity(fixture) {
  const { tenant, user, other, otherUser } = fixture;
  const email = tag + "@example.test";
  const owner = auth(user, email, tenant);
  const ownerMember = sql(`SELECT member_id FROM restaurant_members WHERE restaurant_id=${tenant} AND user_id=${user}`);
  const otherMember = sql(`SELECT member_id FROM restaurant_members WHERE restaurant_id=${other} AND user_id=${otherUser}`);
  for (const [label, statement] of [
    ["Ordinary membership role changes", `UPDATE restaurant_members SET role='OWNER' WHERE member_id=${ownerMember}`],
    ["Ordinary membership suspension", `UPDATE restaurant_members SET status='SUSPENDED' WHERE member_id=${ownerMember}`],
    ["Ordinary cross-tenant reassignment", `UPDATE restaurant_members SET restaurant_id=${other} WHERE member_id=${ownerMember}`],
    ["Ordinary membership insertion", `INSERT INTO restaurant_members(restaurant_id,user_id,role) VALUES(${other},${user},'OWNER')`],
    ["Ordinary privileged password or status changes", `UPDATE users SET password_hash='fixture',status='ACTIVE' WHERE user_id=${user}`],
    ["Ordinary platform role changes", `INSERT INTO platform_roles(user_id,role) VALUES(${user},'SUPER_ADMIN')`],
    ["Ordinary permission changes", "UPDATE role_permissions SET role_code='CASHIER' WHERE role_code='OWNER'"],
    ["Ordinary verification token changes", "UPDATE email_verification_tokens SET used_at=NULL WHERE 1=0"],
    ["Ordinary password-reset token changes", "UPDATE password_reset_tokens SET used_at=NULL WHERE 1=0"],
    ["Ordinary refresh token changes", "UPDATE refresh_tokens SET revoked_at=NULL WHERE 1=0"],
    ["Ordinary restaurant status changes", `UPDATE restaurants SET status='ACTIVE' WHERE restaurant_id=${tenant}`],
    ["Ordinary membership procedure", `CALL billing012_membership(${tenant},${user},${otherUser},'ADD','OWNER','ACTIVE')`]
  ]) deny(label, "RUNTIME", statement);
  restricted("RUNTIME", `UPDATE restaurants SET restaurant_name='Billing QA Profile' WHERE restaurant_id=${tenant}`);
  assert.equal(sql(`SELECT restaurant_name FROM restaurants WHERE restaurant_id=${tenant}`), "Billing QA Profile");
  ++checks;
  deny("Trusted login direct membership changes", "BILLING", "UPDATE restaurant_members SET status='ACTIVE' WHERE 1=0");
  deny("Trusted cross-tenant caller", "BILLING",
    `CALL billing012_membership(${other},${user},${otherUser},'ROLE','WAITER',NULL)`, /ERROR 1644\b/);
  deny("Trusted owner bootstrap into existing tenant", "BILLING", `CALL billing012_owner(${tenant},${user})`, /ERROR 1644\b/);
  deny("Trusted restaurant suspension without platform authority", "BILLING",
    `CALL billing012_restaurant_status(${user},${other},'SUSPENDED')`, /ERROR 1644\b/);
  check("Owner cannot edit an employee in another tenant", await request("/employees/" + otherMember + "/role",
    { role: "WAITER" }, owner, "PATCH"), 404);

  const created = check("Owner registration", await request("/auth/register", {
    name: "Billing QA Registered Owner", email: tag + "-owner@example.test", password,
    restaurantName: "Billing QA Owner Restaurant", restaurantSlug: tag + "-owner"
  }), 201);
  assert.equal(created.membership.role, "OWNER");
  const ownerProof = randomBytes(32).toString("hex");
  sql(`INSERT INTO email_verification_tokens(user_id,token_hash,expires_at) VALUES
    (${created.user.userId},'${simpleHash(ownerProof)}',UTC_TIMESTAMP(3)+INTERVAL 5 MINUTE)`);
  check("Registered owner verifies email", await request("/auth/verify-email", { token: ownerProof }), 200);
  check("Registered owner logs in", await request("/auth/login",
    { email: tag + "-owner@example.test", password }), 200);
  const employeeEmail = tag + "-manager@example.test";
  const manager = check("Owner invites manager", await request("/employees/invite",
    { name: "Billing QA Manager", email: employeeEmail, role: "MANAGER" }, owner), 201).employee;
  const proof = randomBytes(32).toString("hex");
  // Seed a separately known QA invitation proof. The original email delivery is outside this test.
  sql(`INSERT INTO email_verification_tokens(user_id,token_hash,expires_at) VALUES
    (${manager.userId},'${simpleHash(proof)}',UTC_TIMESTAMP(3)+INTERVAL 5 MINUTE)`);
  const managerName = "A".repeat(140);
  check("Manager accepts invitation with a supported display name", await request("/employees/accept-invite",
    { token: proof, password, name: managerName }), 200);
  assert.equal(sql(`SELECT name FROM users WHERE user_id=${manager.userId}`), managerName);
  const managerHeaders = auth(manager.userId, employeeEmail, tenant);
  const member = check("Manager creates employee", await request("/employees",
    { name: "Billing QA Cashier", email: tag + "-cashier@example.test", role: "CASHIER", password }, managerHeaders), 201).employee;
  check("Owner changes employee role", await request("/employees/" + member.memberId + "/role",
    { role: "WAITER" }, owner, "PATCH"), 200);
  check("Owner suspends employee", await request("/employees/" + member.memberId + "/status",
    { status: "SUSPENDED" }, owner, "PATCH"), 200);
  check("Owner removes employee", await request("/employees/" + member.memberId, undefined, owner, "DELETE"), 200);
  deny("Manager cannot assign ownership through the trusted procedure", "BILLING",
    `CALL billing012_membership(${tenant},${manager.userId},${manager.userId},'ROLE','OWNER',NULL)`, /ERROR 1644\b/);
  check("Owner appoints a second owner", await request("/employees/" + manager.memberId + "/role",
    { role: "OWNER" }, owner, "PATCH"), 200);
  check("New owner can complete the ownership transfer", await request("/employees/" + ownerMember + "/role",
    { role: "MANAGER" }, managerHeaders, "PATCH"), 200);
  assert.equal(sql(`SELECT user_id FROM restaurant_members WHERE restaurant_id=${tenant} AND role='OWNER' AND status='ACTIVE'`),
    String(manager.userId));
  check("Owner role can be restored by the current owner", await request("/employees/" + ownerMember + "/role",
    { role: "OWNER" }, managerHeaders, "PATCH"), 200);
  const adminEmail = tag + "-platform@example.test";
  const admin = Number(sql(`INSERT INTO users(name,email,password_hash,status) VALUES
    ('Billing QA Platform','${adminEmail}','fixture-no-login','ACTIVE');
    SET @admin=LAST_INSERT_ID(); INSERT INTO platform_roles(user_id,role) VALUES (@admin,'SUPER_ADMIN'); SELECT @admin;`));
  const platform = auth(admin, adminEmail, tenant);
  check("Platform administrator suspends a restaurant", await request("/admin/restaurants/" + other + "/status",
    { status: "SUSPENDED" }, platform, "PATCH"), 200);
  check("Platform administrator reactivates a restaurant", await request("/admin/restaurants/" + other + "/status",
    { status: "ACTIVE" }, platform, "PATCH"), 200);
}

async function evidence({ tenant, user, other, otherUser, orders }) {
  const headers = auth(user, tag + "@example.test", tenant);
  const createOnline = async orderId => check("Start isolated ONLINE attempt", await request("/payments/create",
    { orderId, method: "ONLINE" }, headers), 201).payment;
  const payment = await createOnline(orders[0]);
  const receipt = { eventId: tag + "-capture", eventType: "payment.captured", provider: "RAZORPAY",
    providerAccountId: account, providerOrderId: payment.providerOrderId, providerPaymentId: tag + "-provider-ref",
    amount: payment.amount, currency: payment.currency };
  const delivery = event => {
    const { raw, signature } = signed(event);
    return request("/payments/webhook", raw, { "X-Payment-Signature": signature });
  };
  check("Authenticated capture", await delivery(receipt), 200);
  check("Identical capture replay", await delivery(receipt), 200);
  const formatted = JSON.stringify(receipt, null, 2);
  const formattedSignature = createHmac("sha256", process.env.BILLING_QA_WEBHOOK_SECRET).update(formatted).digest("hex");
  check("Changed authenticated bytes with identical fields", await request("/payments/webhook", formatted,
    { "X-Payment-Signature": formattedSignature }), 409);
  check("Changed event classification", await delivery({ ...receipt, eventType: "refund.processed" }), 409);
  check("Changed event payload", await delivery({ ...receipt, currency: "USD" }), 409);
  const captureId = sql(`SELECT event_id FROM payment_events WHERE provider_event_id='${receipt.eventId}'`);
  assert.throws(() => sql(`UPDATE payment_events SET event_type='refund.processed',billing_revision=billing_revision+1
    WHERE event_id=${captureId}`), error => /ERROR 1644\b/.test(String(error.stderr)));
  console.log("Payment-event immutability trigger rejects classification changes even with table write privileges");
  ++checks;
  deny("Trusted login cannot change recorded classification", "BILLING",
    `UPDATE payment_events SET event_type='refund.processed',billing_revision=billing_revision+1 WHERE event_id=${captureId}`);
  deny("Retired mutable procedure is inaccessible to the trusted login", "BILLING",
    "CALL billing010_event_state(" + captureId + ",'refund.processed','APPLIED','')");
  deny("Trusted login cannot supply an independent type or digest", "BILLING",
    `CALL billing010_receive(${tenant},${payment.paymentId},'${receipt.eventId}','refund.processed',
      '${JSON.stringify(receipt)}','RAZORPAY','${account}','${simpleHash(JSON.stringify(receipt))}')`);
  deny("Trusted login cannot pin an independently supplied digest", "BILLING",
    `CALL billing012_event_state(${captureId},'',REPEAT('0',64),JSON_OBJECT())`);
  deny("The current receipt procedure has no classification argument", "BILLING",
    `CALL billing013_receive(${tenant},${payment.paymentId},'${JSON.stringify(receipt)}','refund.processed')`, /ERROR 1318\b/);
  deny("Processing state cannot take an event classification", "BILLING",
    `CALL billing013_event_state(${captureId},'refund.processed')`, /ERROR 1644\b/);
  assert.equal(sql(`SELECT payload_sha256 FROM payment_events WHERE event_id=${captureId}`), simpleHash(signed(receipt).raw));
  ++checks;
  deny("Capture evidence cannot authorize refund", "BILLING",
    `CALL billing010_finance(${tenant},${orders[0]},${payment.paymentId},${payment.invoiceId},'${receipt.providerPaymentId}',
      'REFUND',0,${captureId},0,'','')`, /ERROR 1644\b/);
  assert.equal(sql(`SELECT status FROM payments WHERE payment_id=${payment.paymentId}`), "SUCCEEDED");
  const refund = { ...receipt, eventId: tag + "-refund", eventType: "refund.processed" };
  check("Authenticated refund", await delivery(refund), 200);
  const refundId = sql(`SELECT event_id FROM payment_events WHERE provider_event_id='${refund.eventId}'`);
  const item = sql(`SELECT reconciliation_id FROM payment_reconciliations WHERE capture_event_id=${captureId}`);
  deny("Refund evidence cannot authorize capture in reconciliation", "BILLING",
    `CALL billing010_reconcile(${tenant},${orders[0]},${payment.paymentId},'RAZORPAY','${account}','${receipt.providerPaymentId}',
      ${item},${refundId},0,'RESOLVED','','')`, /ERROR 1644\b/);
  assert.equal(sql(`SELECT GROUP_CONCAT(proof_kind ORDER BY event_id) FROM billing010_proofs WHERE event_id IN
    (${captureId},${refundId})`), "CAPTURE,REFUND");
  const next = await createOnline(orders[1]);
  const sameId = { ...receipt, eventId: tag + "-race", providerOrderId: next.providerOrderId,
    providerPaymentId: tag + "-race-ref" };
  const outcomes = await Promise.all([delivery(sameId), delivery({ ...sameId, eventType: "refund.processed" })]);
  assert.deepEqual(outcomes.map(entry => entry.status).sort(), [200, 409]);
  assert.equal(sql(`SELECT COUNT(*) FROM payment_events WHERE provider_event_id='${sameId.eventId}'`), "1");
  assert.equal(sql(`SELECT COUNT(*) FROM payment_events WHERE provider_event_id='${sameId.eventId}'
    AND BINARY event_type=BINARY JSON_UNQUOTE(JSON_EXTRACT(payload_json,'$.eventType'))`), "1");
  const winningType = sql(`SELECT event_type FROM payment_events WHERE provider_event_id='${sameId.eventId}'`);
  assert.equal(sql(`SELECT status FROM payments WHERE payment_id=${next.paymentId}`),
    winningType === "payment.captured" ? "SUCCEEDED" : "PENDING");
  assert.equal(sql(`SELECT COUNT(*) FROM payment_events WHERE payment_id=${next.paymentId}
    AND event_type IN ('payment.refunded','refund.processed') AND processing_status IN ('APPLIED','RESOLVED')`), "0");
  assert.equal(sql(`SELECT COUNT(*) FROM payment_reconciliations WHERE payment_id=${next.paymentId} AND status='RESOLVED'`), "0");
  ++checks;
  console.log("Concurrent conflicting authenticated classifications => 200 and 409, one immutable receipt");
  const signedReceipt = signed(receipt);
  check("Cross-tenant capture replay", await request("/payments/verify",
    { paymentId: payment.paymentId, providerEvent: signedReceipt.raw, signature: signedReceipt.signature },
    auth(otherUser, tag + "-other@example.test", other)), 404);
  check("Wrong provider account", await delivery({ ...receipt, providerAccountId: "qa-wrong-account" }), 401);

  const pending = await createOnline(orders[2]);
  const early = { ...refund, eventId: tag + "-early", providerOrderId: pending.providerOrderId,
    providerPaymentId: tag + "-early-ref" };
  check("Authenticated refund can await capture", await delivery(early), 200);
  const earlyId = sql(`SELECT event_id FROM payment_events WHERE provider_event_id='${early.eventId}'`);
  deny("Refund evidence cannot settle an otherwise payable order", "BILLING",
    `CALL billing010_finance(${tenant},${orders[2]},${pending.paymentId},${pending.invoiceId},'${early.providerPaymentId}',
      'CAPTURE',${earlyId},0,0,'','')`, /ERROR 1644\b/);
  assert.equal(sql(`SELECT status FROM payments WHERE payment_id=${pending.paymentId}`), "PENDING");
  assert.equal(sql(`SELECT status FROM payment_reconciliations WHERE refund_event_id=${earlyId}`), "PENDING");
}

async function main() {
  const fixture = createFixture(3);
  await identity(fixture);
  await evidence(fixture);
  console.log(checks + " grouped identity and evidence assertions passed. Fixture retained.");
}

main().catch(error => { console.error(error.message); process.exitCode = 1; });
