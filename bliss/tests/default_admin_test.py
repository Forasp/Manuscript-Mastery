#!/usr/bin/env python3
"""The documented default admin (python tests/default_admin_test.py).

the design ruling, 2026-12-08 (docs/auth-model.md section 8, reversed): a fresh user store gets
an `admin` account with the documented default password "password", not flagged must-change;
--reset-admin [USER] puts an account back to it, or with --password to a given one; the
server notes (never blocks) while an admin still has it. Runs against a temporary store:
the box's own server/users.json is never read or written.
"""
import os
import subprocess
import sys
import tempfile

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
sys.path.insert(0, os.path.join(ROOT, "server"))
import users  # noqa: E402


def fail(msg):
    print("FAIL: " + msg)
    sys.exit(1)


def ok(msg):
    print("  ok - " + msg)


def main():
    tmp = tempfile.mkdtemp(prefix="bliss_default_admin_")
    users.STORE = os.path.join(tmp, "users.json")

    # 1. a fresh store: admin / password, an admin, not must-change, usable at once
    if users.user_count():
        fail("the temporary store is not empty")
    name, password = users.bootstrap_admin()
    if (name, password) != ("admin", "password"):
        fail("bootstrap made %r / %r, want admin / password" % (name, "<other>" if password != "password" else password))
    rec = users.authenticate("admin", "password")
    if not rec or rec.get("role") != "admin":
        fail("admin / password does not log in as an admin: %r" % (rec and rec.get("role")))
    if rec.get("must_change") or rec.get("must_change_password"):
        fail("the default admin is flagged must-change (bots could not use it)")
    if users.authenticate("admin", "not-the-password"):
        fail("a wrong password logged in")
    ok("a fresh store: admin / password logs in as admin, not flagged must-change; a wrong one does not")

    # 2. the startup note's reader
    if users.admins_on_default_password() != ["admin"]:
        fail("admins_on_default_password: %r, want ['admin']" % users.admins_on_default_password())
    users.create_user("plain", "password", role="user")
    if users.admins_on_default_password() != ["admin"]:
        fail("a plain user on 'password' was listed as an admin on the default")
    users.set_password("admin", "a-better-one-9")
    if users.admins_on_default_password():
        fail("a changed admin password is still reported as the default")
    ok("the startup note names an admin on the default password, and only that")

    # 3. --reset-admin: back to the default; --password: a given one; short ones refused
    users.reset_admin("admin")
    if not users.authenticate("admin", "password"):
        fail("--reset-admin did not put admin back to the default password")
    users.reset_admin("admin", "given-password-1")
    if not users.authenticate("admin", "given-password-1") or users.authenticate("admin", "password"):
        fail("--reset-admin --password did not set the given password")
    try:
        users.reset_admin("admin", "short")
        fail("--reset-admin --password accepted a 5-character password")
    except ValueError:
        pass
    users.reset_admin("ops")
    r = users.authenticate("ops", "password")
    if not r or r.get("role") != "admin":
        fail("--reset-admin ops did not create an admin 'ops' on the default password")
    ok("--reset-admin: default restored, --password sets a given one (8+ chars), a missing account is created as admin")

    # 4. the command line: --password alone is refused before the store is touched
    r = subprocess.run([sys.executable, os.path.join(ROOT, "server", "serve.py"), "--password", "x"],
                       cwd=ROOT, capture_output=True, text=True, timeout=60)
    if r.returncode != 2 or "--password goes with --reset-admin" not in r.stderr:
        fail("serve.py --password without --reset-admin: exit %d, %r" % (r.returncode, r.stderr[-200:]))
    ok("serve.py --password without --reset-admin is refused (exit 2)")
    print("PASS")


if __name__ == "__main__":
    main()
