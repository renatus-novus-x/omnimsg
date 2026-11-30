# Development status

Last updated: 2026-11-27

## Current state

- Chat (UDP broadcast, OM1) and file transfer (UDP offer OM2O, TCP
  pull transfer OM2G/OM2D) are implemented.
- Platforms: Windows / macOS / Ubuntu (CMake), X68000 (elf2x68k +
  libsocket, `Makefile.x68k`).
- Single-threaded event loop. POSIX waits with poll() (stdin + UDP +
  TCP listen). X68000: UDP receive via SO_SOCKLENRECV, keyboard via
  IOCS _B_KEYSNS/_B_KEYINP, /send receiver wait via poll() on the
  listen socket. Windows: kbhit/getch keyboard, Sleep() wait
  (WSAPoll cannot wait on console input).

## Source trees merged 2026-11-27

The GitHub repository held Stage 1 (chat only). The newer
file-transfer tree arrived as `omnimsg_filetransfer.zip` (developed
with ChatGPT) together with `platform.h`. The ZIP tree was merged
into the repository, keeping the repository-side fixes made earlier
the same day (project name, Makefile.x68k, validation, stdin fixes).
`platform.h` was checked: its X68000 section provides
trap_ontime_cs() (IOCS _ONTIME via TRAP #15), which is exactly the
implementation omnimsg already uses in x68k_ontime_cs(); the rest of
platform.h targets MSX and is not used here.

## poll() decision

Per the user's instruction, omnimsg follows the CURRENT elf2x68k:
libsocket implements poll() (src/libx68k/poll.c - stdin via DOS
_INPOUT peek, sockets via socklen, listen sockets via trial accept),
and the installed headers define SO_REUSEADDR / SO_BROADCAST /
SO_ACCEPTCONN / SO_NONBLOCK. Older elf2x68k releases did not have
poll(); statements based on that are obsolete.

## Environment (Muse VM)

- Ubuntu host build: gcc + CMake - OK.
- X68000 cross build: elf2x68k at `~/workspace/x68k/m68k-xelf/bin`
  (gcc 13.5.0, elf2x68k-Linux-20261004) - OK.
- Windows cross build: MinGW-w64 in `~/workspace/tools/mingw` - OK.
- macOS build: not available in the VM; GitHub Actions workflow is
  the build route. Unverified here.
- The VM sandbox blocks sendto() with EPERM, so the UDP offer/chat
  exchange cannot run inside the VM. TCP loopback works.

## Changes made 2026-11-27 (repository side, on Stage 1)

- CMake project name `omnimsg_min` -> `omnimsg`; `Makefile` renamed
  to `Makefile.x68k` with header dependencies.
- Port validation (1-65535; 65535 rejected because port+1 would
  overflow) and nickname validation (no `|`, no control chars).
- POSIX stdin lost-line fix; incoming messages redraw the prompt and
  the partially typed line.
- X68000 keyboard: blocking fgets() replaced by IOCS
  _B_KEYSNS/_B_KEYINP non-blocking input.
- `src/net_serialize.h` (byte-wise big-endian helpers) +
  `tests/test_serialize.c`.

## Changes made 2026-11-27 (file-transfer merge)

- Adopted the ZIP tree (offers, /send, /files, /get, TCP serve and
  download) and re-applied all repository-side fixes above.
- TCP headers are now encoded/decoded with net_serialize.h
  (write_be/read_be) instead of htonll()+memcpy() on integer
  variables.
- Issue 3+4 fixed: offers keyed by (host, id) for remote offers;
  local offers keyed separately; a looped-back own offer no longer
  duplicates or overwrites the local entry.
- Issue 5+19 fixed: the TCP listener is ready before any offer is
  sent. X68000 /send now creates+listens first, then offers, then
  waits for one receiver with poll() (60 s timeout) instead of a
  blocking accept(). Non-X68000 /send refuses to offer when the
  standing file server failed to start.
- Issue 6+7 fixed: file size measurement distinguishes "cannot open"
  from a legitimate 0-byte file; zero-byte transfers work (tested).
- Issue 8+9+10 fixed: fwrite()/fclose() results are checked;
  downloads go to a temporary file and are renamed on success,
  deleted on failure; existing files are never overwritten
  (`.1`, `.2`, ... suffixes).
- Issue 12 fixed: `MAX_PATH` renamed to `OM_MAX_PATH`.
- Issue 13 (partially): sock_send_all/sock_recv_all already handle
  partial TCP I/O for headers and file serving; download data loop
  checks every fwrite().
- Issue 14 fixed (POSIX): SIGPIPE is ignored so a disconnected peer
  cannot kill the process.
- Issue 16 (partially): offer packets are strictly validated
  (digits-only numeric fields, port 1-65535, nonzero id, no control
  characters in names); nicknames are validated at startup.
- Issue 17 fixed: the receiver rejects a TCP response whose size
  differs from the UDP offer (tested).
- Issue 11 (partially): local offer paths longer than OM_MAX_PATH
  (260) are rejected explicitly instead of being silently truncated.

## Test results 2026-11-27

- Builds: Ubuntu, X68000 (omnimsg.x = 95,624 bytes), Windows cross -
  all success, no warnings (-Wall -Wextra, plus -Wpedantic on host).
- test_serialize: all passed.
- test_filetransfer (new, TCP loopback, fork serve/download):
  all passed - 0-byte, 1 KiB, 64 KiB, 1 MiB files byte-identical
  (SHA-256 checked for 64 KiB and 1 MiB), repeat download saved as
  `.1` without overwriting, size-mismatch response rejected with no
  output file left behind.
- Interactive stdin (piped): multi-line input, /files, /quit all
  processed; exit 0. Argument validation cases pass.
- NOT run: two-process UDP chat/offer exchange (VM blocks sendto),
  X68000 runtime (needs a TCP/IP driver environment: hfsnet on
  ix68k/XEiJ or real hardware), Windows/macOS runtime.

## Real-machine verification 2026-11-27 (SSH)

Done over SSH (Tailscale) from the Muse VM:

- Windows PC (DESKTOP-KC4KPMK, LAN 192.168.11.15): source copied to
  `E:\work\omnimsg`, built with CMake + Visual Studio 2022 (MSVC) -
  success, `omnimsg.exe` produced.
- Intel Mac mini (A1993, macOS 14.8.7, LAN 192.168.11.8): no CMake
  installed, built directly with cc - success after one real fix:
  **macOS `<sys/_endian.h>` defines htonll/ntohll as macros**, which
  broke the same-named helpers in net_compat.h. Renamed to
  omni_hton64/omni_ntoh64. test_serialize and test_filetransfer
  both pass on macOS.
- Packet-level interop proven: the Windows exe's broadcast chat
  packet (`OM1|Win|probe24299`) was received intact by a listener on
  the Mac, and the Mac binary's broadcast packet
  (`OM1|Mac|reuseport check`) was received intact by a listener on
  the Mac. Send paths and wire format are correct on both.
- BUT full app-to-app LAN chat/file exchange is currently blocked by
  the OS application firewalls on BOTH machines: the macOS firewall
  is enabled and the newly built (ad-hoc signed) omnimsg is not an
  allowed app, so LAN-interface packets are dropped before delivery
  (loopback delivery works; a pre-allowed process - Python -
  receives LAN broadcasts fine). The same symptom on Windows
  (inbound to the new exe not delivered). Allowing omnimsg in each
  firewall is a one-time GUI action for the user; after that, rerun
  the Win<->Mac chat and file-transfer tests.
- Side observation: on the Mac, UDP port 24250 was already bound by
  an unidentified process not visible without sudo (an earlier
  firewall list entry also shows the Stage 1 bin/macos/omnimsg was
  once allowed). Tests above used port 24300 to avoid the conflict.
  Note: omnimsg binds its UDP port even for --send, so a same-port
  listener on the same machine must use SO_REUSEPORT to coexist.
- The Muse VM itself cannot join LAN tests: the sandbox blocks
  sendto() with EPERM (VM<->Win/Mac UDP is impossible from the VM
  side regardless of firewalls).

## Update 2026-11-27 (later): firewall allow + first LAN success

- The user allowed `~/omnimsg-test/omnimsg` in the macOS firewall.
  With a fresh instance on a fresh port (24500; see the phantom
  socket note below), **Windows -> Mac app-to-app chat succeeded**:
  `[192.168.11.15] Win: hello mac after allow` appeared in the Mac
  log. The earlier failures were the firewall, as diagnosed.
- Mac socket oddity: netstat showed UDP 24250/24300 sockets owned by
  PIDs that no longer exist in ps and cannot be killed (stale
  entries from earlier detached test instances); binding 24250 kept
  failing with EADDRINUSE. Tests moved to fresh ports to avoid it.
- Windows firewall: no application rule for omnimsg.exe existed yet
  (the allow prompt only appears for a desktop-session launch). The
  user was asked to start omnimsg.exe on the desktop and click
  Allow; Mac->Win chat and file-transfer tests follow after that.
- X68000 stage prepared on the Windows PC: XEiJ boots from
  `elf2x68k-dev\HFS`; the fresh omnimsg.x and TESTFILE.BIN (5000
  bytes) were copied into that folder, and hfsnethost.py was started
  over SSH watching `HFS\hfsnet` (guest driver polling observed in
  the host log). Waiting for the user to run OMNIMSG.X in the guest.

## Update 2026-11-27 (later 2): LAN interop fully verified + Windows serve bug fixed

- The user allowed omnimsg on the Windows desktop too. Note: the
  allow rule was created for the repo clone's
  `Documents\GitHub\renatus-novus-x\omnimsg\build\release\omnimsg.exe`
  (TCP+UDP, Private+Public), so tests ran that path with the fresh
  build copied over it (old exe backed up as .stage1.bak).
- **Chat Win<->Mac: both directions verified** on the LAN
  (port 24500): `[192.168.11.15] Win: hello mac after allow` on the
  Mac, `[192.168.11.8] Mac: mac to win final check` on Windows.
- **File transfer Mac->Win verified**: /send on the Mac, /get on
  Windows (keyboard driven through a ConPTY SSH session),
  recv_macfile.bin SHA-256 matches the original (6c0d207f...).
- **File transfer Win->Mac initially FAILED and exposed a real
  Windows-only bug**: the Mac connected to the Windows TCP server,
  the server accepted, then dropped the connection without sending
  the response header ("response header recv failed"). Cause: on
  Winsock, accept() returns a socket that inherits the listening
  socket's non-blocking state (POSIX does not), so the blocking
  sock_recv_all()/sock_send_all() failed at once with
  WSAEWOULDBLOCK. Fix: new `sock_set_block()` in net_compat.h,
  called on every accepted socket before serve_file_once(). After
  the fix, **Win->Mac transfer verified**: recv_winfile.bin SHA-256
  matches the original (131ca2e0...). All builds re-verified
  warning-free (Ubuntu, X68000, Windows MSVC), test_filetransfer
  still passes.
- The X68000 build in the Windows PC's XEiJ HFS folder was refreshed
  with the fixed build (on libsocket, accepted sockets are always
  blocking, so the bug did not apply there).

## Update 2026-11-27 (later 3): X68000 runtime verification on the Muse VM (ix68k + hfsnet)

The user's XEiJ attempt failed with `socket() failed: I/O error`.
Root cause found first: the hfsnethost.py process started earlier on
the Windows PC had died (its pid no longer existed), so the guest
driver had no host to create sockets on. Not an omnimsg problem.

The user then asked for a Muse VM test instead. Setup: ix68k on the
VM (Xvfb :93, HOSTDRV share = guest D:), hfsnet guest 0.6.0 resident
with `HFSNET.X D:\TCPPACK`, hfsnethost.py on the VM watching
share/TCPPACK, guest driven by xdotool (driver script:
ix68k/runtime/work/omnimsg-drive.py). Verified on the guest:

- Startup: banner, UDP socket + bind, keyboard input via IOCS
  _B_KEYSNS/_B_KEYINP, clean exit via /quit ("Bye." -> DOS prompt).
- /send TESTFILE.BIN (5000 bytes): TCP listener up through hfsnet,
  a host-side OM2 client (ix68k/runtime/work/om2client.py) connected,
  sent OM2G, and received the file with **SHA-256 identical** to the
  original (34398b85...). Guest printed "connected: 127.0.0.1" and
  "file transfer done".
- A first /send against a port already used on the host failed
  cleanly with "[error] bind failed" and returned to the prompt.

Real bug found and fixed during this test - **a failed UDP send hung
the whole application on X68000**: the VM sandbox blocks every
outbound sendto() with EPERM, so the hfsnet host failed every guest
SEND request. With a blocking UDP socket, elf2x68k libsocket's
sendto() retries forever on such an error (its
__socket_handle_send_result() returns "retry" for any socket state
other than SYN RECEIVED; that retry exists for a TCP handshake race,
but for UDP it never terminates). One chat message produced 4,721+
retried SEND requests and the UI froze inside sendto(). Root cause
on our side: net_compat.h's human68k sock_set_nonblock() was a no-op,
so the socket stayed blocking. Fix: it now really sets SO_NONBLOCK
(mirroring sock_set_block()). After the fix, the same failing send
makes exactly 1 SEND request, returns an error, and the app stays
responsive. This also matters on real hardware: if the hfsnet host
PC goes away mid-session, a chat send would previously hang the
guest application forever. All builds re-verified warning-free
(Ubuntu, MinGW cross, X68000), test_filetransfer still passes.

Still unverified for X68000 (unchanged): actual UDP datagram
delivery (impossible inside the VM sandbox - all sendto() is EPERM;
needs the XEiJ retry with a live host, or real hardware), and the
guest-side /get download path (needs a UDP offer first; the TCP
client code is the same as on the verified platforms).

## Update 2026-11-27 (later 4): XEiJ verification on the real LAN - complete

At the user's request, the XEiJ retry was done entirely over SSH,
with no UI operation by the user: hfsnethost.py was restarted as a
scheduled task on the Windows PC, and the XEiJ guest was driven
through the interactive desktop session (a scheduled task with /IT
running a PowerShell driver that focuses the XEiJ window, types
with SendKeys at 200 ms/char, and takes screenshots - the same
bridge pattern as the super-imposer verification). A Windows
omnimsg.exe peer turned out to be unusable this way (SSH ConPTY
sessions die after ~35 s and the exe survived detached since
12:54, silently holding a duplicate SO_REUSEADDR bind on
24250/24251 that swallowed the guest's file connections - it was
found via netstat and killed). Peers were therefore a Mac omnimsg
(chat) and small Python OM2 endpoints on the PC (file transfer).

Verified in the XEiJ guest (hfsnet guest driver 0.5.0, host
hfsnethost.py on the PC, real LAN 192.168.11.0/24):

- Chat: guest broadcasts reach the LAN (host log SEND result=30);
  a Mac omnimsg message was received and displayed by the guest
  ("[192.168.11.8] Mac: hello x68k from mac"); the guest also
  displays its own broadcasts received back. App-level reception
  of the guest's chat by the Mac omnimsg could not be re-checked
  because the Mac binary was rebuilt during the session, which
  invalidated its firewall allowance (macOS treats a rebuilt
  ad-hoc-signed binary as a new app); the wire path itself is the
  same one verified app-to-app between Windows and Mac earlier.
- /send TESTFILE.BIN (5000 bytes): a Python OM2 client downloaded
  it from the guest with **SHA-256 identical** to the original.
- /get: see the bug below; after the fix, the guest downloaded
  winfile.bin (4000 bytes) from a Python OM2 server and the saved
  recv_winfile.bin has **SHA-256 identical** to the original.

Real bug found and fixed - **download file names were invalid on
Human68k**: the receiver created "recv_winfile.bin.part", which
violates the DOS/Human68k filename rules (one dot only, extension
at most 3 characters), so fopen() failed and every /get of a file
with an extension failed on the guest. The naming scheme is now:
final name recv_<base><ext> (unchanged in the common case),
collision names recv_<base>_<n><ext>, temporary name
recv_<base>.prt; on Human68k the base is additionally capped so
"recv_" + base + "_99" fits the 18-character name limit and the
extension is capped at 3 characters. test_filetransfer updated
and passing; all builds warning-free.

## Update 2026-11-27 (later 5): Japanese text support (Shift_JIS)

Direction decided with the user: Japanese support comes before
any GUI work (the Human68k build stays a console application),
and the wire encoding is Shift_JIS, not UTF-8, so the X68000
needs no conversion. UI strings and docs stay in English.

What changed:

- New `src/sjis.h`: byte-level Shift_JIS helpers (lead/trail
  classification, character length, delimiter search and field
  measurement at character boundaries, text validation,
  boundary-safe truncation).
- `src/net_compat.h`: text conversion at the console boundary.
  POSIX hosts convert UTF-8 <-> Shift_JIS with iconv (system C
  library; macOS links libiconv via CMake). Unrepresentable
  characters become '?', one per character. Windows (CP932
  console) and X68000 are pass-through copies.
- `src/omnimsg.c`: chat and offer parsers split fields at
  Shift_JIS character boundaries (a 0x7C trail byte inside a
  nickname or file name is no longer a separator); nickname
  validation runs on the converted wire form; `make_safe_filename`
  and `file_basename` copy 2-byte characters verbatim instead of
  mangling trail bytes that look like '\\' or '|'; the Human68k
  download-name caps truncate at character boundaries; the
  key-by-key input path (Windows / X68000) accepts bytes >= 0x80
  and backspace deletes a whole 2-byte character; offered file
  names are converted local -> wire for the offer packet and the
  OM2D header, and wire -> local on download. Offer parsing also
  got slightly stricter: numeric fields longer than the parse
  buffer are now rejected instead of truncated.
- New `tests/test_sjis.c`: SJIS helpers, both parsers with names
  containing 0x5C / 0x7C trail bytes, file-name handling, and the
  POSIX conversion (round trip, '?' substitution, boundary-safe
  truncation).

Verification so far: Ubuntu CMake build warning-free;
test_sjis, test_serialize, test_filetransfer all pass; X68000
build warning-free (omnimsg.x 97,802 bytes, up from 96,234);
MinGW cross-build clean; nickname validation smoke-tested on
Ubuntu (a Japanese nickname containing '|' is rejected, a plain
Japanese nickname passes). Real-machine and XEiJ verification of
the Japanese paths, plus a new demo video, follow in the same
round.

Verification addendum (same day, evening): the Japanese paths
were verified live on XEiJ (hfsnet 0.6.1) against the Mac and
Windows builds over the home LAN. The guest received a Japanese
chat message from a Mac peer nicknamed in Japanese and displayed
both correctly; a file offered by the Windows build under the
Japanese name (3000 bytes) was downloaded by the guest, saved
under the SJIS-safe name with the Japanese part intact, and its
SHA-256 matched the source. Two environment findings: (1) the
rebuilt Mac binary lost its macOS firewall allowance (its
signature changed), so inbound TCP to the Mac is silently
dropped until the user re-allows it — the download was therefore
served by the Windows build; the Mac build's offer itself was
received and parsed correctly by the guest. (2) On this XEiJ
setup, creating files through an absolute path (a:\hfsnet\...)
fails with a write-protect error while relative paths work, so
the guest hfsnet driver was installed with a relative folder
argument (hfsnet\hfsnet.x hfsnet). A demo video of the session
was recorded (omnimsg-demo-sjis-2026-11-27.mp4).

## Update 2026-11-28: core split, FLTK GUI, SX-Window GUI, presence

- The protocol/transfer logic was split out of `omnimsg.c` into a
  screen-less core (`src/omni_core.c` / `omni_core.h`); frontends
  get chat/offer/notice/progress/peer events through callbacks.
  `src/omnimsg.c` is now the console frontend on the core, with the
  same commands and output formats as before. All three unit tests
  (serialize, sjis, filetransfer over TCP loopback) pass on Ubuntu,
  and the console frontend's behavior is unchanged in a smoke run.
- Presence (OM0) was added; see docs/protocol.md. Peers are also
  learned from OM1/OM2O and expire after 135 s.
- FLTK GUI (`src/gui_fltk.cpp`, FLTK 1.3 API, per-OS Japanese font
  names): builds on Ubuntu, Windows (MinGW cross) and macOS
  (real machine). Run-verified on Ubuntu (window, member list,
  log, offer bar, input). On Windows and macOS the GUI build is
  verified but an interactive run session is still open.
  CMake's find_package(FLTK) does not locate the MinGW cross FLTK;
  the Windows GUI binary was produced with a manual compile (see
  the 2026-11-28 work log in the repository history notes) until
  the CMake detection is fixed.
- NetBSD/x68k: no build or run verification yet (no environment
  available). pkgsrc offers FLTK 1.3.11 (fltk13) and 1.4.5, so the
  1.3 API baseline is expected to apply; treat as unverified.
- SX-Window GUI (`src/gui_sx.c`, built with elf2x68k-sx +
  `-lsocket`, output `omnimsg-sx.x`): run-verified on Mac ix68k
  under SX-Window 3.1 with hfsnet 0.6.1 resident. Bidirectional
  chat and bidirectional file transfer against the Human68k
  console build were verified end to end (received file contents
  byte-identical), including hands-off receive: the window updates
  itself when a packet arrives with no user input.
  SX implementation notes (all three were real bugs found by this
  verification):
  - The event mask must include EM_IDLE; without it the task only
    wakes for input events and network polling stalls.
  - With idle events flowing, E_UPDATE can be starved and
    WMUpdate() needs a genuine update event; when a core callback
    changes the UI, the frontend now repaints directly with
    drawGraph() (the dev kit's alarm sample draws from its idle
    handler the same way).
  - GMDrawStrZ does not erase the background; the members and
    status lines are erased with GMFillRect before drawing, or a
    shorter new string leaves glyphs of the old one behind.
  - Typing still needs a click to activate the window first
    (SX-Window specification).
- Verification environment notes (Mac, 2026-11-28):
  - Two ix68k guests on one Mac share the host's UDP port via
    SO_REUSEPORT, and macOS then delivers broadcasts
    asymmetrically (an unknown older socket on port 24250 is also
    present). For the SX <-> Human run, the two hfsnet host
    processes were given a loopback relay for broadcast packets
    (test scaffolding only, not part of hfsnet or omnimsg); on a
    real LAN each machine has its own stack and this does not
    apply. Same-host runs also duplicate every packet (each guest
    sees each packet 2-3 times).
  - Freshly built C binaries on the Mac received no UDP at all in
    SSH-launched tests (Python receivers worked), including the
    previously LAN-verified binary at its firewall-allowed path;
    judged a macOS firewall/session environment issue, not a code
    regression (the receive path is unchanged and TX was proven).
    Retest from a GUI session or after re-allowing the apps.
  - Booting SX-Window from floppy needs HOSTDRV.SYS in CONFIG.SYS
    for the host drive, and the SX desktop rewrites SYSDTOP.SX,
    dropping a hand-injected startup PROGRAM line after first use.

## Known issues / next steps

1. X68000 verification on real hardware (X68000 XVI / Z) is still
   open; emulator verification (ix68k + XEiJ) is complete.
2. Verify the X68000 build at runtime: chat, keyboard path, and the
   poll()-based /send wait, on ix68k/XEiJ with hfsnet or hardware.
   (XEiJ on the Windows PC is a GUI app and cannot be driven over
   SSH; this needs the user's desktop session or real hardware.)
3. Offer expiry (issue 15) is not implemented yet: offers stay until
   the program exits. Add timestamps using the platform tick.
4. File transfer is still one-at-a-time and the serving side handles
   one request per event-loop pass; a full transfer state machine
   (docs/protocol.md states) is future work.
5. During a long download, chat receive pauses (blocking download).
   Chunked, state-machine transfer would fix this; see roadmap
   Phase 3 in the handover.
6. Run test_serialize and test_filetransfer on a big-endian host.
7. macOS runtime verification.
8. Japanese input on the X68000 depends on the environment's
   front-end processor: the app accepts Shift_JIS bytes from the
   keyboard path and displays received Japanese natively, but
   the emulator bridges used for verification can only type
   ASCII, so guest-typed Japanese is covered by unit tests
   rather than emulator typing.

### Follow-up 2026-11-28 (afternoon): Windows console code page

User report: Japanese garbled in the Windows and macOS console
builds from the 2026-11-28 zips. Investigation: the macOS build's
conversion was verified byte-exact on the Mac (a sniffed OM1 packet
for a Japanese line was correct Shift_JIS), so the macOS garbling
was incoming data that had already been corrupted at the source.
Root cause on Windows: the core treats the Windows console as code
page 932 and does no conversion, but Windows Terminal / PowerShell 7
default the console to UTF-8, so both printed output and _getch()
input were UTF-8 bytes handled as Shift_JIS. Fix: the console
frontend (src/omnimsg.c) now calls SetConsoleOutputCP(932) and
SetConsoleCP(932) at startup on Windows. Windows zip rebuilt;
macOS zip unchanged. (Still uncommitted, like the rest of the UI
work.)

### Follow-up 2026-11-28 (evening): Windows console input path

User report with screenshot: Mac -> Windows displayed fine after
the code page fix, but text typed on Windows still arrived garbled
(repeated/mangled glyphs). Root cause: the Windows console input
used _kbhit()/_getch() byte input; in Windows Terminal, IME-
committed Japanese is delivered as Unicode and the byte-wise read
mangles it. Fix: Windows input now uses _getwch() (UTF-16 code
units, code-page independent), echoes with _putwch(), and converts
each completed character to Shift_JIS with WideCharToMultiByte(932)
into the shared line buffer; surrogate pairs and function-key scan
codes are handled, backspace removes one whole Shift_JIS character.
The byte input_feed_char() now serves only the X68000 path.
Verified on the real Windows PC (interactive session, paste of a
Japanese line): the sniffed broadcast packet was exactly
"OM1|wintest|" + Shift_JIS for the typed line, the local echo and
the self-received line displayed correctly. Windows zip rebuilt
again. (Still uncommitted.)

Follow-up (2026-11-28, later): Windows -> Mac delivery failed
in the user's retest while Mac -> Windows and Windows ->
Windows worked. Cause: the freshly built Mac binaries lost
their macOS firewall allowance (allowances are tied to the
binary), so the Mac silently dropped all inbound UDP. The
user was given the re-allow steps; the zips carry the same
warning in README-MACOS.txt.

Follow-up (2026-11-28, later): the default nickname is now
the machine's host name instead of a user account name (the
FLTK frontend previously defaulted to $USER, so peers showed
up as e.g. "nobuo"). omni_core_init() resolves a NULL nick
via a new default_nick(): GetComputerNameA on Windows,
gethostname() elsewhere (first label only, truncated to 24
local bytes); a default that fails validation falls back to
"anon" instead of failing init. X68000 has no host name and
keeps "anon" (the SX frontend uses its own "sx68k"). The
console frontend now passes NULL and prints
omni_core_my_nick() in the banner. Verified on the real
Windows PC: without --nick, OM0/OM1 went out as
"DESKTOP-KC4KPMK". Both zips rebuilt.

Follow-up (2026-11-28, night): X68000 default nicks are now
unique per machine. The console build defines OMNI_NICK_OS=
"Human68k" (Makefile.x68k), the SX build "SX-Window"
(sx/build_sx.sh), and omni_core_init() appends "(<local IP>)"
to a default X68000 nick, e.g. "Human68k(192.168.11.20)".
The IP is probed with a throwaway UDP socket (connect to the
broadcast destination + getsockname); any failure keeps the
plain OS name. The SX frontend now passes NULL instead of
the hardcoded "sx68k". Both X68000 builds are warning-free;
guest runtime verification is still outstanding (the VM's
ix68k was busy with the NetBSD install).

Mac mixed-text report ("from ringo" arrived as "fr" +
ringo): investigated the same night. The shipped conversion
code was exercised directly on macOS both ways and is exact;
piped input and PTY byte-by-byte typed input both put the
complete correct Shift_JIS packet on the wire, with both the
current and the 2026-11-28 morning Mac binaries. The loss
could not be reproduced outside the user's own Terminal +
IME session; pending the user's check of what the Windows
peer displayed for the same line (splits send-side vs
receive-side).

## pix68k test images (2026-11-28 evening)

Two bootable FD images were prepared for testing under pix68k
(Neptune-X NE2000 emulation; guest stack is ether_ne.sys +
TCPPACK inetd, not hfsnet, since pix68k has no HOSTDRV):

- omni-human.xdf: Human68k 3.02 FD + ETHER_NE.SYS in CONFIG.SYS
  + TCPPACK (INETD.X, IFCONFIG.X, PING.X, ETC) + current
  OMNIMSG.X. AUTOEXEC.BAT starts INETD, sets 192.168.11.21/24,
  then runs OMNIMSG.X. BASIC2 and INETDCON.X were dropped to
  fit the 2HD capacity.
- omni-sx.xdf: based on the verified SX-Window 3.1 FD
  (SYSDTOP.SX auto-launches the root SKELETON.X, replaced with
  the current omnimsg-sx.x) + ETHER_NE.SYS + TCPPACK (INETD.X,
  IFCONFIG.X, ETC). AUTOEXEC.BAT starts INETD, sets
  192.168.11.22/24, then starts SXWIN.X. The HD format utility
  and FLOAT2.X/HOSTDRV.SYS were dropped to fit; the CONFIG.SYS
  HOSTDRV.SYS line was removed (no HOSTDRV under pix68k).

Both images are fsck-clean. Delivered as
omnimsg-pix68k-test-2026-11-28.zip with a README (pix68k.cfg:
neptune=on, neptune_link=pcap:<iface> on host builds or eth on
baremetal, distinct neptune_mac per guest). Guest runtime
under pix68k is not yet verified. Build staging is kept in
~/workspace/x68k/omnimsg-pix68k/.

## SX frontend display fixes (2026-11-28 late)

Watching a live ix68k session, the user spotted two defects in
gui_sx.c, both fixed the same evening (build 98,426 bytes,
md5 cdae5afb732f99944efd3040fc5651aa; the pix68k SX image and
the test zip were updated with it):

- Log scroll ghosting: drawGraph never erased the log band.
  Appending at the bottom hid this, but once the log filled and
  scrolled, every row kept its previous text under the new one,
  producing doubled overlapping lines. drawGraph now fills the
  log band (y 36..236) along with the members/status bands,
  which were also widened (2..36 and 236..264).
- Input text position: the input string was drawn at
  WIN_V-19, which put it on the input frame's bottom edge with
  the lower half outside the frame. The draw point behaves
  like the top of the glyph box; it is now WIN_V-32, inside
  the frame (262..288).

Also reported the same evening: downloading the Human68k
guest's offered file from the Windows GUI failed ("connecting
to 192.168.11.8:24251 ... connect failed") in the two-guests-
behind-one-Mac relay rig. Investigated and resolved the same
night: the cause was omnimsg's by-design one-shot serve. The
Human guest offered payload.txt, the SX guest downloaded it
first (serve completed, listener closed), and the Windows Get
came after that, when nothing was listening on 24251 anymore.
A controlled re-test confirmed that during a fresh offer's
serve window exactly one listener exists (the offering
guest's relay host) and that an external TCP connect to it
succeeds and reaches the guest. Not a code bug and not a
relay port collision; a downloader must Get while the offer
is still unserved, or the sender must re-offer.

## pix68k session findings (2026-11-28 night)

- Image bug found by the pix68k video session: both FD images
  shipped with a CONFIG.SYS lacking a PROCESS line, so INETD.X
  failed to stay resident ("thread creation failed") and
  omnimsg died at startup with "socket() failed: Function not
  implemented". This was the user's "the Human one does not
  run" report. The known-good pixping CONFIG.SYS has
  "PROCESS = 32 10 100"; the images were built from the stock
  HUMAN302 CONFIG instead. Fixed in both images (delivered
  files updated in place; omni-human.xdf md5
  80bab0e9955dff8a1ca72df5f2265f6e, omni-sx.xdf md5
  c32569f0ba31063d6fd00e2acdd444e4, test zip rebuilt). After
  the fix the Human guest boots fully under pix68k (INETD
  resident, omnimsg up). The SX image's guest boot after the
  fix is not yet re-verified (an FD-error dialog was seen on
  the Windows pix68k before the fix, not yet re-tested).
- Windows-hosted pix68k guest is not viable for omnimsg:
  unicast guest<->host works (ping 360+ replies), but the
  guest's broadcasts never reach the Windows host's apps
  (Npcap injection through the Hyper-V external vSwitch does
  not loop broadcasts back to the host stack), and omnimsg
  discovery/chat is broadcast-only. The guest also crashed
  twice around omnimsg network activity (bus/address error,
  trigger not isolated; moot given the broadcast block).
- Mac-hosted pix68k is the remaining route for the videos
  (both guests on the Mac with distinct Neptune MACs, Windows
  GUI as the only peer, broadcasts over the real LAN switch).
  Blocked on two user actions: approving the copy of the
  fixed images to the Mac (two attempts timed out), and the
  macOS TCC Automation consent for Terminal -> System Events
  (needed for guest keyboard automation; screen capture
  already works). Neither pix68k video has been produced yet,
  and the SX display fixes are still visually unverified.

## SX guest on pix68k: $FE00 boot failure — investigation (2026-11-29)

- Symptom: the fixed omni-sx.xdf on the Mac pix68k fails
  deterministically at boot: after the SX desktop dither draws,
  a Human68k error dialog "error ($FE00)" (SR=$0000,
  PC=$00171C3C) appears, at SXWIN.X startup or the SYSDTOP.SX
  auto-launch of SKELETON.X. Two consecutive boots, same PC.
- Image integrity (VM-side, hu68disk): fsck reports 0 problems
  (the earlier direct FAT12 edit did not corrupt the image).
  /SKELETON.X extracted from the image is 98,426 bytes, md5
  cdae5afb732f99944efd3040fc5651aa — byte-identical to the
  built display-fix binary. CONFIG.SYS does contain
  "PROCESS = 32 10 100", so this is not the INETD-residency
  bug. Image corruption is ruled out.
- ix68k cross-check (2026-11-29, Mac, separate ix68k instance,
  omni-a9.xdf whose /SKELETON.X is the same display-fix build,
  md5 verified): the guest boots cleanly — SX desktop up, the
  "omnimsg SX" window drawn, members line shows
  "SX-Window(192.168.11.8)", status "online - type a message,
  Enter to send", input cursor inside the input frame, no
  error dialog; screen byte-identical 40 s later and the core
  kept polling its socket through the hfsnet host. So the
  display-fix build itself is good, and the input-frame half
  of the display fixes is visually confirmed on ix68k. The
  scroll-ghosting half still needs a filled log to confirm.
- Conclusion so far: the failure is specific to the pix68k
  environment (the INETD.X + ETHER_NE.SYS resident stack under
  SX, or a pix68k-vs-ix68k emulation difference), not the
  build and not the image. Variant boots on pix68k (previous
  build / no network stack / trivial SX app) are the next
  step to separate those two.

### Variant boots: the network stack is exonerated (2026-11-29)

Method: pix68k's CI mode on the Mac (SDL_VIDEODRIVER=dummy,
--frames N --no-wait --write-back --screenshot out.ppm) —
no Terminal windows, no GUI session needed. A canary SX task
(elf2x68k-sx, 40,292 bytes) whose main() creates A:\CANARY.TXT
and then idles in TSEventAvail was built and swapped in as
SKELETON.X on copies of omni-sx.xdf. Write-back was first
proven with a positive control (a Human68k image whose
AUTOEXEC writes WBTEST.TXT: the file appeared in the image
after a headless run), so a missing CANARY.TXT really means
the task never ran. Evidence (screenshots, image copies) is
in ~/workspace/omnivid-work/c123/.

- C1 (canary, NO network: AUTOEXEC without INETD/IFCONFIG,
  CONFIG.SYS without the ETHER_NE.SYS line): still fails —
  $FE00 dialog over the SX desktop dither, PC=$000E29EC, and
  no CANARY.TXT. The failure happens with no network stack
  resident at all.
- C2 (canary, network exactly as delivered): also fails —
  $FE00 at PC=$00171C3C, the identical PC as the original
  omnimsg-sx failure, and no CANARY.TXT. A minimal unrelated
  SX task reproduces the original crash signature, so the
  crash site is in shared SX startup / task-launch code, not
  in the application.
- Conclusion: suspect (b) is ruled out. This is (d):
  SX-Window's startup / first-task launch is broken on
  pix68k v0.2.5 regardless of the network stack and
  regardless of which SX task is launched. The crash PC
  varies with configuration ($000E29EC without the network
  stack, $00171C3C with it), which fits a failure inside the
  SX kernel path whose memory layout shifts. omnimsg itself
  is not involved; SX work on pix68k is blocked until the
  emulator side is understood or fixed. (The Human68k
  console guest works fine on the same pix68k.)

### Root-cause follow-up: narrowed to boot configuration (2026-11-29)

Full notes: ~/workspace/omnivid-work/sx-pix68k-rootcause.md

- Reproduced in the VM (pix68k CI mode, c2.xdf copy): $FE00 at
  PC=$00171C3C, and the screenshot PNG is byte-identical
  (SHA-256) to the Mac run. Both hosts use all-default
  pix68k.cfg. Host-independent and deterministic.
- Neptune device removed entirely (no --neptune): still
  crashes ($FE00, PC=$00168C3C). The emulated NE2000 board is
  exonerated, not just the guest driver.
- SKELETON.X deleted from a copy: still crashes, screenshot
  byte-identical to the original ($FE00, PC=$00171C3C). The
  fault is NOT in launching the auto-started app; it is in
  SXWIN.X startup itself or the SYSDTOP.SX launch, i.e. at or
  before the first task launch.
- Key comparison: SX-Window 3.1 does run on pix68k v0.2.5 —
  the elf2x68k-sx project booted it repeatedly from
  sx-test2.xdf, which is the SAME base FD as omni-sx.xdf
  (identical /SHELL contents, file for file). The remaining
  differing variables are only in boot configuration:
  (1) CONFIG.SYS "PROCESS = 32 10 100" (present in omni-sx,
  absent in the working image), (2) SXWIN started as a
  COMMAND.X child from AUTOEXEC.BAT (omni-sx) vs
  "SHELL = \SHELL\SXWIN.X -@" as the DOS shell itself
  (working image), (3) FLOAT2.X loaded (working) vs absent
  (omni-sx). Single-variable tests in both directions and an
  exception trace in pix68k's CPU core (Cpu::group0 /
  Cpu::exception in src/m68k/m68k.cpp) are the next steps.
- Status: those follow-up runs are paused pending a security
  approval — a scratch copy of the pix68k tree made for
  instrumentation was flagged by an execution-risk check, and
  running/building that content needs the user's explicit
  go-ahead. No further pix68k executions were made after the
  flag; the results above predate it or are read-only
  (text/disk-image) analysis.

### Root cause found: FLOAT2.X is a load-bearing part of SX (2026-11-29, after user approval)

The user approved building/running pix68k for the investigation
on 2026-11-29 09:23 JST. Single-variable variant boots
(pix68k CI mode, copies only) isolated the trigger:

- V-C: sx-test2 + only the PROCESS line added -> boots fine.
  The PROCESS line is exonerated.
- V-A: omni-sx with the PROCESS line removed -> still crashes
  ($FE00, PC=$000EEA3C).
- V-B: omni-sx with SXWIN as SHELL, AUTOEXEC removed -> still
  crashes ($FE00, PC=$000E8CCC). Launch method exonerated.
- V-D: sx-test2 with only the FLOAT2.X DEVICE line removed ->
  crashes ($FE00, PC=$000E8CCC).
- V-F: omni-sx with FLOAT2.X restored (file + DEVICE line;
  INETD.X removed from the copy only to free FD space) ->
  boots, and omnimsg-sx itself comes up (offline mode, since
  INETD was absent in that copy).

Mechanism, from an exception trace added to a scratch build
of pix68k (Cpu::exception / Cpu::group0 in src/m68k/m68k.cpp;
note the 68000 model runs on the plain Cpu core, not Cpu020):
the whole boot contains exactly ONE Line-F event with a
non-IOCS opcode — user mode, PC=$000D8CCC (delivered-config
layout: dialog PC $000E8CCC), opcode $FE0D, D0=1. The 32 bytes
around it match, byte for byte, a libsxc FE-function stub in
SHELL/HENWIN.X at file offset $1CC0 ($FE0D followed by RTS).
Per the SX library's FEFUNC.H, $FE0D is __SRAND — HENWIN.X
(auto-started by SXWIN at desktop startup) calls srand(1)
during initialisation. The FE function set ($FE00-…, integer
helpers, conversions, double-precision math) is dispatched
through the Line-F vector and is implemented by the resident
FLOAT2.X driver. With FLOAT2.X installed, the same traced run
shows the identical $FE0D call being serviced and the boot
completing. Without it, the call reaches the default handler
and Human68k raises the fatal $FE00 dialog. (The four group0
bus errors in the trace are early IPL ROM probes, present in
every boot; the earlier area-set hypothesis is refuted.)

Conclusion: this is an image-side problem, not a pix68k
defect. pix68k's behaviour is hardware-faithful — a real
68000 X68000 without a 68881 raises the same Line-F exception,
and FLOAT2.X is a stock, required component of the
SX-Window 3.1 system disk (it was deleted from the omni image
to save FD space). No upstream bug report is warranted.
ix68k tolerates the FLOAT2-less image (observed); why it
absorbs the unprovided FE call was not determined (ix68k is
distributed as a binary only). A fixed SX image must restore
FLOAT2.X (22,104 B + the DEVICE line); the delivered FD has
only 7,168 B free, so ~15 KB must be freed or the SX
environment must move to an HD image — that choice is open.
The PROCESS line can stay (INETD residency is unaffected).

### Fixed SX environment as a bootable HD image (2026-11-29)

The user chose the HD route, so the SX environment was rebuilt
as a bootable SASI HD image with nothing deleted:

- Deliverable: `omni-sx-hd.hdf` (20 MB SASI HDF, md5
  21743e17f95f3e1c06198d7a69320ca4) in
  `~/workspace/your_files/x68k/omnimsg/` and in the pix68k
  staging folder. SASI HDF is the format pix68k's own docs
  bless for a bootable HD (`-h`); the SCSI HDS route would
  need the external SCSI board ROM, which is not at hand.
  hu68disk cannot edit SASI HDFs (it crashes on the partition
  table), so the image was built with pix68k's own
  `tools/make_sasi_hdf.py` machinery.
- Build recipe (script:
  `~/workspace/x68k/omni-hd-work/build_sx_hd.py`): the disk
  IPL and partition IPL are taken from `BIN\FORMAT.X` inside
  the stock Human68k 3.02 disk (HUMAN302.XDF), exactly as
  make_sasi_hdf.py does. The file tree is the delivered
  omni-sx.xdf verbatim, with only two changes: `/SYS/FLOAT2.X`
  restored from sx-test2.xdf, and CONFIG.SYS replaced by the
  FD config plus one line, `DEVICE = \SYS\FLOAT2.X`, inserted
  between the FDDEVICE.X and ETHER_NE.SYS lines (the "V-F"
  config already proven on the FD). ASK68K.SYS, TCPPACK,
  INETD.X and `PROCESS = 32 10 100` all stay. AUTOEXEC.BAT,
  SYSDTOP.SX and SKELETON.X (omnimsg-sx.x, md5
  cdae5afb732f99944efd3040fc5651aa) are the FD versions
  unchanged: the HD boots as drive A:, so their A: paths stay
  valid (the boot screenshot shows the `A>` prompt).
- Verification (pix68k CI mode, VM and Mac builds, screenshots
  byte-identical): the console phase runs clean — `Command
  version 3.00`, `A>ECHO OFF`, the TCP/IP Driver 1.20 banner
  from INETD.X, no error; the SX desktop comes up; the
  omnimsg-sx window opens with the status line "online - type
  a message, Enter to send". No $FE00 anywhere. The boot is
  fast: the desktop is complete by ~900 frames.
- How to attach it in pix68k: `hd0=` / `-h omni-sx-hd.hdf`
  (SASI ID 0), no FD needed; `neptune=on`,
  `neptune_mac=02:68:6b:00:00:22`, `neptune_link=pcap:<iface>`
  on a host build (`eth` on baremetal). The guest configures
  itself as 192.168.11.22/24 from AUTOEXEC.BAT.
- Network leg (Mac pix68k, pcap:en0, tcpdump from SSH): the
  guest's OM0 hello could NOT be observed on the wire, and
  the guest answered none of 45 ARP requests (1/s) while the
  SX desktop idled headless. This is consistent with two
  already-known behaviours, not with an image defect: (1)
  guest broadcast-addressed UDP sends under pix68k + INETD
  produce no frames at all (established 2026-11-29 with the
  Human guest; directed sends work), so the broadcast OM0
  never reaches the wire; (2) INETD packet servicing is
  driven by application polling, and the SX task only polls
  when SX delivers events — with no input in CI mode it
  never services inbound traffic either. The identical
  AUTOEXEC/INETD/IFCONFIG path is proven on the wire with
  the Human guest on the same Mac and pix68k, and this SX
  guest's core comes up "online"; on ix68k the same SX build
  exchanged chats and files. Interactive use (real mouse /
  keyboard input, as on the ix68k rig) is the condition under
  which this guest is network-active. The members line in
  headless runs therefore stays "(none)".

## pix68k broadcast probe + ix68k/hfsnet SX session (2026-11-29 afternoon)

- pix68k broadcast probe (Mac pix68k CI mode, Human guest,
  tcpdump on en0): with the guest's omnimsg started as
  `omnimsg.x --broadcast 192.168.11.255`, its OM0 hellos DO
  reach the wire — tcpdump captured
  `192.168.11.21.24250 > 192.168.11.255.24250: UDP, length 12`
  three times in ~119 s of guest time (init, +45 s, +90 s).
  Combined with the earlier finding (sends to 255.255.255.255
  produce no frames at all, unicast works), the split is:
  the guest stack (TCPPACK INETD.X / ether_ne path) never
  emits the limited broadcast address 255.255.255.255, while
  the subnet-directed broadcast is emitted as a normal L2
  broadcast frame. The pix68k link layer does not drop
  broadcast frames generally. Practical consequence: on
  pix68k, use the subnet broadcast address (or unicast).
- ix68k + hfsnet SX session (two ix68k guests on the Mac,
  hfsnet relay hosts between them; SX guest = omni-a9.xdf
  with the current display-fix build): full session run and
  recorded — members both ways, chat both ways, 12 numbered
  scroll-test lines, file transfer BOTH ways (payload.txt,
  40 bytes; the SX guest's download extracted from its FD
  image and the Human guest's from its HDD image, both
  md5-identical to the source: 9e752c84f810c11eb2dbc55f956fd13a),
  closing lines both ways. Video:
  omnimsg-sx-human-ix68k-2026-11-29.mp4 (side-by-side,
  637 s, real time).
- SX display-fix verification, final: (i) typed text sits
  INSIDE the input frame (pixel-checked zoom: glyphs clear
  of the frame's bottom edge) — fixed confirmed. (ii) after
  the log filled and scrolled through ~40 received lines,
  every log line is single-drawn with a clean background,
  no doubled/ghosted text (pixel-checked zoom) — the scroll
  ghosting fix is confirmed; this was the last unverified
  display fix.
- New cosmetic defect found in gui_sx (not one of the two
  fixes above): after the first send, the input field
  repaints typed text WITHOUT erasing its previous content,
  so later typing overdraws earlier text in the input box
  (visible in the video). The input buffer itself is
  correct — backspaces edit it, a composed test string was
  sent exactly, and /send and /get typed "blind" executed
  correctly; only the input field's painting lacks an
  erase. A transient full-client-area blank redraw was
  also captured once. Fix candidate: erase the input band
  with GMFillRect before drawing, like the log band.
- Rig notes: same-host relay duplication made received
  lines appear 2-3 times on both guests (test scaffolding
  artifact, also present 2026-11-28). Both guests printed a
  transient "recvfrom() failed: No more processes" notice
  once during the session and kept running. Under the load
  of three ix68k instances the guests ran at ~20-40 fps;
  MCP PASTE in large chunks dropped bytes, so guest input
  was typed in 4-character chunks (slowtype.py in the rig).
  One boot subtlety: guest A's FD shows the SX splash in
  the graphics layer while its DOS prompt is already live
  in the text layer — the TEXT BITMAP channel shows the
  prompt; the splash is not a hang.

## SX input fix, peer-keying fix, framed/scrollable layout (2026-11-29 evening)

Four user-reported defects and two layout requests, fixed in one
round (working copy only, no commit/push):

- Input field overstrike (gui_sx.c): after the first send, typed
  text was painted over the previous content because the input
  region never erased. drawGraph now fills the input frame's
  interior (inset by a pixel) with the background colour and
  redraws the frame before drawing the text, like the other
  bands.
- Members entry flapping (omni_core.c, product bug): peer_touch()
  matched peers by source IP only and overwrote the nick on every
  packet. On the ix68k rig both guests' packets carry the relay's
  address (192.168.11.8), so the single table entry's nick flipped
  between the two guests at the 45 s OM0 cadence — on the SX
  screen the Human entry "appeared briefly, then vanished",
  exactly as the user reported from the v1 video. A frame-by-frame
  strip of the old build's members line shows one entry at all
  times, alternating nicks. Fix: peers are keyed by the (IP, nick)
  pair; a different nick from the same IP gets its own slot, and a
  pure refresh of an existing entry fires no callback. Host tests
  (test_sjis, test_filetransfer) still pass.
- Status line overlap (gui_sx.c): the status text (draw y 252,
  erase band reaching 264) sat on the input frame's top edge
  (262). The status line is now bottom-anchored like the input
  frame: text at WIN_V-56, erase band WIN_V-64..WIN_V-40, clear
  of the frame.
- Log flicker while typing (gui_sx.c): the dirty flag repainted
  members + log + status + input on any change. ui_dirty is now
  a per-region bitmask (members / log / status / input) and the
  direct-draw path repaints only dirty regions; typing dirties
  only the input region.
- Layout (gui_sx.c): window height 300 -> 336. The members and
  log areas are now framed boxes (GMFrameRect, painted by the
  full draw only; region redraws erase only the frame interiors).
  Members is a 3-line box, one nick per line, scrollable; the log
  keeps a 100-line history (was 11) and is scrollable, with
  offset 0 = follow mode and incoming lines holding the view
  while scrolled back. Both boxes show small up/down triangle
  marks inside the right edge of the frame, only when scrolling
  that way is possible; clicking one scrolls by one line
  (hit-tested in msLDownEvent via GMGlobalToLocal). Long lines
  are clipped at the frame edge (SJIS-width aware). Note: the
  Shift_JIS triangle codes 0x81A0/0x81A1 render as plain squares
  in the SX font (seen live), so the marks are drawn with
  stacked GMFillRect bars instead of printed glyphs.

Builds: SX frontend 99,956 bytes, md5
5809c6891a300cf90014be2cdcb33fd2; console (with the peer fix)
102,630 bytes, md5 743501fc3ada8b1f479b812563c17beb.

Verification (ix68k + hfsnet relay rig, guest images omni-a14.xdf
/ HDD; video omnimsg-sx-human-ix68k-2026-11-29-v2.mp4):
- Input: pre-Enter crops of three consecutive SX messages show
  only the current text each time; post-send field empty. The
  overstrike is gone.
- Members: with three crafted OM0 nicks injected through the
  relay, the SX box held 6 members (Human68k, SX-Window,
  FakeOne/Two/Three, DESKTOP-KC4KPMK). Scrolling by clicks moved
  the view one line at a time; the down mark disappeared at the
  bottom of the list, the up mark at the top. The Human entry
  was present in the members box at the end of the ~35-minute
  session — the flapping is fixed.
- Status: zoomed crops show the status text fully above the
  input frame with a visible gap; both box frames and the input
  frame stay complete and unbroken after typing, scrolling and
  peer changes.
- Flicker: across 87 recorder frames spanning a 74-character
  typed message, the log band was pixel-identical except for
  two single-row updates when late duplicate chat lines
  arrived; the members band never changed; only the input band
  changed with the keystrokes.
- Log scroll: with ~45 log lines, clicked back to the earliest
  lines of the session (up mark gone at the top); a line sent
  by the Human guest while scrolled back left the log band
  pixel-identical (view did not move); scrolled back down to
  the live bottom and follow mode re-engaged (down mark gone).
- Japanese, display leg: PASSED. A crafted OM1 packet carrying
  Shift_JIS "konnichiha, SX-Window-ban no tesuto desu" (in
  Japanese script) injected through the relay rendered
  correctly in the SX log (zoomed crop kept).
- Japanese, input leg (ASK68K FEP): FAILED at the activation
  step. ASK68K.SYS is resident (CONFIG.SYS loads it with
  /D B:\X68K.DIC /E\ASK\ENV1.ASK), but X68K.DIC exists nowhere
  on the FD image and drive B: does not exist in this guest,
  so the dictionary cannot load. Four activation candidates
  (XF1, ZEN, KANA, HIRA) were injected both as KEY SCAN and as
  KEY DOWN/UP pairs; none produced a mode indicator or a
  preedit, and romaji always landed in the input field as
  plain ASCII. The break is at activation, before conversion
  or confirm; not worked around.
- File transfer: Human guest offered v2data.txt (43 bytes);
  the SX side downloaded it with /get; recv_v2data.txt
  extracted from the FD image afterwards is byte-identical
  (md5 9d1a11f4d622de1d9c1d5d375cc3c6a0).
- As in the morning session, both guests intermittently showed
  a transient "recvfrom() failed: No more processes" status
  notice under the relay + injector broadcast load; chat and
  transfers were unaffected.

## pix68k SX session retry (2026-11-29 evening)

Setup: Mac pix68k (CI mode, real-time pacing, pcap:en0) running
a session copy of the HD image whose SKELETON.X is a pix68k
variant build — the current input-field-fix source plus one line
in the build copy of gui_sx.c, `cfg.broadcast =
"192.168.11.255"` (subnet broadcast; the repo sources and the
default build are untouched; variant binary 98,580 B, md5
e1e083513505d39b8dc564b2ed8ee589; session image md5
d813d77e56ba7e12a269a840b65ff59b). Peer: the Windows FLTK GUI
(DESKTOP-KC4KPMK, 192.168.11.15) driven through the
E:\work\omni-pix68k scheduled-task bridge. A Human FD variant
with `omnimsg.x --broadcast 192.168.11.255` in AUTOEXEC.BAT was
also built (fsck clean) but was not needed as a peer.

Input feasibility (stage 1 finding): pix68k's host build has
scripted keyboard input even in CI/headless mode — `--type
TEXT` (one ASCII string typed at `--type-after` frames;
typeAscii handles paths like A:\PAYLOAD.TXT) and `--press
KEYS` (comma-separated key names or USB HID usage hex, one
sequence at `--press-after` frames). No scripted mouse exists,
but none is needed: the SX input field accepts typing without
click activation (verified in VM loopback runs for both
channels). Screenshots remain one per CI run, at exit; GUI-mode
screen capture on the Mac is still permission-blocked, so the
video's SX panel is the boot still (calibration run of the
identical image) plus the session run's own exit screenshot.

Session (single continuous run, 16,600 frames = 299.3 s,
tcpdump on en0 as wire evidence):
- Presence both ways: the guest's OM0 hellos to
  192.168.11.255 at init and every ~45 s (UDP length 13);
  "SX-Window (192.168.11.22)" appeared in the GUI Members, and
  the guest's members line shows DESKTOP-KC4KPMK.
- SX -> GUI chat: the scripted reply "hi from sx on pix68k"
  (--press hex usages at frame 6,600) was sent at 15:15:50
  (OM1, UDP length 34) and received in the GUI log.
- GUI -> SX chat: NOT delivered — an orchestration failure on
  the Windows side, not a network failure: the bridge script's
  canned Send/Get click coordinates (1810,622 / 1700,580) miss
  the buttons in the current window arrangement (the Send
  button actually sits at ~(1845,574)), and a bare {ENTER}
  does not trigger send in this FLTK build, so the typed
  "SYNC hello sx from windows" stayed in the GUI input field
  for the whole run. The guest never received a GUI chat line.
- File offer SX -> GUI: the scripted `/send A:\PAYLOAD.TXT`
  (--type at frame 9,950) broadcast OM2O at 15:16:50 (UDP
  length 45); the GUI showed "Offered by SX-Window:
  PAYLOAD.TXT (47 bytes) [id=656601547]".
- File download: FAILED at the handshake, tested head-on. The
  GUI's Get was clicked at 15:17:20, ~30 s into the guest's
  60 s serve window, from a different physical host. The wire
  shows the GUI's SYN to 192.168.11.22:24251 retransmitted
  four times (15:17:21-15:17:28) and never answered — no
  SYN-ACK, no ARP refresh from the guest while it sat in the
  serve loop. The GUI logged "[info] connecting to
  192.168.11.22:24251 ..." then "[error] connect failed"; the
  guest logged "[info] no receiver connected in time". This
  confirms the earlier Human-guest observation on the real
  stack: under pix68k + TCPPACK INETD.X, the listening socket
  does not complete a TCP handshake while the application is
  blocked in its serve loop (contrast hfsnet, where the
  host-side stack completes handshakes independently and the
  same core serves files fine). Guest hellos also pause for
  the duration of the block.
- The input-field fix is visible in the guest's exit
  screenshot: the input field is clean after the /send (no
  leftover command text).

Video: omnimsg-win-gui-sx-pix68k-2026-11-29.mp4 (1536x544,
10 fps, 114.7 s, H.264) in ~/workspace/your_files/x68k/
omnimsg/ — right panel is the bridge's ~2 fps desktop
recording cropped to the GUI window (every 3rd frame, played
at 2 fps = 3x), left panel the SX stills described above;
labels burned in; verified with ffprobe and frames sampled
across the whole timeline. Note the GUI had been running as
an observer of the sibling ix68k session, so its log at the
start of the video contains that session's lines; this
session's own lines are the ones from "SX-Window: hi from sx
on pix68k" onward. Session work files (images, scripts,
pcap, stills) are in ~/workspace/omnivid-work/pixsess/ and on
the Mac in ~/omni-vid/pixsess/. The sibling's ix68k session
was waited out before launching (their guests exited at
15:13 JST); no sibling files or processes were touched, and
the NetBSD ix68k was not disturbed. No commit/push.

## 2026-11-29 (evening): Japanese INPUT on SX works — ASK68K dictionary disk mounted as B:

The last open SX verification item is closed: Japanese text can
now be typed, converted, sent and received on the SX frontend.

- Why it failed before: CONFIG.SYS loads ASK68K.SYS with
  `/D B:\X68K.DIC /E\ASK\ENV1.ASK`, but the session FD image has
  no B: drive and no X68K.DIC anywhere, so the FEP (front-end
  processor) never loaded its dictionary and never activated.
  \ASK\ENV1.ASK .. ENV5.ASK were already present in the image.
- Dictionary found locally: `sxwin315.xdf` in
  ~/workspace/x68k/sxwindow/images/ (volume label
  "X68K辞書_Ver3", the SX-Window 3.15 dictionary disk) holds
  X68K.DIC (626,688 bytes) and POST.DIC (57,344 bytes) at its
  root. Provenance cross-check against the user-supplied
  source: http://www.retropc.net/x68000/software/sharp/sxwindow/
  (retropc.net X68000 software library, Sharp / SX-Window) —
  SXWN315I.LZH is the disk-image edition of the SX-WINDOW
  ver3.1 dictionary disk (SXWIN315.LZH is the file edition).
  The downloaded SXWIN315.XDF's X68K.DIC is byte-identical to
  the local copy (md5 64e80c665e251665c3a339d337e72ec6).
- Rig: a copy of the dictionary disk (~/ix68k-sx/ask-dic.xdf)
  mounted as fd1 = B: for the SX guest (run dir run-a15,
  CONFIG.SYS untouched, so B:\X68K.DIC resolves as shipped);
  the Human console guest and the hfsnet relays as usual.
- Activation key (from \ASK\ENV1.ASK): BEGIN/END = CTRL+XF1,
  conversion (XFER) = XF3 (or SPACE), confirm (ENTER) = XF5,
  hiragana = CTRL+XF2, katakana = CTRL+XF3, hankaku =
  CTRL+XF4, zenkaku = CTRL+XF5. The earlier attempts pressed
  XF1 without CTRL. With the dictionary present, clicking the
  input field and pressing CTRL+XF1 brings up the ASK mode
  indicator (あR 先読: hiragana / romaji / predictive) at the
  bottom right; the preedit line is ASK's own line at the
  screen bottom, and confirmed text is committed into the
  application's input field.
- Typing notes: a PASTE-injected "konnichiha" parsed as
  こんいちは (ASK consumes the first "n" greedily); ESC does
  not clear the preedit, BackSpace does. Slow per-key typing
  (150 ms apart) of "nihongonotesutodesu" parsed exactly as
  にほんごのてすとです.
- Conversion and send: XF3 converted the phrase in one step
  to 日本語のテストです; XF5 committed it into the omnimsg
  input field (still: sx-japanese-input.png in
  ~/workspace/your_files/x68k/omnimsg/, showing the confirmed
  text in the field before sending); RETURN sent it. The
  Human guest's log shows
  `[192.168.11.8] SX-Window(192.168.11.8): 日本語のテストです`
  (still: sx-japanese-received.png; the line appears three
  times because of the known same-host relay duplication, a
  verification-scaffolding artifact, not a product behavior).
- Byte check: the receiving console renders Shift_JIS, and
  the glyphs are exact, so the wire bytes were the correct
  Shift_JIS for the sentence (93 FA 96 7B 8C EA 82 CC 83 65
  83 58 83 67 82 C5 82 B7). A packet capture was not possible
  (tcpdump on the Mac needs a sudo password) and the MCP
  TEXT BITMAP channel substitutes '?' for double-byte
  characters, so the byte-level arbitration rests on the
  glyph-exact display at both ends.
- Rig additions left in place on the Mac for future runs:
  ~/ix68k-sx/ask-dic.xdf, run-a15/, run-jp-a.sh, jpdrive.py
  (socket-selectable driver; its "stype" mode does the slow
  per-key typing). Session processes were stopped afterwards.
  No commit/push.

## Why 255.255.255.255 never reaches the wire on TCPPACK INETD (2026-11-29 evening)

Question from the user: on pix68k + TCPPACK INETD.X, UDP sends to
255.255.255.255 produce no frames at all, while sends to the subnet
broadcast (192.168.11.255) work. Is that by design? Investigated in
four layers.

Documented spec (TCPPACK A-pack, Keisoku Giken, README_A.doc
1996-06-10 and the bundled man pages, extracted from
TCPPACKA.LZH): the only broadcast concept in the whole package is
ifconfig(8)'s `broadcast` parameter - "the network's broadcast
address; normally all host-part bits are 1", i.e. the
network-directed broadcast (192.168.11.255 form). The string
255.255.255.255 appears nowhere in the documentation. A default
router is an inetdconf(8) setting (+router); nothing in the docs
promises limited-broadcast handling.

Library layer (elf2x68k libsocket.a, disassembly of sendto.o /
send.o / setsockopt.o): sendto() copies its arguments verbatim
into a parameter block and invokes the TI entry with function
code 20; the destination sockaddr pointer passes through
untouched. send() uses the same function with a NULL address.
libsocket does no address classification, no routing, no ARP and
no INADDR_BROADCAST translation. SO_BROADCAST is no help either:
per the elf2x68k sources, setsockopt(SO_BROADCAST) is a no-op and
getsockopt returns 1 - the egress decision is entirely INETD's.

Wire observation (Mac pix68k CI mode, Human guest 192.168.11.21/24,
MAC 02:68:6b:00:00:21, tcpdump on en0 filtered to the guest;
images and captures in ~/workspace/omnivid-work/bcast-probe/ and
~/omni-vid/probe-*.pcap on the Mac):

- A: stock AUTOEXEC (no default router), omnimsg default
  broadcast 255.255.255.255 - ZERO guest frames in 108 emulated
  seconds (three OM0 sends). No ARP for the destination, no ARP
  for a gateway, nothing. The drop is silent; no error was
  visible on the guest console.
- B: no router, --broadcast 203.0.113.1 (off-subnet unicast) -
  also zero guest frames. Without a default route, off-net
  destinations are discarded inside the stack exactly the same
  way.
- C: AUTOEXEC adds `INETDCONF.X +router 192.168.11.1` (the tool
  had to be added to the image copy first; PING.X was dropped
  from the copy to make room), destination still
  255.255.255.255 - the guest ARPs "who-has 192.168.11.1 tell
  192.168.11.21" and then sends all three OM0 packets as ordinary
  UNICAST frames to the gateway's MAC (50:c4:dd:cb:f0:f0) with IP
  destination 255.255.255.255. INETD routes the limited broadcast
  like any other off-net unicast address.
- C2: router set, --broadcast 203.0.113.1 - byte-for-byte the
  same pattern (gateway ARP + unicast frames). 255.255.255.255
  and an arbitrary internet address are indistinguishable to
  INETD's output path.
- D (control): --broadcast 192.168.11.255, no router - three
  OM0 frames emitted directly as L2 broadcasts
  (dst ff:ff:ff:ff:ff:ff), as established before.

Mechanism (inference from the above): INETD 1.20's output path
makes a plain route decision - destination equal to the
interface broadcast address (computed by ifconfig from the
address + netmask) is emitted as an L2 broadcast; an on-link
destination is ARPed directly; anything else goes to the default
gateway if one is configured, and is discarded silently if not.
The limited broadcast address 255.255.255.255 is never
special-cased into the interface broadcast, the way BSD-derived
stacks conventionally translate INADDR_BROADCAST.

Verdict: this is consistent with TCPPACK's own documented model
(the vendor documentation defines only the directed broadcast,
so applications of the era were expected to send there), but it
is an implementation gap relative to the conventional semantics
of 255.255.255.255 - an address that must never be routed
(RFC 1122) is, with a default router configured, happily
forwarded to the gateway as unicast, where it dies.

Application consequences: nothing at the libsocket API level can
change this (no socket option unlocks limited broadcast; the
drop/forward decision is INETD's alone). An application that
needs LAN-wide discovery on a TCPPACK guest must send to the
subnet-directed broadcast instead - which is what omnimsg's
--broadcast option and the pix68k variant builds already do.
Note the failure is silent in the stock configuration: sendto()
gives the application no usable signal that its broadcasts went
nowhere.

## Broadcast addressing implemented: subnet-directed by default (2026-11-29)

Implemented the change proposed in the previous section's
companion note (docs/protocol.md, "Broadcast addressing"):

- `cfg.broadcast` is now a comma-separated list. NULL (the
  default everywhere, including both GUIs) means "auto":
  the destination list is built per platform in
  net_compat.h's `net_broadcast_addrs()` — getifaddrs() on
  POSIX, GetAdaptersAddresses() on Windows (directed
  address computed from address + on-link prefix length).
  Empty result falls back to 255.255.255.255. Explicit
  lists are validated, deduped and capped at 8; an invalid
  entry is a config error. OM0/OM1/OM2O are sent to every
  destination; one failure does not block the rest.
  `omni_core_broadcast_summary()` exposes the effective
  list; the console banner and --help show it.
- New unit test tests/test_broadcast.c (directed-address
  computation, list parsing/dedupe/cap, summary). All host
  tests pass; Ubuntu console+GUI, Windows console+GUI
  (cross) and Mac console+GUI (clang) build.

X68000 discovery needed a detour. The design assumed the
connect()+getsockname() probe (which works on hfsnet and
supplies the default nick's IP suffix there) would also
work under INETD. It does not: a dedicated probe program
showed that under INETD.X, connect() succeeds for every
target but getsockname() always returns 0.0.0.0 — INETD
records local endpoints only for bound sockets, and route
resolution happens at send time. (This also explains why
the nick suffix never appeared on pix68k+INETD.)

The working source is the stack itself: TCPPACK's driver
interface (TI) function 6, get_iface_list, returns the
interface records including each interface's own
broadcast address (offsets 52/56/60 per TCPPACK's
network.h; hfsnet's compatible implementation static-
asserts the same layout). The entry point is located the
way TCPPACK's own network library does it: walk the DOS
memory chain from the current PSP for the resident block
whose program area starts with "TCP/IP"; the entry is 8
bytes in. net_compat.h validates every pointer before
following it and accepts an entry only if
broadcast == ip | ~mask, so an unexpected stack degrades
to the probe, then to 255.255.255.255. A probe program
confirmed INETD 1.20 reports 192.168.11.21 /
255.255.255.0 / 192.168.11.255.

One real bug was caught by the first acceptance run: the
TI call's inline asm moved the arguments into D0/A0/A1
inside the template, and in omni_core.c's register
allocation the entry pointer sat in D0 — the function code
overwrote it and the call jumped to address 6 (guest bus
error, PC=$00000006; confirmed in the disassembly). The
arguments are now bound to D0/A0/A1 as register variables
before the jsr. Probe builds had happened to allocate
safely, which is why the bug only appeared in the full
binary.

Acceptance (pix68k CI mode, Mac, tcpdump on en0), stock
builds, default options, copies of the delivered images:

- Human console (FD copy): pcap shows
  192.168.11.21.24250 > 192.168.11.255.24250, payload
  "OM0|Human68k"; guest banner reads
  "broadcast : 192.168.11.255".
- SX (HD copy): pcap shows
  192.168.11.22.24250 > 192.168.11.255.24250, payload
  "OM0|SX-Window". The TI walk also works in the SX
  runtime context.

Live desktop sanity (real LAN, default options): the Mac
console's OM0/OM1 went to 192.168.11.255 (pcap), and a
simultaneous Windows console run received the Mac's chat
("[192.168.11.8] A1993: msg-from-mac-2"). The Windows
auto list also picked up its Tailscale and Hyper-V
virtual adapters' directed addresses — harmless extra
destinations, within the cap.

Binaries: omnimsg.x md5 b0fa492c2f5c3fc2e4cf45225bed782d,
omnimsg-sx.x md5 0eaff6eb26aa384a0eb2fc0ba28bd80d
(refreshed in the delivery folder; the Windows/Mac zips
there predate this change and are stale).

## Windows/macOS packages refreshed for the broadcast change (2026-11-29)

The desktop packages in the delivery folder were rebuilt
from the implementation run's binaries (no rebuild needed;
the binaries were located and verified as the new build by
the "subnet broadcast" help text / `omni_core_broadcast_summary`
symbol, and the Mac console was run on the Mac and showed
"broadcast : 192.168.11.255" in its banner):

- omnimsg-windows-x64-2026-11-29.zip: omnimsg.exe
  (287,933 B, md5 b3b0e4344c24fa6a9fb132a06a11864e),
  omnimsg-gui.exe (1,289,209 B, md5
  a008106580ab6b89c42086d5dfd9f44c), README-WINDOWS.txt.
- omnimsg-macos-x64-2026-11-29.zip: omnimsg (37,504 B,
  md5 a9a970cf9874b302ca68da66d6c0f641), omnimsg-gui
  (643,272 B, md5 cd18b5498bb540fe7cabb709d1f83681),
  README-MACOS.txt.

Both READMEs were updated for the new default (usage line
now shows [--broadcast <ip[,ip...]>] and explains that the
subnet broadcast address is found automatically, with
255.255.255.255 only as a fallback); the Mac firewall
re-allow warning is unchanged. Zip contents were extracted
and md5-matched against the implementation builds. The
superseded 2026-11-28 zips were removed from the delivery
folder (recoverable trash, 30 days). The pix68k test zip
is untouched and still contains the pre-change X68000
binaries; the loose omnimsg.x / omnimsg-sx.x beside it are
the current builds.

## Presence fast response: hello replies + startup re-send (2026-11-29)

Startup discovery was the weak point of the presence design.
A newcomer's own OM0 reached everyone at once, but the
newcomer only learned about quiet peers when their next
periodic hello arrived: 0-45 s (22.5 s average). A comparison
with IP Messenger (protocol Draft-10 and the Windows source)
showed the difference is not the interval - IP Messenger has
no periodic hello at all - but the round trip: its BR_ENTRY
entry broadcast is answered by every member with a unicast
ANSENTRY (randomly delayed to avoid a burst), so a newcomer
collects the full member list within about a second.

omnimsg now does the equivalent, in src/omni_core.c:

- When an incoming OM0 makes peer_touch() create a NEW peer
  entry, the core queues one unicast OM0 reply to that peer,
  due after a 50-300 ms jitter (small LCG, seeded at init;
  monotonic millisecond clock per platform: GetTickCount on
  Windows, IOCS _ONTIME on X68000, CLOCK_MONOTONIC on POSIX).
  Replies are processed in omni_core_poll(). Learning from
  OM1/OM2O never triggers a reply, and a peer that was already
  known earns none. Termination: a reply that teaches the
  other side a new peer (us) earns exactly one reply back;
  after that both sides know each other, so the chain stops.
  Pending replies live in an 8-slot table; duplicates for one
  endpoint merge, and a full table drops silently.
- Exactly one startup re-send: 5 s after init, send_hello()
  runs once more (poll-driven). It goes through the normal
  path, so the 45 s cadence continues from there. This covers
  a lost first hello or lost replies, like IP Messenger's
  default +5 s entry re-send.
- Unchanged: 45 s hello interval, 135 s peer expiry, no
  goodbye packet (expiry already covers silent departures).

New host test tests/test_presence.c covers the decision
logic without a network rig (peer_touch new/refresh
reporting, queueing, dedupe, the 8-slot cap, jitter range);
the unicast send itself is not exercised there because the
VM sandbox forbids outbound UDP. All host tests pass
(serialize, sjis, broadcast, presence, filetransfer);
Ubuntu console + FLTK GUI, X68000 console and SX builds
succeed. Loose binaries refreshed: omnimsg.x
(105,132 B, md5 54c1412e4873d7c0c8092d0396924d1e),
omnimsg-sx.x (102,432 B, md5 7b63c54c672f0c8b67710d5afba30a5c).
Live verification is the SX/Human ix68k check video of the
same day (see the following entry, added when it completes).

## Architecture diagram added for the README (2026-11-29)

- docs/architecture-en.png / docs/architecture-ja.png: the architecture diagram from slide 3 of the code deck vol.2, rendered as standalone bilingual images (2667x1180) and linked from the README's new Architecture section.

## Live check of the presence fast response (2026-11-29)

Minimal acceptance run on the Mac ix68k rig (two guests,
hfsnet, relay hosts), both guests running the new builds
(omnimsg.x / omnimsg-sx.x with the hello reply). The SX guest
used a copy of the SHELL-chain image with the new SKELETON.X
and the dictionary disk as B:; the Human guest ran the new
omnimsg.x from HOSTDRV. One rig note: the relay hosts were a
variant (hfsnethost_om3.py) that also forwards subnet-directed
broadcasts and unicasts to the shared host address, because
the guests now default to 192.168.11.255 while the older
relay only forwarded 255.255.255.255.

- Discovery: the SX core's first OM0 is in the host log at
  21:10:57; the Human guest's unicast reply OM0 was sent in
  the same second, and the SX members box already showed
  both nicks in the first recorded frame of the opened
  window. Mutual discovery therefore completed within about
  a second of the SX application starting (the old design
  needed 0-45 s for the newcomer side). The +5 s startup
  re-send is also visible (SX SEND at 21:11:02), and the
  Human guest's periodic hello stayed on its 45 s cadence
  (21:10:27, 21:11:12).
- SX -> Human Japanese: typed through ASK68K
  (CTRL+XF1, dictionary on B:), converted to
  "こんにちは、テストです", sent, and displayed glyph-exact
  in the Human console log.
- Human -> SX Japanese: pasting Japanese into the Human
  console through the MCP paste path did NOT produce correct
  Shift_JIS input (the SX log shows the mangled line
  "AHuman68k": the kana bytes were dropped by the console
  input path and the ideographic comma degraded to "A").
  The fallback carried it: a host-written SENDJP.BAT with
  Shift_JIS bytes ran `omnimsg.x --send こんにちは、
  Human68k版です` before relaunching the interactive
  console, and the SX log shows the line glyph-exact.
- Video: omnimsg-sx-human-jp-check-2026-11-29.mp4 in the
  delivery folder (1536x544, 10 fps, 160 s). Idle stretches
  were shortened during assembly (segments capped at 2 s on
  a shared timeline); every visible change is kept in order.
  As usual on this rig, chat lines appear three times
  (same-host relay duplication, a scaffolding artifact).

