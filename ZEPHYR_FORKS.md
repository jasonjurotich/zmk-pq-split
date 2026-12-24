# Zephyr and Mbed TLS forks (security backports)

ZMK pins Zephyr 4.1 (`v4.1.0+zmk-fixes`), which gets no security fixes any more,
and Mbed TLS 3.6.2. Both option A (`main`) and option B (`dongle`) are built
against our own patched copies. Status 2026-12-24: running on both halves and
the XIAO (option B). Option A compiles, not run on the boards.

| Workspace path | Fork (private) | Local clone | Base |
|---|---|---|---|
| `zephyr` | `fork-zephyr`, branch `jjir` | `~/Documents/RUSTDEV/forks/zephyr` | `10ba6d0cb38` (`v4.1.0+zmk-fixes`) |
| `modules/crypto/mbedtls` | `fork-zephyr-mbedtls`, branch `jjir` | `~/Documents/RUSTDEV/forks/mbedtls` | tag `mbedtls-3.6.8` + Zephyr's 13 module commits (`98f8d6e60` and before) |

**`west update` puts the unpatched versions back.** After any `west update`, or
in a new workspace, run this in `~/Documents/zmk-workspace` (bash):

```
export GIT_NO_LAZY_FETCH=0; F=~/Documents/RUSTDEV/forks
git -C zephyr fetch $F/zephyr jjir && git -C zephyr checkout --detach FETCH_HEAD
git -C modules/crypto/mbedtls fetch $F/mbedtls jjir && git -C modules/crypto/mbedtls checkout --detach FETCH_HEAD
```

Check: `git -C zephyr log -1` shows a `jjir:` commit, and
`modules/crypto/mbedtls/include/mbedtls/build_info.h` says 3.6.8.

The local clones are partial, so GitHub holds a snapshot of the base with our
commits on top (branch `jjir-push` locally): same files, other commit ids.

## What the Zephyr fork adds

CVE-2025-12890 and CVE-2026-2411, -7403, -10653, -10685, -11742, -12236, -12634,
-19739, -19740, -85034, -87040 (remote, no pairing needed), -93672, -112926.
Each commit message names the upstream commit. Three commits are more than a backport:

- `27b56955d63` (upstream follow-up): the CVE-2026-7403 fix alone drops the
  "sent" callbacks of queued packets on a disconnect.
- net_buf / GATT hardening: no decrement of a zero reference count; one peer
  below the security level no longer stops a notification to the others.
- `BT_LONG_WQ_STACK_SIZE` 2048 when the AES tables are in RAM.

Advisories for features that are off here (EATT, ISO, classic, extended
advertising, dynamic L2CAP channels, signing) were left out. Re-check them
before turning such a feature on.

## AES tables in RAM need stack (2026-12-24)

`CONFIG_MBEDTLS_AES_ROM_TABLES=n` (CVE-2026-115492) makes the first AES use build
its tables with 576 bytes of stack. At boot that is the main thread
(settings_load -> GATT database hash). With ZMK's 1024 bytes it overflowed and the
half died 0.38 s after start, before Bluetooth: no USB log, only "NOT connected,
connects=0" in `zmk-battery --diag`. Hence `CONFIG_MAIN_STACK_SIZE=2048`.
Keep these two settings together.

## When ZMK or an advisory moves

1. ZMK moves its Zephyr: `git fetch zmk` in the local clone, rebase `jjir` onto
   the new head, drop commits that are already in it.
2. New advisories: compare Zephyr's and Mbed TLS's lists with what is compiled.
3. Build all three boards into new build directories; keep the running `.uf2`s.
4. Flash ONE half first and check it with `zmk-battery --diag`, then the other
   half, then the XIAO. Flash by USB serial: left `BE0E7B66AAE8E06B`, right
   `62B8E72A15353F88` (controllers of 2026-11-30).

Firmware from before this change: `~/Documents/zmk-workspace/fw-backup-2026-12-14-running/`.
