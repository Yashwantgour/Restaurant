// Isolated Docker/MySQL only. Uses synthetic signed evidence and fresh schema fixtures.
const assert = require("node:assert/strict");
const { execFileSync } = require("node:child_process");
const { createHash, randomBytes } = require("node:crypto");
const { readFileSync, readdirSync } = require("node:fs");
const { join } = require("node:path");
const { account, bearer, createFixture, signed, sql, tag } = require("./billing_settlement_qa.cjs");

const migrationDir = join(__dirname, "../../migrations");
const files = readdirSync(migrationDir).filter(name => name.endsWith(".sql")).sort();
const source = name => readFileSync(join(migrationDir, name), "utf8").replaceAll("\r", "");

function query(user, password, input, schema = "restaurant_saas") {
  return execFileSync("docker", ["exec", "-i", "-e", "MYSQL_PWD", "restaurant-route-qa-db", "mysql",
    "--user=" + user, "-BN", schema], { input, encoding: "utf8", env: { ...process.env, MYSQL_PWD: password },
    stdio: ["pipe", "pipe", "pipe"] }).trim();
}

function deny(label, action, code) {
  let error;
  try { action(); } catch (failure) { error = failure; }
  assert.ok(error && code.test(String(error.stderr)), label + " was not denied as expected");
  console.log(label + " => denied");
}

async function permissions() {
  const { tenant, user, other, otherUser, orders: [onlineOrder, cashOrder] } = createFixture(2);
  const headers = (restaurant, member, email) => ({ Authorization: "Bearer " + bearer(member, email),
    "X-Restaurant-Id": String(restaurant), "Content-Type": "application/json" });
  const auth = headers(tenant, user, tag + "@example.test");
  const second = headers(other, otherUser, tag + "-other@example.test");
  const post = (path, data, requestHeaders = auth) => fetch("http://127.0.0.1:18080/api/v1" + path,
    { method: "POST", headers: requestHeaders, body: typeof data === "string" ? data : JSON.stringify(data) });
  const online = await post("/payments/create", { orderId: onlineOrder, method: "ONLINE" });
  assert.equal(online.status, 201);
  const { payment } = await online.json();
  const runtime = statement => query(process.env.DB_RUNTIME_USER, process.env.DB_RUNTIME_PASSWORD, statement);
  const worker = statement => query(process.env.DB_BILLING_USER, process.env.DB_BILLING_PASSWORD, statement);
  const migrator = statement => query(process.env.DB_MIGRATION_USER, process.env.DB_MIGRATION_PASSWORD, statement);
  const notAllowed = /ERROR (1044|1142|1143|1227|1370)\b/;
  const accounts = [runtime, worker, migrator].map(client => client("SELECT CURRENT_USER();"));
  assert.equal(new Set(accounts).size, 3);
  let total = 1;
  for (const [label, statement] of [
    ["Runtime table creation", "CREATE TABLE qa_forbidden_010 (id INT)"],
    ["Runtime table alteration", "ALTER TABLE billing010_schema_manifest ADD COLUMN qa_forbidden_010 INT"],
    ["Runtime routine creation", "CREATE PROCEDURE qa_forbidden_010() SELECT 1"],
    ["Runtime marker change", "UPDATE schema_migrations SET description='qa' WHERE version='010'"],
    ["Runtime manifest change", "UPDATE billing010_schema_manifest SET fingerprint=REPEAT('0',64) WHERE 1=0"],
    ["Runtime grant administration", `GRANT CREATE ON restaurant_saas.* TO '${process.env.DB_RUNTIME_USER}'@'%'`],
    ["Runtime direct ONLINE settlement", `INSERT INTO payments (restaurant_id,order_id,invoice_id,method,amount,status)
      VALUES (${tenant},${onlineOrder},${payment.invoiceId},'ONLINE',125.50,'SUCCEEDED')`],
    ["Runtime direct payment success", `UPDATE payments SET status='SUCCEEDED',billing_revision=billing_revision+1 WHERE payment_id=${payment.paymentId}`],
    ["Runtime direct refund", `UPDATE payments SET status='REFUNDED',billing_revision=billing_revision+1 WHERE payment_id=${payment.paymentId}`],
    ["Runtime fake event proof", `INSERT INTO payment_events (restaurant_id,payment_id,provider_event_id,event_type,processing_status)
      VALUES (${tenant},${payment.paymentId},'${tag}-forbidden','payment.captured','SETTLED')`],
    ["Runtime capture attestation routine", "CALL billing010_receive(0,0,'x','payment.captured',JSON_OBJECT(),'RAZORPAY','x',REPEAT('0',64))"],
    ["Runtime settlement routine", "CALL billing010_finance(0,0,0,0,'x','CAPTURE',0,0,0,'','')"],
    ["Runtime settlement claim insertion", `INSERT INTO billing_order_settlement_claims (restaurant_id,order_id,payment_id)
      VALUES(${tenant},${onlineOrder},${payment.paymentId})`],
    ["Runtime direct compensation completion", "UPDATE payment_reconciliations SET status='RESOLVED' WHERE 1=0"]
  ]) { deny(label, () => runtime(statement), notAllowed); ++total; }
  deny("Runtime trigger creation", () => runtime("CREATE TRIGGER qa_forbidden_010 BEFORE INSERT ON payment_events FOR EACH ROW SET @qa=1"),
    /ERROR (1044|1142|1227|1419)\b/);
  assert.doesNotMatch(runtime("SHOW GRANTS"), /\bTRIGGER\b/);
  ++total;
  deny("Billing login direct payment update", () => worker(`UPDATE payments SET status='SUCCEEDED' WHERE payment_id=${payment.paymentId}`), notAllowed);
  deny("Billing login direct attested event insertion", () => worker(`INSERT INTO payment_events (restaurant_id,payment_id,provider_event_id,event_type)
    VALUES (${tenant},${payment.paymentId},'${tag}-worker','payment.captured')`), notAllowed);
  deny("Billing routine without authenticated capture", () => worker(`CALL billing010_finance(${tenant},${onlineOrder},
    ${payment.paymentId},${payment.invoiceId},'${tag}-missing','CAPTURE',0,0,0,'','')`), /ERROR 1644\b/);
  total += 3;
  const event = { eventId: tag + "-evidence", eventType: "payment.captured", provider: "RAZORPAY",
    providerAccountId: account, providerOrderId: payment.providerOrderId, providerPaymentId: tag + "-capture",
    amount: payment.amount, currency: payment.currency };
  const { raw, signature } = signed(event);
  const unauthorized = await post("/payments/verify", { paymentId: payment.paymentId, providerEvent: raw, signature }, second);
  assert.equal(unauthorized.status, 404);
  const capture = await post("/payments/webhook", raw, { "Content-Type": "application/json", "X-Payment-Signature": signature });
  assert.equal(capture.status, 200);
  assert.equal((await capture.json()).payment.status, "SUCCEEDED");
  const cash = await post("/payments/create", { orderId: cashOrder, method: "CASH" });
  assert.equal(cash.status, 201);
  assert.equal((await cash.json()).payment.status, "SUCCEEDED");
  assert.equal(sql(`SELECT COUNT(*) FROM billing_order_settlement_claims WHERE restaurant_id=${tenant}`), "2");
  console.log(`Fixture ${tag} retained. ${total + 4} account, permission and authorized workflow checks passed.`);
}

function schemaTests() {
  const root = process.env.BILLING_QA_ADMIN_PASSWORD;
  const probeUser = "billing_probe_" + randomBytes(4).toString("hex");
  const probePassword = randomBytes(32).toString("hex");
  const bodies = {};
  for (const file of files.filter(name => /^(009|010|011)_/.test(name))) {
    const text = source(file);
    for (const match of text.matchAll(/CREATE (?:TRIGGER|PROCEDURE) IF NOT EXISTS (billing[0-9]+_[a-z0-9_]+)[ (]/g)) {
      const begin = text.indexOf("\nBEGIN\n", match.index) + 1;
      const end = text.indexOf("\nEND$$", begin) + 4;
      bodies[match[1]] = createHash("sha256").update(text.slice(begin, end)).digest("hex");
    }
  }
  const admin = (statement, schema) => query("root", root, statement, schema);
  admin(`CREATE USER '${probeUser}'@'%' IDENTIFIED BY '${probePassword}';`);
  const omit = name => new RegExp(`CREATE (?:TRIGGER|PROCEDURE) IF NOT EXISTS ${name}[\\s\\S]*?\\nEND\\$\\$`);
  const cases = [
    ["healthy", text => text],
    ["primary", (text, file) => file.startsWith("009_") ? text.replace("PRIMARY KEY (restaurant_id, order_id),", "PRIMARY KEY (restaurant_id, order_id, payment_id),") : text],
    ["fk", (text, file) => file.startsWith("009_") ? text.replace(/,\n        ADD CONSTRAINT fk_payment_exact_invoice[^;]+REFERENCES invoices \(restaurant_id, order_id, invoice_id\)/, "") : text],
    ["trigger_missing", text => text.replace(omit("billing009_claim_update"), "")],
    ["trigger_changed", text => text.replace(omit("billing009_claim_update"), match => match.replace("\nBEGIN\n", "\nBEGIN\n    DO 0;\n"))],
    ["procedure_missing", text => text.replace(omit("billing010_review"), "")],
    ["procedure_definer", text => text.replace("CREATE PROCEDURE IF NOT EXISTS billing010_review", `CREATE DEFINER = '${probeUser}'@'%' PROCEDURE IF NOT EXISTS billing010_review`)]
  ];
  for (const [label, transform] of cases) {
    const schema = `billing_010_${label}_${randomBytes(4).toString("hex")}`;
    admin(`CREATE DATABASE ${schema} CHARACTER SET utf8mb4 COLLATE utf8mb4_unicode_ci;`);
    for (const file of files) {
      const text = transform(source(file), file);
      if (label === "healthy" && file.startsWith("010_")) {
        const end = text.indexOf("\nEND$$") + 6;
        admin(text.slice(0, end) + "\nDELIMITER ;\n", schema);
        assert.equal(admin("SELECT COUNT(*) FROM schema_migrations WHERE version='010';", schema), "0");
        console.log("Migration interruption after first routine => marker absent");
      }
      admin(text, schema);
    }
    admin(`GRANT EXECUTE ON PROCEDURE ${schema}.billing011_verify TO '${probeUser}'@'%';`, schema);
    const call = () => query(probeUser, probePassword,
      "CALL billing011_verify('root@localhost','" + JSON.stringify(bodies) + "',@ok); SELECT @ok;", schema);
    if (label === "healthy") {
      assert.equal(call(), "1");
      admin(source(files.find(name => name.startsWith("010_"))), schema);
      admin(source(files.find(name => name.startsWith("011_"))), schema);
      assert.equal(call(), "1");
      console.log("Fresh and resumed migrations pass the pinned definition check");
    } else {
      deny(label, call, /ERROR 1644\b/);
    }
  }
  console.log("7 schema fixtures passed, including 6 negative definitions.");
}

Promise.resolve().then(process.argv.includes("--schema") ? schemaTests : permissions)
  .catch(error => { console.error(error.message); process.exitCode = 1; });
