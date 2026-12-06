# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""Event-service suite: the `net` verbs without needing a live broker.

Covers the offline-safe surface (status/subs/msg/outbox introspection, the
RAM-only subscription table and `/onmsg` hook, usage errors) on every run.
Live broker checks (connect, publish flush, inbound loopback) run only when
a broker answers; otherwise they are recorded as notes, never failures —
like s11's disconnected-Wi-Fi notes. Fixture: a LAN Mosquitto on 1883 with
anonymous access, pointed at via `net broker` before the run.
"""
import time

from p4test.asserts import Checklist

NAME = "netsvc"
TAGS = ["network", "slow"]

FILTER = "p4test/netsvc/%05d" % (int(time.time()) % 100000)


def run(dev, ctx):
    c = Checklist(NAME)

    # --- offline-safe introspection (no broker, no Wi-Fi needed) ---------
    # One queued batch: these seven probes are read-only and independent.
    offline = (
        ("status", "net status"),
        ("status_b", "net status /b"),
        ("subs", "net subs"),
        ("msg", "net msg"),
        ("bogus", "net bogus"),
        ("pub", "net pub"),
        ("sub_usage", "net sub"),
    )
    outs = dev.run_script([cmd for _l, cmd in offline], timeout=60,
                          labels=[label for label, _c in offline])

    out = outs["status"]
    c.expect("net state line", "net.state:", out)
    c.expect("net subs count", "net.subs:", out)
    c.expect("net outbox count", "net.outbox:", out)

    out = outs["status_b"]
    lines = [l for l in out.splitlines() if l.strip() != ""]
    c.check("status /b has three lines", len(lines) >= 3, out[-200:])

    c.expect("subs empty note", "no subscriptions", outs["subs"])
    c.expect("msg empty note", "no message yet", outs["msg"])
    c.expect("usage on unknown verb", "Usage: net", outs["bogus"])
    c.expect("usage on bare pub", "Usage: net", outs["pub"])
    c.expect("usage on bare sub", "Usage: net", outs["sub_usage"])

    # --- RAM-only table + hook round-trip (no broker needed) -------------
    # Ordered stateful batch: the worker is serial, so the assertions below see
    # the same sequence as separate runs.
    table = (
        ("sub_add", "net sub %s" % FILTER),
        ("subs_after_add", "net subs /b"),
        ("sub_del", "net unsub %s" % FILTER),
        ("subs_after_del", "net subs /b"),
        ("hook_set", "net onmsg echo arrived $NET_TOPIC"),
        ("hook_clear", "net onmsg off"),
    )
    outs = dev.run_script([cmd for _l, cmd in table], timeout=60,
                          labels=[label for label, _c in table])
    c.expect("sub stored", FILTER, outs["sub_add"])
    c.expect("subs lists filter", FILTER, outs["subs_after_add"])
    c.expect("unsub stored", FILTER, outs["sub_del"])
    c.expect("subs removed", FILTER, outs["subs_after_del"], want=False)
    c.expect("hook stored", "hook set", outs["hook_set"])
    c.expect("hook cleared", "hook cleared", outs["hook_clear"])

    # --- live broker checks (notes when unreachable) ---------------------
    dev.run("net disconnect")
    out = dev.run("net connect", timeout=30)
    if getattr(dev, "_no_broker", False):
        c.note("no broker reachable (cached from an earlier suite); live "
               "publish/loopback skipped")
        return c
    # One read is enough: `net status /b` reports netsvc_state_string() on its
    # first line, which is exactly "connected" when the session is up. The old
    # 12x5 s poll only re-read that same value; it cannot turn a stale
    # "not connected" into a pass without the broker having connected.
    st = dev.run("net status /b")
    state_lines = st.splitlines()
    live = bool(state_lines) and "connected" in state_lines[0]
    if not live:
        dev._no_broker = True
        c.note("no broker reachable: live publish/loopback skipped")
        dev.run("net disconnect")
        return c

    c.expect("connected state", "connected", dev.run("net status"))
    dev.run("net sub %s" % FILTER)
    out = dev.run("net pub %s P4NETLOOP" % FILTER, timeout=60)
    c.expect("publish live", "live", out)
    got = ""
    deadline = time.time() + 60.0
    while time.time() < deadline and "P4NETLOOP" not in got:
        got = dev.run("net msg /b", timeout=30)
        if "P4NETLOOP" not in got:
            time.sleep(0.3)
    c.expect("inbound loopback", "P4NETLOOP", got)

    # --- cleanup ----------------------------------------------------------
    dev.run("net unsub %s" % FILTER)
    dev.run("net onmsg off")
    dev.run("net disconnect")
    return c
