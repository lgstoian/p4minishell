# P4MiniShell — v1.7.1

Patch release on top of v1.7.0. Two fixes:

- **Cold power-on boot (V33).** `CONFIG_ESP_SYSTEM_GDBSTUB_RUNTIME=y` made a
  cold power-on on the JC1060P470C end in the USB-Serial-JTAG console flood
  instead of a normal boot. The runtime GDB stub is no longer enabled by
  default; the flash coredump stays on and `debug gdb on` reports honestly
  when the stub is not compiled in. Verified by a cold power-on after the fix.
- **Harness robustness.** Serial writes are bounded (`write_timeout`), so a
  held USB-Serial-JTAG endpoint can no longer hang the boot probe; a held
  write is treated as the silent signal and hands over to the reset ritual.

Also aligned the host-side P4Sync version stamps with the freeze.

**Verification:** firmware + test images build with zero project warnings on
both boards; on-board Unity 863 tests / 0 failures / 2 ignored on COM3 and
COM6; fast suite tier green on both boards. The v1.7.0 full-sweep evidence
(three consecutive clean full sweeps, F27 closed) stands from the previous
release line.

Flash `p4minishell-<board>.bin` at `0x0`, or use the SD payload archive for
the card content. The Windows companion is `p4sync-windows-x64-v1.7.1.zip`.
