"""Run in the Linux backend image against a disposable migrated schema and Mailpit."""

from concurrent.futures import ThreadPoolExecutor
import errno
import json
import os
import pty
import re
import secrets
import select
import subprocess
import threading
import time
import urllib.error
import urllib.request


APP = os.environ["FIRST_ADMIN_QA_APP_URL"]
MAIL = os.environ["FIRST_ADMIN_QA_MAIL_URL"]
CLI = "/app/restaurant-bootstrap-admin"
DB_PASSWORD = os.environ["FIRST_ADMIN_QA_DB_PASSWORD"]


def request(origin, path, body=None, token=None):
    headers = {"Content-Type": "application/json"}
    if token:
        headers["Authorization"] = "Bearer " + token
    encoded = None if body is None else json.dumps(body).encode()
    req = urllib.request.Request(origin + path, data=encoded, headers=headers)
    try:
        response = urllib.request.urlopen(req, timeout=8)
    except urllib.error.HTTPError as error:
        response = error
    with response:
        return response.status, response.read()


def api(path, body=None, token=None):
    status, payload = request(APP, "/api/v1" + path, body, token)
    return status, json.loads(payload)


def cli(email, password, *, barrier=None, weak=False, database_user=None, database_password=DB_PASSWORD):
    master, terminal = pty.openpty()
    env = dict(os.environ)
    env.pop("FIRST_ADMIN_QA_DB_PASSWORD")
    env.pop("FIRST_ADMIN_QA_OTHER_PASSWORD", None)
    if database_user:
        env["DB_BOOTSTRAP_USER"] = database_user
    child = subprocess.Popen([CLI, "--email", email], stdin=terminal, stdout=terminal,
                             stderr=terminal, env=env)
    os.close(terminal)
    output = bytearray()

    def read_output(timeout):
        if not select.select([master], [], [], timeout)[0]:
            return True
        try:
            data = os.read(master, 8192)
        except OSError as error:
            if error.errno != errno.EIO:
                raise
            return False
        output.extend(data)
        return bool(data)

    def wait_for_prompt(label):
        deadline = time.monotonic() + 8
        while label not in output:
            if time.monotonic() >= deadline or not read_output(0.2):
                raise AssertionError("Expected hidden password prompt")

    try:
        if password is not None:
            wait_for_prompt(b"Initial Super Admin password: ")
            os.write(master, password.encode() + b"\n")
            if not weak:
                wait_for_prompt(b"Confirm Super Admin password: ")
                os.write(master, password.encode() + b"\n")
                wait_for_prompt(b"Provisioning database password: ")
                if barrier:
                    barrier.wait(timeout=10)
                os.write(master, database_password.encode() + b"\n")
        deadline = time.monotonic() + 25
        while read_output(0.2):
            if time.monotonic() >= deadline:
                raise AssertionError("Bootstrap CLI exceeded its timeout")
        status = child.wait(timeout=5)
        if (password and password.encode() in output) or database_password.encode() in output or b"$argon2id$" in output:
            raise AssertionError("CLI output exposed secret material")
        return status, output.decode()
    finally:
        if child.poll() is None:
            child.kill()
            child.wait()
        os.close(master)


def verified_owner():
    tag = secrets.token_hex(7)
    email = f"first-admin-owner-{tag}@example.test"
    password = secrets.token_hex(18) + "A1!"
    owner = {"email": email, "password": password, "name": "Bootstrap QA Owner",
             "restaurantName": f"Bootstrap QA {tag}"}
    assert api("/auth/register", owner)[0] == 201
    for _ in range(20):
        status, feed = request(MAIL, "/api/v1/messages")
        assert status == 200
        messages = [entry for entry in json.loads(feed)["messages"]
                    if any(address["Address"] == email for address in entry["To"])]
        if messages:
            break
        time.sleep(0.25)
    assert len(messages) == 1, "Expected one local owner verification email"
    status, content = request(MAIL, f"/view/{messages[0]['ID']}.txt")
    assert status == 200
    matched = re.search(rb"#verify-token=([a-f0-9]{64})", content)
    assert matched, "Owner verification email had no usable link"
    assert api("/auth/verify-email", {"token": matched[1].decode()})[0] == 200
    return email, password


def login(email, password):
    return api("/auth/login", {"email": email, "password": password})


def main():
    status, output = cli("invalid-email", None)
    assert status == 2 and "Invalid email" in output
    assert "Initial Super Admin password" not in output
    status, output = cli("weak@example.test", "short1", weak=True)
    assert status == 2 and "Use a unique password" in output
    assert "Provisioning database password" not in output
    print("Invalid email and weak password rejected without reaching the database.")

    other_user = os.getenv("FIRST_ADMIN_QA_OTHER_USER")
    if other_user:
        status, output = cli("wrong-database-login@example.test", secrets.token_hex(22) + "A1!",
                             database_user=other_user, database_password=os.environ["FIRST_ADMIN_QA_OTHER_PASSWORD"])
        assert status == 1 and "requires the dedicated EXECUTE-only provisioning login" in output
        print("CLI rejected a valid database login with the wrong grants.")

    owner_email, owner_password = verified_owner()
    admin_password = secrets.token_hex(22) + "A1!"
    status, output = cli(owner_email, admin_password)
    assert status == 3 and "already belongs to an account" in output
    assert login(owner_email, admin_password)[0] == 401
    status, owner = login(owner_email, owner_password)
    assert status == 200 and owner["memberships"], "Owner credentials and membership must be preserved"
    assert api("/admin/overview", token=owner["accessToken"])[0] == 403
    assert api("/platform/metrics", token=owner["accessToken"])[0] == 403
    print("Existing owner cannot be overwritten or promoted and receives HTTP 403 on platform APIs.")

    candidates = [f"first-admin-{secrets.token_hex(7)}@example.test" for _ in range(2)]
    barrier = threading.Barrier(2)
    with ThreadPoolExecutor(max_workers=2) as pool:
        results = list(pool.map(lambda email: cli(email, admin_password, barrier=barrier), candidates))
    assert sorted(status for status, _ in results) == [0, 3], "Expected one creator and one refusal"
    winner = candidates[0 if results[0][0] == 0 else 1]
    loser = candidates[1 if results[0][0] == 0 else 0]
    assert login(loser, admin_password)[0] == 401
    status, admin = login(winner, admin_password)
    assert status == 200 and admin["user"]["status"] == "ACTIVE"
    assert admin["memberships"] == [], "Platform administrator must have no restaurant memberships"
    assert api("/admin/overview", token=admin["accessToken"])[0] == 200
    assert api("/platform/metrics", token=admin["accessToken"])[0] == 200
    print("Concurrent bootstrap created one administrator, with no tenant membership and HTTP 200 on platform APIs.")

    next_email = f"second-admin-{secrets.token_hex(7)}@example.test"
    status, output = cli(next_email, admin_password)
    assert status == 3 and "already exists or bootstrap was completed" in output
    assert login(next_email, admin_password)[0] == 401
    print("Second bootstrap refused. No password or Argon2id hash appeared in the CLI transcript.")


if __name__ == "__main__":
    main()
