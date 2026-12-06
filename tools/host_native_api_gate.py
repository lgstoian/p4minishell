#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Stoian Alexandru
# SPDX-License-Identifier: MIT
"""host_native_api_gate.py - board-free proof of the v2 native capability ABI.

Compiles the REAL `nativeexec.c` and `native_payload.c` with a generated host
harness (a tiny CRC-32 stand-in is the only stub). It asserts:

  * struct version, pointer count, byte offsets and frozen pointer order;
  * mask bit parity across nativeexec.h/native_payload.h, the fixture's
    config-macro expectation, and tools/make_native_payload.py;
  * every required pointer is non-NULL after `native_exec_set_api()`;
  * a REAL `native_exec_launch()` execution: one mapped chunked region, one
    indirect call to a host entry, one unmap, and the entry is NEVER called on
    a bad signature, an unsupported mask, a missing provider or a missing map.

No board, no firmware build, no game code and no payload machine code: the
"entry" is a host C function whose address is placed in a fixed P4EX table.

Usage:
    python tools/host_native_api_gate.py --check
    python tools/host_native_api_gate.py --self-test
    python tools/host_native_api_gate.py --check --cc gcc --verbose
"""
from __future__ import annotations

import argparse
import importlib.util
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
NATIVE_EXEC_DIR = os.path.join(ROOT, "components", "nativeexec")
NATIVE_PAY_DIR = os.path.join(ROOT, "components", "nativepay")
NATIVE_EXEC_C = os.path.join(NATIVE_EXEC_DIR, "native_exec.c")
NATIVE_PAY_C = os.path.join(NATIVE_PAY_DIR, "native_payload.c")
FIXTURE = os.path.join(ROOT, "tools", "host", "fixtures", "native",
                       "api_contract.json")
SIGNER = os.path.join(ROOT, "tools", "make_native_payload.py")


def load_fixture() -> dict:
    with open(FIXTURE, "r", encoding="utf-8") as fh:
        data = json.load(fh)
    bits = data["bits"]
    data["_known_mask"] = sum(1 << int(v) for v in bits.values())
    data["_supported_mask"] = sum(1 << int(bits[n]) for n in data["supported"])
    data["_legacy_mask"] = sum(1 << int(bits[n]) for n in data["legacy"])
    if data["expected_config_supported_mask"] != data["_supported_mask"]:
        raise RuntimeError("fixture supported list does not sum to its expected mask")
    return data


def load_signer() -> dict:
    spec = importlib.util.spec_from_file_location("p4_native_signer", SIGNER)
    if spec is None or spec.loader is None:
        raise RuntimeError("cannot load make_native_payload.py")
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return {
        "bits": mod.API_BITS,
        "supported": mod.SUPPORTED_MASK,
        "known": mod.KNOWN_MASK,
        "format_version": mod.FORMAT_VERSION,
        "export_version": mod.EX_VERSION,
    }


def c_harness(fx: dict) -> str:
    """Generate the assertion harness. Expectations come from the fixture."""
    defs = "\n".join(
        "#define EXPECT_%s %s" % (k, v) for k, v in {
            "API_VERSION": fx["api_version"],
            "V1_POINTERS": fx["v1_pointer_count"],
            "V2_POINTERS": fx["v2_pointer_count"],
            "KNOWN_MASK": fx["_known_mask"],
            "SUPPORTED_MASK": fx["_supported_mask"],
            "LEGACY_MASK": fx["_legacy_mask"],
            "FORMAT_VERSION": fx["envelope_format_version"],
            "EXPORT_VERSION": fx["export_version"],
        }.items())
    offsets = "\n".join(
        '    PP(%s);' % name for name in fx["pointer_order"])
    bits = "\n".join(
        '    printf("bit.%s=%%u\\n", (unsigned)NATIVE_PAY_API_%s);' %
        (name, name.upper()) for name in fx["bits"])
    return TEMPLATE.replace("/*EXPECT_DEFS*/", defs) \
                  .replace("/*EXPECT_OFFSETS*/", offsets) \
                  .replace("/*EXPECT_BITS*/", bits)


TEMPLATE = r'''
#include "nativeexec.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*EXPECT_DEFS*/

/* The one CRC-32 primitive, supplied here only so native_payload.c compiles
 * without ESP-IDF. The signature matches components/strutil/include/strutil.h. */
uint32_t strutil_crc32_update(uint32_t crc, const uint8_t *data, size_t len)
{
    size_t i;
    unsigned bit;
    for (i = 0; i < len; i++) {
        crc ^= data[i];
        for (bit = 0; bit < 8; bit++) {
            crc = (crc & 1u) ? (crc >> 1) ^ 0xEDB88320u : (crc >> 1);
        }
    }
    return crc;
}

/* The loader calls code+entry_offset as the entry. On the host lane we make
 * the fake mapped base point such that code+HOST_ENTRY_OFFSET is the address
 * of a host stub; the chunk hook copies into a side buffer. No payload bytes
 * are ever executed as machine code. */
#define HOST_ENTRY_OFFSET 12u
static uint8_t g_mapped[256u];
static int g_entry_calls;
static int g_chunk_calls;
static int g_unmap_calls;
static bool g_fail_map;
static bool g_fail_chunk;

/* ---- stubs: one per ABI signature (no function-pointer cast tricks) ---- */
static int stub_console(const char *t) { (void)t; return 0; }
static const char *stub_env_get(const char *k) { (void)k; return ""; }
static int stub_env_set(const char *k, const char *v) { (void)k; (void)v; return 0; }
static int stub_state_get(const char *k, char *o, size_t n) { (void)k; (void)o; (void)n; return 0; }
static int stub_state_set(const char *k, const char *v) { (void)k; (void)v; return 0; }
static uint32_t stub_time_ms(void) { return 1u; }
static uint8_t *stub_vram(native_exec_gfx_surface_t *s) { (void)s; return NULL; }
static void stub_dirty(native_exec_gfx_surface_t *s, int x, int y, int w, int h)
{ (void)s; (void)x; (void)y; (void)w; (void)h; }
static void stub_column(native_exec_gfx_surface_t *s, int x, int y, int h,
                        const uint8_t *c, const uint8_t *p, int st)
{ (void)s; (void)x; (void)y; (void)h; (void)c; (void)p; (void)st; }
static void stub_palette(native_exec_gfx_surface_t *s, unsigned i, uint32_t rgb)
{ (void)s; (void)i; (void)rgb; }
static bool stub_present(bool f) { (void)f; return true; }
static void stub_stats(native_exec_frame_stats_t *s, uint64_t t) { (void)s; (void)t; }
static bool stub_key(char *out) { if (out) *out = 0; return false; }
static bool stub_event(native_exec_event_t *out) { if (out) memset(out, 0, sizeof(*out)); return false; }
static int stub_pcm(native_exec_audio_mix_t *m, const int16_t *p, size_t f, unsigned r)
{ (void)m; (void)p; (void)f; (void)r; return 0; }
static uint64_t stub_now_us(void) { return 1u; }
static void stub_delay(uint32_t ms) { (void)ms; }
static int stub_chunk_open(const char *p, native_exec_storage_chunk_t *c)
{ (void)p; (void)c; return 0; }
static int stub_chunk_read(native_exec_storage_chunk_t *c, uint32_t o, void *d, size_t n)
{ (void)c; (void)o; (void)d; (void)n; return 0; }
static int stub_chunk_write(native_exec_storage_chunk_t *c, uint32_t o, const void *d, size_t n)
{ (void)c; (void)o; (void)d; (void)n; return 0; }
static void stub_chunk_close(native_exec_storage_chunk_t *c) { (void)c; }
static int stub_save_put(unsigned s, const void *d, size_t n, uint32_t v)
{ (void)s; (void)d; (void)n; (void)v; return 0; }
static int stub_save_get(unsigned s, void *d, size_t c, size_t *n, uint32_t *v)
{ (void)s; (void)d; (void)c; if (n) *n = 0; if (v) *v = 0; return 0; }
static void *stub_alloc(size_t n) { return malloc(n); }
static void stub_free(void *p) { free(p); }
static void stub_log(const char *t) { (void)t; }

static native_exec_api_t make_full_api(void)
{
    native_exec_api_t a;
    memset(&a, 0, sizeof(a));
    a.version = NATIVE_EXEC_API_VERSION;
    a.console_print = stub_console;
    a.env_get = stub_env_get;
    a.env_set = stub_env_set;
    a.state_get = stub_state_get;
    a.state_set = stub_state_set;
    a.time_ms = stub_time_ms;
    a.gfx_vram_mut = stub_vram;
    a.gfx_dirty = stub_dirty;
    a.gfx_column = stub_column;
    a.gfx_palette_set = stub_palette;
    a.gfx_present = stub_present;
    a.frame_stats_sample = stub_stats;
    a.key_poll = stub_key;
    a.event_poll = stub_event;
    a.pcm_stream = stub_pcm;
    a.now_us = stub_now_us;
    a.delay_ms = stub_delay;
    a.chunk_open = stub_chunk_open;
    a.chunk_read_at = stub_chunk_read;
    a.chunk_write_at = stub_chunk_write;
    a.chunk_close = stub_chunk_close;
    a.save_put = stub_save_put;
    a.save_get = stub_save_get;
    a.alloc_psram = stub_alloc;
    a.free = stub_free;
    a.log = stub_log;
    return a;
}

static native_exec_api_t make_v1_api(void)
{
    native_exec_api_t a = make_full_api();
    a.version = 1u;
    memset(((uint8_t *)&a) + offsetof(native_exec_api_t, gfx_vram_mut),
           0, sizeof(a) - offsetof(native_exec_api_t, gfx_vram_mut));
    return a;
}

static int stub_hash(const native_pay_span_t *spans, size_t n,
                     uint8_t out[NATIVE_PAY_SHA256_BYTES])
{
    if (spans == NULL || out == NULL || n == 0u || n > NATIVE_PAY_SPANS_MAX) return 1;
    memset(out, 0x5A, NATIVE_PAY_SHA256_BYTES);
    return 0;
}
static int stub_verify(const uint8_t d[NATIVE_PAY_SHA256_BYTES],
                       const uint8_t s[NATIVE_PAY_SIG_BYTES],
                       const uint8_t k[NATIVE_PAY_PUBKEY_BYTES])
{
    if (d == NULL || s == NULL || k == NULL) return 1;
    return (d[0] == 0x5Au && s[0] == 0x11u) ? 0 : 1;
}
static void install_crypto(void)
{
    static const native_pay_crypto_ops_t ops = { stub_hash, stub_verify };
    static const uint8_t key[NATIVE_PAY_PUBKEY_BYTES] = { 0x42u };
    native_pay_set_crypto_ops(&ops);
    native_pay_set_trusted_key(key);
}

static int entry_stub(const native_exec_api_t *api, int argc, char **argv)
{
    (void)api; (void)argc; (void)argv;
    g_entry_calls++;
    return 42;
}

static void *map_begin(size_t size)
{
    g_fail_map = false;
    if (size == 0u || size > sizeof(g_mapped)) return NULL;
    memset(g_mapped, 0, sizeof(g_mapped));
    return (void *)((uintptr_t)(void *)entry_stub - (uintptr_t)HOST_ENTRY_OFFSET);
}
static void *map_fail(size_t size) { (void)size; g_fail_map = true; return NULL; }
static bool map_chunk(void *code, size_t off, const uint8_t *src, size_t n)
{
    g_chunk_calls++;
    if (g_fail_chunk || code == NULL || src == NULL || n == 0u ||
        n > (size_t)P4_CONFIG_NATIVE_MAP_CHUNK_BYTES ||
        off + n > sizeof(g_mapped)) return false;
    memcpy(g_mapped + off, src, n);
    return true;
}
static bool map_chunk_fail(void *code, size_t off, const uint8_t *src, size_t n)
{ (void)code; (void)off; (void)src; (void)n; g_chunk_calls++; return false; }
static void map_unmap(void *code, size_t size)
{ (void)code; (void)size; g_unmap_calls++; }

static void install_all(void)
{
    native_exec_api_t full = make_full_api();
    install_crypto();
    native_exec_set_api(&full);
    native_exec_set_map_ops(map_begin, map_chunk, map_unmap);
    g_entry_calls = 0;
    g_chunk_calls = 0;
    g_unmap_calls = 0;
    g_fail_chunk = false;
}

static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

/** Build one signed envelope around a P4EX table with one entry at the
 *  host-safe offset. The mapped base supplied by map_begin resolves that
 *  offset to a host stub; no payload bytes are executed. */
static size_t build_blob(uint8_t *buf, uint32_t api, bool bad_sig,
                         uint32_t export_version, const char *bad_magic)
{
    uint8_t *payload = buf + NATIVE_PAY_HEADER_LEN;
    size_t payload_size = (size_t)NATIVE_EXEC_EXPORT_HDR_BYTES + 4u + 8u;
    uint32_t crc;

    memset(buf, 0, NATIVE_PAY_HEADER_LEN + 64u);
    memcpy(buf + NATIVE_PAY_OFF_MAGIC, NATIVE_PAY_MAGIC, 8u);
    put32(buf + NATIVE_PAY_OFF_VERSION, EXPECT_FORMAT_VERSION);
    memcpy(buf + NATIVE_PAY_OFF_ARCH, NATIVE_PAY_ARCH, 8u);
    memcpy(buf + NATIVE_PAY_OFF_ABI, "applib-1", 8u);
    put32(buf + NATIVE_PAY_OFF_SIZE, (uint32_t)payload_size);
    put16(buf + NATIVE_PAY_OFF_ENTRY, 0u);
    put32(buf + NATIVE_PAY_OFF_API_SET, api);

    memcpy(payload, bad_magic ? bad_magic : NATIVE_EXEC_EXPORT_MAGIC, 4u);
    put16(payload + 4, (uint16_t)export_version);
    put16(payload + 6, 1u);
    put32(payload + 8, HOST_ENTRY_OFFSET);
    memset(payload + NATIVE_EXEC_EXPORT_HDR_BYTES + 4u, 0x90u, 8u);

    crc = strutil_crc32_update(0xFFFFFFFFu, payload, payload_size) ^ 0xFFFFFFFFu;
    put32(buf + NATIVE_PAY_OFF_CRC32, crc);
    memset(buf + NATIVE_PAY_OFF_SHA256, 0x5Au, NATIVE_PAY_SHA256_BYTES);
    memset(buf + NATIVE_PAY_OFF_SIGNATURE, bad_sig ? 0x12u : 0x11u,
           NATIVE_PAY_SIG_BYTES);
    return (size_t)NATIVE_PAY_HEADER_LEN + payload_size;
}

#define PP(field) printf("ptr_offset.%s=%u\n", #field, \
                         (unsigned)offsetof(native_exec_api_t, field))
#define PB(name) printf("bit.%s=%u\n", #name, (unsigned)NATIVE_PAY_API_##name)

static void print_values(void)
{
    printf("api_version=%u\n", (unsigned)NATIVE_EXEC_API_VERSION);
    printf("v1_pointers=%u\n", (unsigned)NATIVE_EXEC_API_V1_POINTERS);
    printf("v2_pointers=%u\n", (unsigned)NATIVE_EXEC_API_V2_POINTERS);
    printf("struct_bytes=%u\n", (unsigned)sizeof(native_exec_api_t));
    printf("ptr_bytes=%u\n", (unsigned)sizeof(void *));
    printf("version_offset=%u\n", (unsigned)offsetof(native_exec_api_t, version));
/*EXPECT_OFFSETS*/
/*EXPECT_BITS*/
    printf("known_mask=%u\n", (unsigned)NATIVE_PAY_API_KNOWN_MASK);
    printf("legacy_mask=%u\n", (unsigned)NATIVE_EXEC_API_LEGACY_MASK);
    printf("supported_mask=%u\n", (unsigned)P4_CONFIG_NATIVE_API_SUPPORTED_MASK);
    printf("chunk_bytes=%u\n", (unsigned)P4_CONFIG_NATIVE_MAP_CHUNK_BYTES);
    printf("format_version=%u\n", (unsigned)NATIVE_PAY_FORMAT_VERSION);
    printf("export_version=%u\n", (unsigned)NATIVE_EXEC_EXPORT_VERSION);
}

static void launch_case(const char *name, const uint8_t *buf, size_t len)
{
    int rc;
    rc = native_exec_launch(buf, len, 0, NULL);
    printf("launch.%s rc=%d entry_calls=%d chunk_calls=%d unmap_calls=%d\n",
           name, rc, g_entry_calls, g_chunk_calls, g_unmap_calls);
}

int main(int argc, char **argv)
{
    uint8_t buf[NATIVE_PAY_HEADER_LEN + 128u];
    setvbuf(stdout, NULL, _IONBF, 0);
    native_exec_api_t full;
    native_exec_api_t v1;
    size_t len;

    if (argc > 1 && strcmp(argv[1], "header") == 0) {
        print_values();
        return 0;
    }
    print_values();

    if (NATIVE_EXEC_API_VERSION != EXPECT_API_VERSION ||
        NATIVE_EXEC_API_V1_POINTERS != EXPECT_V1_POINTERS ||
        NATIVE_EXEC_API_V2_POINTERS != EXPECT_V2_POINTERS ||
        NATIVE_PAY_API_KNOWN_MASK != EXPECT_KNOWN_MASK ||
        NATIVE_PAY_FORMAT_VERSION != EXPECT_FORMAT_VERSION ||
        NATIVE_EXEC_EXPORT_VERSION != EXPECT_EXPORT_VERSION) {
        printf("abi.constants=FAIL\n");
        return 1;
    }
    printf("abi.constants=OK\n");

    full = make_full_api();
    native_exec_set_api(&full);
    printf("api.ready=%d full_mask_ok=%d legacy_ok=%d webapp_ok=%d no_provider_ok=%d\n",
           native_exec_api_ready() ? 1 : 0,
           native_exec_api_supported((uint32_t)EXPECT_SUPPORTED_MASK) ? 1 : 0,
           native_exec_api_supported((uint32_t)EXPECT_LEGACY_MASK) ? 1 : 0,
           native_exec_api_supported(NATIVE_PAY_API_WEBAPP) ? 1 : 0,
           native_exec_api_supported(0u) ? 1 : 0);

    v1 = make_v1_api();
    native_exec_set_api(&v1);
    printf("api.v1_ready=%d v1_legacy_ok=%d v1_gfx_ok=%d\n",
           native_exec_api_ready() ? 1 : 0,
           native_exec_api_supported((uint32_t)EXPECT_LEGACY_MASK) ? 1 : 0,
           native_exec_api_supported(NATIVE_PAY_API_GFX) ? 1 : 0);

    native_exec_set_api(NULL);
    printf("api.cleared_ready=%d\n", native_exec_api_ready() ? 1 : 0);

    /* Clean launch: one region, many bounded chunks, one call, one unmap. */
    install_all();
    len = build_blob(buf, (uint32_t)EXPECT_SUPPORTED_MASK, false, EXPECT_EXPORT_VERSION, NULL);
    launch_case("clean", buf, len);

    /* Refusals: the entry must never be reached. */
    install_all();
    len = build_blob(buf, (uint32_t)EXPECT_SUPPORTED_MASK, true, EXPECT_EXPORT_VERSION, NULL);
    launch_case("badsig", buf, len);

    install_all();
    len = build_blob(buf, (uint32_t)(EXPECT_SUPPORTED_MASK | NATIVE_PAY_API_WEBAPP),
                     false, EXPECT_EXPORT_VERSION, NULL);
    launch_case("badmask", buf, len);

    install_all();
    len = build_blob(buf, (uint32_t)EXPECT_SUPPORTED_MASK, false, EXPECT_EXPORT_VERSION, NULL);
    native_exec_set_api(NULL);
    launch_case("noprovider", buf, len);

    install_all();
    native_exec_set_map_ops(NULL, NULL, NULL);
    launch_case("nomap", buf, len);

    install_all();
    native_exec_set_map_ops(map_begin, NULL, map_unmap);
    launch_case("nochunk", buf, len);

    install_all();
    native_exec_set_map_ops(map_fail, map_chunk, map_unmap);
    launch_case("mapfail", buf, len);

    install_all();
    g_fail_chunk = true;
    native_exec_set_map_ops(map_begin, map_chunk_fail, map_unmap);
    launch_case("chunkfail", buf, len);

    /* v1 payload/provider compatibility: legacy bits launch; new bits refuse. */
    install_all();
    native_exec_set_api(&v1);
    len = build_blob(buf, (uint32_t)EXPECT_LEGACY_MASK, false, EXPECT_EXPORT_VERSION, NULL);
    launch_case("v1", buf, len);

    install_all();
    native_exec_set_api(&v1);
    len = build_blob(buf, (uint32_t)(EXPECT_LEGACY_MASK | NATIVE_PAY_API_GFX),
                     false, EXPECT_EXPORT_VERSION, NULL);
    launch_case("v1_gfx", buf, len);
    return 0;
}
'''


def compile_and_run(cc: str, source: str, native_exec_source: str | None = None,
                    overrides: bool = True, verbose: bool = False,
                    fixture: dict | None = None) -> str:
    fx = fixture if fixture is not None else load_fixture()
    with tempfile.TemporaryDirectory(prefix="p4-native-api-") as td:
        src = os.path.join(td, "native_api_harness.c")
        exe = os.path.join(td, "native_api_harness")
        with open(src, "w", encoding="utf-8") as fh:
            fh.write(source)
        exec_c = os.path.join(td, "native_exec.c")
        with open(exec_c, "w", encoding="utf-8") as fh:
            fh.write(native_exec_source if native_exec_source is not None
                     else open(NATIVE_EXEC_C, "r", encoding="utf-8").read())
        common = [cc, "-std=c11", "-Wall", "-Wextra", "-Werror",
                  "-I" + NATIVE_EXEC_DIR, "-I" + NATIVE_PAY_DIR,
                  "-I" + ROOT,
                  "-I" + os.path.join(ROOT, "components", "strutil", "include")]
        override_defines = []
        if overrides:
            macros = fx["config_macros"]
            override_defines = [
                "-DP4_CONFIG_NATIVE_API_SUPPORTED_MASK=" +
                str(macros["P4_CONFIG_NATIVE_API_SUPPORTED_MASK"]),
                "-DP4_CONFIG_NATIVE_MAP_CHUNK_BYTES=" +
                str(macros["P4_CONFIG_NATIVE_MAP_CHUNK_BYTES"]),
            ]
        # native_payload.c includes p4minishell_config.h, which still carries
        # the legacy mask until the integrator applies the patch request. It
        # never reads the mask, so it is compiled without overrides; the real
        # loader and harness are compiled with the fixture's expectation.
        objects = []
        for label, source_path, extra in (
                ("native_payload.c", NATIVE_PAY_C, []),
                ("native_exec.c", exec_c, override_defines),
                ("harness", src, override_defines)):
            obj = os.path.join(td, label + ".o")
            proc = subprocess.run(common + extra + ["-c", source_path, "-o", obj],
                                  capture_output=True, text=True, cwd=ROOT)
            if proc.returncode:
                raise RuntimeError("compile failed (%s): %s" %
                                   (label, proc.stderr or proc.stdout))
            objects.append(obj)
        proc = subprocess.run([cc] + objects + ["-o", exe], capture_output=True,
                              text=True, cwd=ROOT)
        if proc.returncode:
            raise RuntimeError("link failed: " + (proc.stderr or proc.stdout))
        run = subprocess.run([exe], capture_output=True, text=True, cwd=ROOT,
                             timeout=30)
        if verbose:
            print(run.stdout.strip())
        if run.returncode:
            if not verbose:
                print(run.stdout.strip())
            raise RuntimeError("harness failed (%d): %s" %
                               (run.returncode, run.stderr.strip()))
        return run.stdout


def parse_output(text: str) -> tuple[dict, dict]:
    values: dict = {}
    launches: dict = {}
    for line in text.splitlines():
        if "=" not in line:
            continue
        key, val = line.split("=", 1)
        if key.startswith("launch."):
            launches[key[len("launch."):].split()[0]] = dict(
                part.split("=", 1) for part in line.split()[1:])
        else:
            values[key] = val
    return values, launches


def check_values(values: dict, fx: dict, signer: dict) -> list:
    errors = []
    expect = {
        "api_version": fx["api_version"],
        "v1_pointers": fx["v1_pointer_count"],
        "v2_pointers": fx["v2_pointer_count"],
        "known_mask": fx["_known_mask"],
        "legacy_mask": fx["_legacy_mask"],
        "format_version": fx["envelope_format_version"],
        "export_version": fx["export_version"],
    }
    for key, want in expect.items():
        if values.get(key) != str(want):
            errors.append("%s=%r but fixture expects %s" % (key, values.get(key), want))
    if values.get("struct_bytes") is None or values.get("ptr_bytes") is None:
        errors.append("missing struct/pointer size")
        return errors
    ptr = int(values["ptr_bytes"])
    if ptr not in (4, 8):
        errors.append("unexpected pointer width %d" % ptr)
    if int(values["version_offset"]) != 0:
        errors.append("version field must be at offset 0")
    order = ["version"] + fx["pointer_order"]
    for i, name in enumerate(order):
        key = "ptr_offset." + name if name != "version" else "version_offset"
        want = 0 if name == "version" else i * ptr
        if values.get(key) != str(want):
            errors.append("%s=%r but frozen ABI expects %d" %
                          (key, values.get(key), want))
    for name, shift in fx["bits"].items():
        if values.get("bit." + name) != str(1 << int(shift)):
            errors.append("bit.%s=%r but fixture expects 1<<%s" %
                          (name, values.get("bit." + name), shift))
    if values.get("supported_mask") != str(fx["expected_config_supported_mask"]):
        errors.append("config macro expectation: got %s, fixture expects %s" %
                      (values.get("supported_mask"),
                       fx["expected_config_supported_mask"]))
    # Signer parity: every bit, known mask, supported mask and envelope version.
    for name, bit_value in signer["bits"].items():
        want = (1 << int(fx["bits"][name])) if name in fx["bits"] else -1
        if int(bit_value) != want:
            errors.append("signer bit %s differs from fixture" % name)
    if signer["known"] != fx["_known_mask"]:
        errors.append("signer KNOWN_MASK=%#x, header/fixture=%#x" %
                      (signer["known"], fx["_known_mask"]))
    if signer["supported"] != fx["_supported_mask"]:
        errors.append("signer SUPPORTED_MASK=%#x, fixture=%#x" %
                      (signer["supported"], fx["_supported_mask"]))
    return errors


def check_runtime(values: dict, launches: dict, fx: dict) -> list:
    errors = []
    if values.get("api.ready") != "1 full_mask_ok=1 legacy_ok=1 webapp_ok=0 no_provider_ok=1":
        errors.append("api.ready/full/legacy/webapp/no-provider mismatch: %r" %
                      values.get("api.ready"))
    if values.get("api.v1_ready") != "1 v1_legacy_ok=1 v1_gfx_ok=0":
        errors.append("v1 provider must accept legacy bits and refuse GFX: %r" %
                      values.get("api.v1_ready"))
    if values.get("api.cleared_ready") != "0":
        errors.append("cleared provider still reports ready")
    if values.get("abi.constants") != "OK":
        errors.append("ABI constants self-check failed")

    good = launches.get("clean", {})
    if good.get("entry_calls") != "1":
        errors.append("clean launch did not call the entry exactly once")
    if good.get("rc") != "42":
        errors.append("clean launch did not return the entry result 42")
    try:
        chunks = int(good.get("chunk_calls", "0"))
    except ValueError:
        chunks = 0
    if chunks < 1:
        errors.append("clean launch used no bounded map chunk")
    if good.get("unmap_calls") != "1":
        errors.append("clean launch did not unmap exactly once")

    for name in ("badsig", "badmask", "noprovider", "nomap", "nochunk",
                 "mapfail", "chunkfail", "v1_gfx"):
        case = launches.get(name)
        if case is None:
            errors.append("missing launch case %s" % name)
            continue
        if case.get("entry_calls") != "0":
            errors.append("%s called the entry (%s)" %
                          (name, case.get("entry_calls")))
        try:
            rc = int(case.get("rc", "0"))
        except ValueError:
            rc = 0
        if rc >= 0:
            errors.append("%s reported success (rc=%d)" % (name, rc))
    v1 = launches.get("v1", {})
    if v1.get("entry_calls") != "1" or v1.get("rc") != "42":
        errors.append("v1 payload/provider compatibility launch failed")
    return errors


def check() -> int:
    fx = load_fixture()
    signer = load_signer()
    cc = os.environ.get("CC") or shutil.which("gcc") or shutil.which("cc") or "gcc"
    try:
        with_overrides = compile_and_run(cc, c_harness(fx))
        fallback = compile_and_run(cc, c_harness(fx), overrides=False)
        # A second compile with an 8-byte budget proves the one region really
        # is filled in pieces, not by a single bulk copy.
        seg_fx = dict(fx)
        seg_fx["config_macros"] = dict(fx["config_macros"])
        seg_fx["config_macros"]["P4_CONFIG_NATIVE_MAP_CHUNK_BYTES"] = "8u"
        segmented = compile_and_run(cc, c_harness(seg_fx), fixture=seg_fx)
    except RuntimeError as exc:
        print("host native api gate: " + str(exc))
        return 1
    values, launches = parse_output(with_overrides)
    fb_values, _ = parse_output(fallback)
    _, seg_launches = parse_output(segmented)
    errors = check_values(values, fx, signer) + check_runtime(values, launches, fx)
    seg = seg_launches.get("clean", {})
    try:
        seg_chunks = int(seg.get("chunk_calls", "0"))
    except ValueError:
        seg_chunks = 0
    if seg.get("entry_calls") != "1" or seg_chunks < 3 or seg.get("unmap_calls") != "1":
        errors.append("8-byte budget did not segment the launch (chunks=%d)" %
                      seg_chunks)
    # The header fallback must agree with the fixture even before config is patched.
    for key in ("supported_mask", "chunk_bytes"):
        want_key = "expected_config_supported_mask" if key == "supported_mask" else None
        want = fx["expected_config_supported_mask"] if want_key else int(
            re.sub(r"[^0-9]", "", fx["config_macros"]["P4_CONFIG_NATIVE_MAP_CHUNK_BYTES"]))
        if fb_values.get(key) != str(want):
            errors.append("nativeexec.h fallback %s=%r, fixture expects %s" %
                          (key, fb_values.get(key), want))
    for item in errors:
        print("host native api gate: " + item)
    print("host native api gate: %s (API v%d, %d pointers, %d launch cases)" %
          ("FAIL" if errors else "PASS", fx["api_version"],
           fx["v2_pointer_count"], len(launches)))
    return 1 if errors else 0


# Each canary breaks one load-bearing check; the gate must then catch an
# entry call for the matching refusal case. `target` is loader or harness.
SABOTAGES = {
    "badsig": [("harness",
                "    return (d[0] == 0x5Au && s[0] == 0x11u) ? 0 : 1;",
                "    return 0; /* canary: verifier accepts a bad signature */")],
    "badmask": [
        ("loader",
         "    return (required & ~(uint32_t)P4_CONFIG_NATIVE_API_SUPPORTED_MASK) == 0u;",
         "    (void)required; return true; /* canary: mask check disabled */"),
        ("loader",
         "    if (!native_exec_api_supported(view.required_api_set)) {\n",
         "    if (0) {\n"),
    ],
    "noprovider": [
        ("loader",
         "    memset(&s_api, 0, sizeof(s_api));\n"
         "    s_api_installed = false;\n"
         "    if (api == NULL) {\n        return;\n    }\n",
         "    if (api == NULL) {\n"
         "        return; /* canary: clearing the provider is a no-op */\n    }\n"),
    ],
    "nomap": [
        ("loader",
         "        s_map = NULL;\n        s_chunk = NULL;\n        s_unmap = NULL;\n",
         "        /* canary: hooks intentionally left installed */\n"),
    ],
}


def self_test() -> int:
    fx = load_fixture()
    signer = load_signer()
    cc = os.environ.get("CC") or shutil.which("gcc") or shutil.which("cc") or "gcc"
    bad = 0
    with open(NATIVE_EXEC_C, "r", encoding="utf-8") as fh:
        original = fh.read()

    # Pure canaries: every broken contract line must be rejected.
    values, launches = parse_output(compile_and_run(cc, c_harness(fx)))
    clean_values = dict(values)
    clean_launches = {k: dict(v) for k, v in launches.items()}
    pure_cases = [
        ("clean contract accepted",
         not (check_values(clean_values, fx, signer) +
              check_runtime(clean_values, clean_launches, fx)), True),
    ]
    for name in ("badsig", "badmask", "noprovider", "nomap"):
        mutated = {k: dict(v) for k, v in clean_launches.items()}
        mutated[name]["entry_calls"] = "1"
        pure_cases.append(("%s with entry call rejected" % name,
                           bool(check_runtime(clean_values, mutated, fx)), True))
    for key, wrong in (("api_version", "1"), ("v2_pointers", "6"),
                       ("supported_mask", "135"), ("bit.gfx", "16")):
        mutated = dict(clean_values)
        mutated[key] = wrong
        pure_cases.append(("%s drift rejected" % key,
                           bool(check_values(mutated, fx, signer)), True))
    for name, ok, expect in pure_cases:
        good = ok == expect
        print("  [%s] %s" % ("PASS" if good else "FAIL", name))
        bad += 0 if good else 1

    # Real red canaries: sabotage one load-bearing check at a time and require
    # that the harness output exposes an entry call for the matching case.
    harness_clean = c_harness(fx)
    for name, edits in SABOTAGES.items():
        sabotaged_loader = original
        sabotaged_harness = harness_clean
        missing = False
        for target, old, new in edits:
            if target == "loader":
                if old not in sabotaged_loader:
                    missing = True
                    break
                sabotaged_loader = sabotaged_loader.replace(old, new, 1)
            else:
                if old not in sabotaged_harness:
                    missing = True
                    break
                sabotaged_harness = sabotaged_harness.replace(old, new, 1)
        if missing:
            print("  [FAIL] %s sabotage anchor missing" % name)
            bad += 1
            continue
        try:
            out = compile_and_run(cc, sabotaged_harness,
                                  native_exec_source=sabotaged_loader)
        except RuntimeError as exc:
            print("  [FAIL] %s sabotage did not compile: %s" % (name, exc))
            bad += 1
            continue
        _, bad_launches = parse_output(out)
        case = bad_launches.get(name, {})
        detected = case.get("entry_calls") == "1" and bool(
            check_runtime(clean_values, {**clean_launches, name: case}, fx))
        print("  [%s] real %s gate sabotage detected" %
              ("PASS" if detected else "FAIL", name))
        bad += 0 if detected else 1

    print("host native api self-test: %s (%d canaries)" %
          ("FAIL" if bad else "PASS", len(pure_cases) + len(SABOTAGES)))
    return 1 if bad else 0


def main(argv: list[str]) -> int:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--check", action="store_true", help="run the host ABI gate")
    ap.add_argument("--self-test", action="store_true", help="run red canaries")
    ap.add_argument("--cc", default=None, help="host C compiler (default CC/gcc/cc)")
    ap.add_argument("--verbose", action="store_true", help="print harness output")
    args = ap.parse_args(argv)
    if args.cc:
        os.environ["CC"] = args.cc
    if args.self_test:
        return self_test()
    return check()


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
