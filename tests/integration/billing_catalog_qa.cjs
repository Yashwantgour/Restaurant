// Creates independent empty schemas in the isolated QA container. Existing schemas are left intact.
const assert = require("node:assert/strict");
const { execFileSync, spawnSync } = require("node:child_process");
const { createHmac, randomBytes } = require("node:crypto");
const { readdirSync, readFileSync } = require("node:fs");
const { resolve } = require("node:path");

const database = "restaurant-route-qa-db";
const image = process.env.BILLING_QA_IMAGE || "restaurant-billing-607-qa:verified";
const migrator = process.env.DB_MIGRATION_USER;
const migratorPassword = process.env.DB_MIGRATION_PASSWORD;
const adminPassword = process.env.BILLING_QA_ADMIN_PASSWORD;
const key = process.env.BILLING_CATALOG_KEY;
const migrationDir = resolve(__dirname, "../../migrations");
const migrations = readdirSync(migrationDir).filter(name => name.endsWith(".sql")).sort();
const grantPolicy = readFileSync(resolve(__dirname, "../../docker/billing-grants.conf"), "utf8");
const catalogQuery = readFileSync(resolve(__dirname, "../../docker/billing-catalog.sql"), "utf8");
const network = Object.keys(JSON.parse(docker(["inspect", "--format", "{{json .NetworkSettings.Networks}}", database])))
  .find(name => name !== "bridge");

function docker(args, options = {}) {
  return execFileSync("docker", args, { encoding: "utf8", stdio: ["pipe", "pipe", "pipe"], ...options }).trim();
}

function query(user, password, sql, schema) {
  return docker(["exec", "-i", "-e", "MYSQL_PWD", database, "mysql", "--protocol=TCP", "-h127.0.0.1", "-u", user,
    "-BN", ...(schema ? [schema] : [])], { input: sql + "\n", env: { ...process.env, MYSQL_PWD: password } });
}

const root = (sql, schema) => query("root", adminPassword, sql, schema);
const install = (sql, schema) => query(migrator, migratorPassword, sql, schema);
const pause = ms => new Promise(resolve => setTimeout(resolve, ms));

function definition(sql, name, modify) {
  const pattern = new RegExp("^CREATE (?:PROCEDURE|TRIGGER) IF NOT EXISTS " + name + "\\([\\s\\S]*?^END\\$\\$|"
    + "^CREATE TRIGGER IF NOT EXISTS " + name + " [\\s\\S]*?^END\\$\\$", "m");
  const original = sql.match(pattern)?.[0];
  assert.ok(original, "Fixture SQL misses " + name);
  return sql.replace(original, () => modify(original));
}

function variant(name, sql) {
  switch (name) {
  case "no_ready":
  case "definer":
    return definition(sql, "billing011_verify", () => "");
  case "no_settle":
    return definition(sql, "billing010_finance", () => "");
  case "false_ready":
    return definition(sql, "billing011_verify", original => original.slice(0, original.indexOf("BEGIN")) +
      "BEGIN\n    SET compatible=1;\nEND$$");
  case "security":
    return definition(sql, "billing011_verify", original => original.replace("SQL SECURITY DEFINER", "SQL SECURITY INVOKER"));
  case "settle":
    return definition(sql, "billing010_finance", original => original.replace("BEGIN\n", "BEGIN\n    SET @qa_catalog_drift=1;\n"));
  case "trigger":
    return definition(sql, "billing012_event_immutable", original => original.replace("classification is immutable", "different trigger"));
  case "constraint":
    assert.match(sql, /ADD CONSTRAINT fk_payment_exact_invoice/);
    return sql.replace(/,\n\s*ADD CONSTRAINT fk_payment_exact_invoice[^\n]*\n\s*REFERENCES invoices \(restaurant_id, order_id, invoice_id\)/, "");
  case "version":
    return sql.replace("VALUES ('013',", "VALUES ('099',");
  default:
    throw new Error("Unknown fixture variant");
  }
}

function buildSchema(name, version) {
  const schema = "billing_607_" + name + "_" + randomBytes(3).toString("hex");
  root(`CREATE DATABASE ${schema} CHARACTER SET utf8mb4 COLLATE utf8mb4_unicode_ci;
    GRANT SELECT, INSERT, UPDATE, CREATE, DROP, ALTER, INDEX, REFERENCES, TRIGGER, CREATE VIEW,
      SHOW VIEW, CREATE ROUTINE, EXECUTE ON \`${schema}\`.* TO '${migrator}'@'%';`);
  for (const migration of migrations) {
    const text = readFileSync(resolve(migrationDir, migration), "utf8").replaceAll("\r", "");
    if (name === "resume" && migration.startsWith("012_")) {
      install(text.slice(0, text.indexOf("CREATE TRIGGER IF NOT EXISTS billing012_event_immutable")), schema);
      assert.equal(root("SELECT COUNT(*) FROM schema_migrations WHERE version='012'", schema), "0");
      assert.equal(root("SELECT COUNT(*) FROM information_schema.triggers WHERE trigger_schema=DATABASE() AND trigger_name='billing012_provider_insert'", schema), "1");
      install(text, schema);
    }
    if (name === "resume" && migration.startsWith("013_")) {
      install(text.slice(0, text.indexOf("CREATE PROCEDURE IF NOT EXISTS billing013_event_state")), schema);
      assert.equal(root("SELECT COUNT(*) FROM schema_migrations WHERE version='013'", schema), "0");
      assert.equal(install("SELECT COUNT(*) FROM information_schema.routines WHERE routine_schema=DATABASE() AND routine_name='billing013_receive'", schema), "1");
      install(text, schema);
    }
    install(migration.startsWith(version + "_") ? variant(name, text) : text, schema);
    if (name === "definer" && migration.startsWith("011_")) {
      definition(text, "billing011_verify", original => {
        root("DELIMITER $$\n" + original + "\nDELIMITER ;", schema);
        return original;
      });
    }
  }
  return schema;
}

function restrictedAccounts(schema, drift) {
  const id = randomBytes(5).toString("hex");
  const runtime = { name: "billing_qa_r_" + id, password: randomBytes(24).toString("hex") };
  const billing = { name: "billing_qa_b_" + id, password: randomBytes(24).toString("hex") };
  const accounts = { runtime, billing };
  const statements = Object.values(accounts).map(account =>
    `CREATE USER '${account.name}'@'%' IDENTIFIED BY '${account.password}';`);
  for (const row of grantPolicy.split(/\r?\n/)) {
    const [principal, privileges, resource] = row.split("|");
    if (!Object.hasOwn(accounts, principal)) continue;
    const scope = resource === "*" ? `\`${schema}\`.*` : resource.startsWith("PROCEDURE ")
      ? `PROCEDURE \`${schema}\`.\`${resource.slice(10)}\`` : `\`${schema}\`.\`${resource}\``;
    statements.push(`GRANT ${privileges} ON ${scope} TO '${accounts[principal].name}'@'%';`);
  }
  if (drift) statements.push(`GRANT UPDATE ON \`${schema}\`.\`restaurant_members\` TO '${runtime.name}'@'%';`);
  root(statements.join("\n"));
  return accounts;
}

async function inspectBackend(schema, catalog, name, expected) {
  const container = catalog + "-api";
  const { runtime, billing } = restrictedAccounts(schema, name === "grants");
  const vars = { APP_ENV: "production", DB_HOST: database, DB_NAME: schema, DB_MIGRATION_USER: migrator,
    DB_RUNTIME_USER: runtime.name, DB_RUNTIME_PASSWORD: runtime.password,
    DB_BILLING_USER: billing.name, DB_BILLING_PASSWORD: billing.password, DB_POOL_SIZE: "2",
    JWT_ACCESS_SECRET: randomBytes(32).toString("hex"), JWT_REFRESH_SECRET: randomBytes(32).toString("hex"),
    BILLING_CATALOG_URL: `http://${catalog}:8081`, BILLING_CATALOG_KEY: key };
  if (name === "false_ready") {
    assert.equal(install("CALL billing011_verify('',JSON_OBJECT(),@ready); SELECT @ready;", schema), "1");
  }
  try {
    docker(["run", "-d", "--name", container, "--network", network, "--no-healthcheck",
      ...Object.keys(vars).flatMap(variable => ["--env", variable]), image], { env: { ...process.env, ...vars } });
    const http = path => docker(["exec", container, "curl", "-sS", "-w", "%{http_code}", "-o", "/dev/null",
      "http://127.0.0.1:8080/api/v1/" + path]);
    const rejected = () => {
      const logs = spawnSync("docker", ["logs", container], { encoding: "utf8" });
      return logs.status === 0 && /Billing database readiness rejected/.test(logs.stderr);
    };
    let live;
    let health;
    for (let attempt = 0; attempt < 40; ++attempt) {
      try {
        live = http("live");
        health = http("health");
        if (expected === 204 && health === "200") break;
        if (expected !== 204) {
          assert.equal(health, "503", name);
          if (rejected()) break;
        }
      } catch (error) {
        if (error.code !== undefined) throw error;
      }
      await pause(300);
    }
    assert.equal(live, "200", name);
    assert.equal(health, expected === 204 ? "200" : "503", name);
    if (expected !== 204) {
      assert.ok(rejected(), name + " never completed its readiness check");
      assert.equal(http("payments"), "503", name);
    }
    console.log(name + " => backend readiness HTTP " + health + ", liveness HTTP " + live);
  } finally {
    try { docker(["stop", container]); } catch { /* container may not have started */ }
  }
}

async function inspect(name, schema, expected) {
  const container = schema.replaceAll("_", "-");
  const vars = { DB_MIGRATION_USER: migrator, DB_MIGRATION_PASSWORD: migratorPassword, BILLING_CATALOG_KEY: key,
    DB_NAME: schema, DB_HOST: database };
  try {
    docker(["run", "-d", "--name", container, "--network", network, "--no-healthcheck",
      ...Object.keys(vars).flatMap(variable => ["--env", variable]), image, "/app/restaurant_saas", "--catalog-verifier"],
    { env: { ...process.env, ...vars } });
    const nonce = randomBytes(32).toString("hex");
    const proof = createHmac("sha256", key).update("billing-catalog/request/" + nonce).digest("hex");
    let status;
    for (let attempt = 0; attempt < 12; ++attempt) {
      try {
        status = docker(["exec", container, "curl", "-sS", "-w", "%{http_code}", "-o", "/dev/null", "-X", "POST",
          "-H", "X-Billing-Catalog-Challenge: " + nonce, "-H", "X-Billing-Catalog-Proof: " + proof,
          "http://127.0.0.1:8081/internal/billing-catalog"]);
        break;
      } catch { await pause(450); }
    }
    assert.equal(status, String(expected), name);
    console.log(name + " => verifier HTTP " + status);
    if (["resume", "false_ready", "grants"].includes(name)) {
      await inspectBackend(schema, container, name, name === "grants" ? 503 : expected);
    }
  } finally {
    try { docker(["stop", container]); } catch { /* container may not have started */ }
  }
}

async function main() {
  assert.ok(network && adminPassword && migratorPassword && key);
  assert.match(migrator, /^billing_qa_/);
  const prior = root("SELECT @@global.log_bin_trust_function_creators");
  root("SET GLOBAL log_bin_trust_function_creators=1");
  try {
    if (process.argv.includes("--generate-manifest")) {
      const schema = buildSchema("manifest", null);
      const entries = install(catalogQuery + ";", schema).split(/\r?\n/).map(row => {
        const [object, hash] = row.split("\t");
        assert.match(hash, /^[a-f0-9]{64}$/);
        return `${object}\t${hash}`;
      });
      process.stdout.write(entries.join("\n") + "\n");
      return;
    }
    for (const [name, version, status] of [
      ["resume", null, 204], ["no_ready", "011", 503], ["false_ready", "011", 503], ["definer", "011", 503],
      ["security", "011", 503], ["no_settle", "010", 503], ["settle", "010", 503],
      ["trigger", "012", 503], ["constraint", "009", 503],
      ["version", "013", 503], ["grants", null, 204]
    ]) {
      await inspect(name, buildSchema(name, version), status);
    }
  } finally {
    root("SET GLOBAL log_bin_trust_function_creators=" + prior);
  }
}

main().catch(error => { console.error(error.code === undefined ? error.message : String(error.stderr || "").split("\n")[0]); process.exitCode = 1; });
