// Run against a disposable development Compose project and Mailpit inbox.
const assert = require("node:assert/strict");
const { randomBytes } = require("node:crypto");
const { setTimeout: delay } = require("node:timers/promises");

const app = new URL(process.env.MAILPIT_QA_APP_URL || "http://localhost:8080");
const mailpit = new URL(process.env.MAILPIT_QA_INBOX_URL || "http://localhost:8025");
for (const url of [app, mailpit]) {
  assert.ok(["localhost", "127.0.0.1"].includes(url.hostname), "Use only a local QA stack");
}

function owner() {
  const id = randomBytes(6).toString("hex");
  return {
    name: "Mailpit QA Owner",
    email: `mailpit-${id}@example.test`,
    password: randomBytes(20).toString("hex") + "Aa1!",
    restaurantName: `Mailpit QA ${id}`,
  };
}

async function post(path, body) {
  const response = await fetch(new URL(`/api/v1/auth/${path}`, app), {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify(body),
    signal: AbortSignal.timeout(12000),
  });
  return { status: response.status, body: await response.json() };
}

async function messagesTo(email) {
  const response = await fetch(new URL("/api/v1/messages", mailpit));
  assert.equal(response.status, 200);
  const inbox = await response.json();
  return inbox.messages.filter(message => message.To.some(address => address.Address === email));
}

async function readMessage(message) {
  const response = await fetch(new URL(`/view/${message.ID}.txt`, mailpit));
  assert.equal(response.status, 200);
  return response.text();
}

function verificationLink(text) {
  const link = text.split(/\r?\n/).find(line => line.startsWith(app.origin + "/#verify-token="));
  assert.ok(link, "Expected a verification link for the configured app origin");
  const url = new URL(link);
  assert.equal(url.pathname, "/");
  assert.equal(url.search, "");
  const token = new URLSearchParams(url.hash.slice(1)).get("verify-token");
  assert.ok(/^[a-f0-9]{64}$/.test(token), "Expected a verification token in the URL fragment");
  return token;
}

async function verifyMailboxOwner(credentials) {
  const pending = await post("login", credentials);
  assert.equal(pending.status, 403);
  assert.equal(pending.body.error.code, "EMAIL_NOT_VERIFIED");
  const messages = await messagesTo(credentials.email);
  assert.equal(messages.length, 1);
  assert.equal(messages[0].Subject, "Verify your Restaurant SaaS email");
  const token = verificationLink(await readMessage(messages[0]));
  assert.equal((await post("verify-email", { token })).status, 200);
  assert.equal((await post("verify-email", { token })).status, 400);
  const login = await post("login", credentials);
  assert.equal(login.status, 200);
  assert.equal(login.body.user.status, "ACTIVE");
  assert.ok(login.body.accessToken, "Expected login to issue an access token");
  assert.equal((await post("resend-verification", { email: credentials.email })).status, 202);
  assert.equal((await messagesTo(credentials.email)).length, 1);
}

async function healthy() {
  const credentials = owner();
  const registered = await post("register", credentials);
  assert.equal(registered.status, 201);
  assert.equal(registered.body.user.status, "PENDING_VERIFICATION");
  assert.ok(!/(?:verify-token=|"(?:token|verificationToken)"\s*:)/.test(JSON.stringify(registered.body)),
    "Registration response must not expose the verification token");
  const cooldown = await post("resend-verification", { email: credentials.email });
  const missing = await post("resend-verification", { email: owner().email });
  assert.equal(cooldown.status, 202);
  assert.deepEqual(cooldown, missing);
  await verifyMailboxOwner(credentials);
  console.log("Registration, real SMTP delivery, cooldown, single-use verification and verified login passed.");
}

async function outage(credentials) {
  const registered = await post("register", credentials);
  assert.equal(registered.status, 201);
  assert.match(registered.body.message, /Email delivery failed/);
  assert.equal(registered.body.user.status, "PENDING_VERIFICATION");
  assert.equal((await post("login", credentials)).status, 403);
  assert.equal((await post("resend-verification", { email: credentials.email })).status, 202);
  console.log("SMTP outage preserved the pending account and the resend endpoint returned a neutral response.");
}

async function recovery(credentials) {
  assert.equal((await messagesTo(credentials.email)).length, 0);
  const deadline = Date.now() + 75000;
  while (Date.now() < deadline) {
    const retries = await Promise.all(Array.from({ length: 4 }, () =>
      post("resend-verification", { email: credentials.email })));
    assert.ok(retries.every(retry => retry.status === 202));
    if ((await messagesTo(credentials.email)).length > 0) break;
    await delay(5000);
  }
  await verifyMailboxOwner(credentials);
  console.log("SMTP recovered. Concurrent resend delivered one email and the owner verified and logged in.");
}

const mode = process.argv[2];
Promise.resolve().then(() => {
  if (!mode) return healthy();
  const email = process.env.MAILPIT_QA_OUTAGE_EMAIL;
  const password = process.env.MAILPIT_QA_OUTAGE_PASSWORD;
  assert.ok(email?.endsWith("@example.test") && password?.length >= 12, "Use synthetic outage credentials");
  const credentials = { email, password, name: "Mailpit Outage Owner", restaurantName: email.split("@")[0] };
  if (mode === "outage") return outage(credentials);
  assert.equal(mode, "recovery");
  return recovery(credentials);
}).catch(error => {
  console.error(error.message);
  process.exitCode = 1;
});
