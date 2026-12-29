# AGENTS.md - omnimsg development guide

This file records the durable project rules so that development can be
resumed in a new session. Status and history live in
`docs/development.md`; the wire protocol lives in `docs/protocol.md`.

## Purpose

Omni Messenger (omnimsg) is a serverless, cross-platform LAN messenger
inspired by IP Messenger. No dedicated server, no account registration.
Chat and file transfer between modern PCs and retro PCs on the same LAN.
Protocol compatibility with IP Messenger is NOT required.

## Target platforms (all first-class, including X68000)

| Platform | CPU | Endian | Toolchain |
|---|---|---|---|
| Windows | x86/x64 | little | CMake / Winsock2 |
| macOS | x86-64 | little | CMake / POSIX sockets |
| Ubuntu | x86-64 | little | CMake / POSIX sockets |
| X68000 | Motorola 68000 | big | elf2x68k / libsocket / Human68k |

Do not design in a way that blocks future Apple Silicon or other CPUs.

## Constraints and coding rules

- Language: C, C99 baseline. Single-threaded event loop only;
  no multithreading.
- Share as much C source as possible across platforms. Keep `#ifdef`
  in the application code to a minimum; platform differences belong in
  the compat layer (`src/net_compat.h`, header-only by design;
  `net_compat.c` was removed on purpose - do not reintroduce it).
- Few external dependencies. Respect X68000 CPU speed and memory.
- Console application for now. UI text, help, comments, README and
  docs are in English.
- Text on the wire (nicknames, chat, file names) is Shift_JIS; the
  X68000 and Japanese Windows consoles use it natively, POSIX hosts
  convert to/from the UTF-8 terminal in `src/net_compat.h`. Field
  splitting and file-name handling must be Shift_JIS aware
  (`src/sjis.h`): 0x5C and 0x7C can be trail bytes, never treat
  them as separators byte-wise.
- Out of scope for now: DM, encryption.
- GUI (decided 2026-11-27): one FLTK 1.3-series frontend
  (`src/gui_fltk.cpp`) shared by Windows / macOS / Ubuntu /
  NetBSD-x68k, an SX-Window native frontend (`src/gui_sx.c`) for
  X68000, and the console frontend (`src/omnimsg.c`) stays. All
  frontends sit on the screen-less core (`src/omni_core.c`); the
  console frontend is the behavioral reference. Per-OS Japanese
  font names are required in FLTK (its default font cannot render
  Japanese): Yu Gothic UI (Windows), Hiragino Sans (macOS),
  Noto Sans CJK JP (Linux).
- No router traversal / NAT traversal. Same LAN only.

## Design decisions

- When an implementation choice needs judgment (protocol behaviour,
  ordering, timeouts, UI behaviour), consult IP Messenger's
  implementation first (https://ipmsg.org/ - H. Shirouzu's IP
  Messenger; sources are public), compare the options against what
  it does, and report the comparison together with the chosen
  design. Protocol compatibility is not required; IP Messenger is
  the reference for design behaviour. (User rule, 2026-11-30.)

## Endianness and alignment (critical)

- Multi-byte integers on the wire are big-endian (network byte order).
- Use fixed-width integer types (`uint32_t` etc.).
- Never send a C struct as-is; never depend on struct padding.
- Never cast a byte buffer to an integer pointer. Use the byte-wise
  helpers in `src/net_serialize.h` (`write_be16/32/64`,
  `read_be16/32/64`). They are alignment-safe on the Motorola 68000.
- File contents are transferred as raw bytes, no endian conversion.
- Files are always opened in binary mode (`"rb"` / `"wb"`).
- A 64-bit file size on the wire does not imply support for files
  larger than the platform/libc limit; document the supported maximum.

## X68000 / libsocket notes (verified from elf2x68k sources)

- Toolchain in the Muse VM: `~/workspace/x68k/m68k-xelf/bin`
  (elf2x68k, gcc 13.5.0, distribution `elf2x68k-Linux-20261004`).
  Generate code for the 68000; do not assume 68020+ instructions.
- libsocket is largely POSIX-like, but the Keisoku Giken TCP/IP driver
  cannot report detailed errors: on error, `errno` is always `EIO`.
  Do not branch on specific errno values on X68000.
- Current libsocket DOES provide: `SO_REUSEADDR`, `SO_BROADCAST`
  (set is a no-op, get always returns 1), `SO_ERROR`, `SO_ACCEPTCONN`,
  `SO_NONBLOCK`, `SO_SOCKLENRECV` / `SO_SOCKLENSEND`, `SOCK_NONBLOCK`,
  `fcntl(O_NONBLOCK)`, and `poll()` - including stdin (CON, via DOS
  _INPOUT peek) and listen sockets (POLLIN when accept() can succeed).
  Socket fds are 128..159. Accepted sockets are always blocking at
  first; switch them to non-blocking explicitly.
  (Source: elf2x68k `README-socket.md`, `src/libx68k/poll.c`,
  `src/libx68k/libsocket/*.c` - check the sources, do not guess.)
- Drivers differ: non-blocking `connect()` does not work with the
  xip.x driver; inetd.x / hinetd.x / joynetd.x / hfsnet are fine.
- Do not use `usleep()` on X68000. Timing uses IOCS _ONTIME
  (1/100 s, TRAP #15, `x68k_ontime_cs()`); the counter wraps, so
  always compute elapsed time with unsigned subtraction.
- If a program exits without closing sockets, libsocket patches the
  DOS exit vectors to close them; do not overwrite those vectors.

## Build

```sh
# Windows / macOS / Ubuntu
cmake -S . -B build && cmake --build build

# X68000 (m68k-xelf-gcc in PATH)
make -f Makefile.x68k        # produces omnimsg.x
```

## Test

```sh
cc -std=c99 -Wall -Wextra -Isrc tests/test_serialize.c -o test_serialize
./test_serialize

cc -std=c99 -Wall -Wextra -Isrc tests/test_sjis.c -o test_sjis
./test_sjis

cc -std=c99 -Wall -Wextra -Isrc tests/test_broadcast.c -o test_broadcast
./test_broadcast

cc -std=c99 -Wall -Wextra -Isrc tests/test_presence.c -o test_presence
./test_presence

cc -std=c99 -Wall -Wextra -Isrc tests/test_self_filter.c -o test_self_filter
./test_self_filter

cc -std=c99 -Wall -Wextra -Isrc tests/test_self_entry.c -o test_self_entry
./test_self_entry

cc -std=c99 -Wall -Wextra -Isrc tests/test_deferred_get.c -o test_deferred_get
./test_deferred_get

cc -std=c99 -Wall -Wextra -Isrc tests/test_recv_name.c -o test_recv_name
./test_recv_name

cc -std=c99 -Wall -Wextra -Isrc tests/test_workdir.c -o test_workdir
./test_workdir

cc -std=c99 -Wall -Wextra -Isrc tests/test_msg_dedupe.c -o test_msg_dedupe
./test_msg_dedupe

# TCP file transfer end-to-end over loopback (run in a scratch dir):
cc -std=c99 -Wall -Wextra -Isrc tests/test_filetransfer.c -o test_filetransfer
./test_filetransfer

# Non-blocking transfer state machine (run in a scratch dir):
cc -std=c99 -Wall -Wextra -Isrc tests/test_transfer_nb.c -o test_transfer_nb
./test_transfer_nb
```

- Distinguish "cross-compile succeeded" from "ran on real hardware".
  Record unverified items as unverified in `docs/development.md`.
- The Muse VM sandbox blocks outbound `sendto()` with EPERM, so UDP
  chat tests cannot run inside the VM; run them on a real LAN host.

## Git

- Commit messages in English, one logical change per commit.
- Do not commit or push unless the user explicitly asks.
