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

## 2026-11-30: download fix (recv batch discard) + demo mode

### X68000 download failure: root cause and fix

The file leg Windows -> pix68k guest (INETD.X 1.20) failed for
weeks at the same spot: the /get client received the 18-byte
OM2D header, then "name recv failed". A raw libsocket probe
(recvtest.x, same request/response) isolated it:

- One recv() into a 512-byte buffer returned the complete
  86-byte response at once.
- The header/name/data read pattern (18, then 7, then 61)
  received the header, then 0 bytes: on this stack a recv()
  returns at most the input batch that is currently buffered
  and DISCARDS any bytes beyond the requested length, so the
  small exact-size reads threw away the rest of the response.

Fix: download_file() on __human68k__ now reads through a
staging buffer (2 KB stage in omni_core.c; every read is served
from the stage, refilled with big recv() calls). The desktop
path is unchanged. Verified end to end on pix68k over the real
LAN: Windows console offered leg.txt (61 bytes), the guest's
/get completed ("61 / 61 bytes", "download complete") and the
written-back recv_leg.txt matched byte for byte (MD5
bf473230205aa7fbda9c53c050966ee7). Two earlier speculative
fixes (forcing blocking mode after connect; a poll-and-retry
sock_recv_all) were based on a wrong "segments arrive late"
theory and were reverted; only the staging reader remains.

Related environment note (parallel INETD investigation,
2026-11-29): in pix68k CI mode INETD's input threads never run,
so receive-path tests must run in a GUI-context guest; and a
SYN arriving while poll() probes a listen socket wedges the
following accept() permanently - never poll() a listen socket
on this stack. The guest-as-server direction stays out of the
demo for that reason.

### Demo mode (src/omni_demo.c/h)

Shared driver used by both GUIs; it wraps the frontend's core
callbacks (everything is forwarded first) and is ticked from
the frontend pump after omni_core_poll(). Activation: FLTK
--demo flag; SX checks for a file named DEMO at startup. Roles
need no flags: when a peer appears, the smaller (IP, then
nick) initiates. Own IP comes from a new net_compat helper,
sock_local_ip_toward() (UDP connect + getsockname probe on
desktop; TI get_iface_list walk on X68000, where getsockname
does not report unbound addresses under INETD). The fixed
Japanese script (7 lines + one file offer of demo-hello.txt)
is stored as Shift_JIS byte arrays and converted to the local
encoding at init. Each waiting state times out after 20 s and
ends the demo with a status-line note.

### Windows GUI cross build

The CMake FLTK detection does not find the build-tree FLTK
(fltk-build-win) under the MinGW toolchain file (the bundled
FindFLTK module fails and config mode leaves FLTK_LIBRARIES
empty), so the Windows GUI binary for the demo run was built
directly: gui_fltk.cpp with the MinGW g++, omni_core.c and
omni_demo.c with the MinGW gcc, linked statically against
fltk-build-win's libfltk.a (-mwindows -static). The console
binary builds through CMake as before. Since the application
icon was added (see the 2026-12-01 entry), this manual recipe
also compiles the icon resource and adds it to the link:
`x86_64-w64-mingw32-windres omnimsg-gui.rc -O coff -o
omnimsg-gui.res.o`, run from the repo root so the
`assets/omnimsg.ico` path inside the .rc resolves, with
`omnimsg-gui.res.o` added to the GUI link line.

### Demo driver echoes its own lines (2026-11-30)

The frontends echo a manual send into the log themselves, but
demo-sent lines bypassed the frontend send path (the driver
calls omni_core_send_chat() directly), so the sending side's
log never showed its own script lines. demo_say() now invokes
the wrapped real on_chat callback once after each successful
send, with omni_core_my_nick() and the own address toward the
peer recorded at peer selection (127.0.0.1 when unknown), so
the line lands in the log in order, indistinguishable from a
manual send. This includes the "I will send a file" line that
accompanies the offer; the driver's own offer itself is not
echoed (no on_offer synthesis). The receive path is unchanged.

Verified by builds only (no run): host tests all pass; Ubuntu
console + FLTK GUI, Windows GUI (MinGW cross, manual recipe),
and the SX build all compile. omnimsg-sx.x refreshed in
your_files (107,016 B, md5 49a38dce5c1278ea2d1b70462982266f);
omnimsg.x is byte-identical to before (the console does not
link the demo driver) and was not touched. A live demo run
with the echo is still unverified.

### Self-reception filter and core-owned echo (2026-11-30)

Two related changes in the core, following the IP Messenger
comparison (2026-11-30). IP Messenger writes a sent message to
its log at send time and dedupes reception by packet number,
but has no self filter on the chat path at all; omnimsg has no
packet numbers, and every duplicate observed in practice was
self-originated, so the fix is scoped to self traffic:

- omni_core_poll() now drops OM0/OM1/OM2O packets that
  originate from this node itself, before peer_touch / on_chat
  / offer registration (new is_self_packet() predicate). Both
  conditions are required: the source address is one of this
  machine's own interface addresses (sock_is_local_ip(), the
  full set, not one primary address - IP Messenger's
  CheckSelfAlias keys on a single gateway-interface address
  and never fires on a gateway-less LAN), AND the nick is
  byte-identical to ours, compared in the wire encoding so
  conversion cannot conflate distinct nicks. Address-only
  would eat relay-rig peers presented under the host's own
  address; nick-only would eat a different machine that chose
  the same nick. The unknown-packet path is unfiltered.
- The send echo is now owned by the core: omni_core_
  send_chat() fires on_chat exactly once on success, with our
  primary local address toward the first broadcast
  destination (127.0.0.1 fallback) and our nick. The three
  private echoes were removed (gui_fltk.cpp do_send, gui_sx.c
  input handler, omni_demo.c demo_say - the demo driver's own
  lines now arrive through its wrapped dw_chat, whose state
  machine already gates every reaction on the sender address
  being the demo peer's, so the echo, which carries our own
  address, is displayed but never reacted to; verified by
  reading dw_chat, no guard change was needed). Visible
  change: the console frontend shows its own lines in the
  transcript for the first time ("[ip] nick: text", prompt
  redrawn by the echo; handle_line prints a bare prompt only
  when a send fails). The --send one-shot path prints the
  same single echo line before exiting.
- Accepted limitation (user decision, 2026-11-30): two
  instances on one machine with the SAME nick classify each
  other as self and are mutually invisible. Distinct --nick
  values make them ordinary peers via the (IP, nick) peer
  key. Documented in docs/protocol.md and README.md.

Verified: new tests/test_self_filter.c pins the predicate's
truth table (loopback vs TEST-NET-3 x own/other nick; the
probe is connect()+getsockname() and sends nothing, so it
runs in the sandbox); the send echo itself is not host-tested
because it only fires after a successful sendto(), which the
sandbox forbids (EPERM). All host tests pass (test_serialize,
test_sjis, test_broadcast, test_presence, test_self_filter,
test_filetransfer). Builds pass: Ubuntu console + FLTK GUI,
Windows console (CMake/MinGW) and GUI (manual MinGW recipe,
1,695,513 B, md5 db81d5809ed4bd619558ff922d12c286), X68000
console (106,312 B) and SX (108,042 B). Loose your_files
binaries refreshed: omnimsg.x md5
87c0f8124014ab7b72b350dcc4793e01, omnimsg-sx.x md5
282e9c1c4b1c373797afcfe972b3d1eb. The Windows GUI binary was
NOT deployed to the Windows PC (a separate pix68k test track
is using those machines).

Live check (Mac, same day): the console was built from these
sources into a scratch directory (~/omnimsg-selfcheck on the
Mac, nothing staged or overwritten) and run on scratch port
24299 as nick "SelfCheck". A line typed into it appeared
exactly once, as "[192.168.11.8] SelfCheck: echo-check-line"
- the core echo, carrying the primary local address toward
the broadcast destination, not the 127.0.0.1 fallback. Of two
crafted OM1 packets sent to it from 127.0.0.1, the one with a
different nick was displayed ("[127.0.0.1] OtherNick:
CONTROL-PACKET-MUST-APPEAR") and the one with its own nick
was silently dropped, as was a crafted OM0 with its own nick.
So the filter's local-address leg and the exactly-once echo
are verified live on a real host; the remote-address leg of
the predicate is covered by the unit test only. The scratch
instance was stopped afterwards; run.log remains in the
scratch directory as the record.

### Deferred get: chat-before-report ordering (2026-11-30)

The demo dry run for the re-take (new builds staged, both
logs complete and duplicate-free) showed one inversion on
the SX side: the responder's "I received the file" (line 6)
was displayed BEFORE the initiator's "I will send a file"
(line 5). Two orderings compounded:

- Initiator side: the driver sent the offer packet first
  and line 5 second (in DEMO_INIT_WAIT4, send_offer preceded
  demo_say), so on the wire the offer genuinely came first.
  On X68000 send_offer additionally blocks serving the one
  receiver, so the line could not even be sent until the
  transfer was over.
- Responder side: dw_offer ran the download inline, inside
  omni_core_poll()'s receive drain. The download (fast, but
  nonzero) starved the drain: line 5, already queued behind
  the offer in the socket, was only delivered afterwards -
  while the receipt line is sent (and echoed) the moment the
  download ends.

Fix, in three parts:

- The driver now sends line 5 BEFORE the offer
  (demo_say, then omni_core_send_offer).
- New core API: omni_core_get_deferred(id) queues a download
  instead of running it. A queued request becomes due only
  when it was queued in an earlier poll cycle than the
  current one AND is at least 200 ms old
  (DEFERRED_GET_GRACE_MS), and then runs at the end of that
  poll's receive drain, in queue order (ring of 4, keyed by
  (host, id), re-looked-up at execution). The cycle condition
  alone would not bound the reordering window - frontends
  pump poll() at very different rates (FLTK every 50 ms, the
  console in a tight loop) - so the grace period makes the
  covered window explicit and pump-rate independent. The
  entry is popped before its download starts, so callbacks
  fired during the transfer see a consistent queue and may
  queue further requests (which then wait for a later cycle;
  no recursion into poll). Completion is reported through
  the new omni_callbacks.on_download_complete callback
  (id + result); the immediate omni_core_get() does not fire
  it - its caller has the return value - and its behaviour
  (console /get, FLTK and SX get buttons) is unchanged.
- The demo driver migrated: dw_offer queues the deferred
  get (new state DEMO_RESP_WAIT_GET) and the receipt line is
  sent from dw_download_complete, i.e. after the drain that
  delivered everything sent before the offer. Its state
  machine needed no other change.

Scope boundary: this reorders the START of a download only.
The transfer itself is still the blocking download_file();
packets arriving DURING a download still wait for it to
finish. A non-blocking transfer state machine remains
future work. No wire change: docs/protocol.md is untouched.

IP Messenger comparison (per the design-decision rule in
AGENTS.md; sources: github.com/shirouzu/ipmsg, src/):
an incoming message is logged and displayed at receive
time (TMainWin::MsgSendMsg in mainwinmsg.cpp ->
RecvDlgOpen -> TRecvDlg::Init's WriteRecvMsg), the file
attachment is only registered, and the download starts
later from the dialog (ConnectRecvFile -> TcpEvent ->
StartRecvFile in recvdlg.cpp), which sends the request and
hands the transfer to a worker thread (RecvFileThread,
_beginthreadex) that posts WM_TCPEVENT back on completion.
Its message thread therefore never blocks on a transfer at
all. omnimsg matches the shape - offer registered and shown
first, transfer out of the receive path, completion
delivered back through the event/callback flow - but
deliberately differs where the platforms force it: the
single-threaded design (X68000) cannot run the transfer
concurrently, so only its start is deferred; and IPMsg
needs no grace period (its queue is the OS message queue
and downloads are user-initiated), while the automatic
demo download plus polled frontends at different rates
make the explicit cycle + 200 ms rule necessary here.

Verified: new tests/test_deferred_get.c pins the queue's
due conditions (same cycle never due, grace, FIFO, a
not-due head blocks the tail, capacity/wraparound) in the
test_self_filter style; all host tests pass (7 suites).
Builds pass: Ubuntu console + FLTK GUI, Windows console
(CMake/MinGW, 299,822 B, md5 47b1ccab21d560080c677cf49c298fa7)
and GUI (manual MinGW recipe, 1,696,905 B, md5
b7e1380892222e9de9550fb435be0902; warnings only inside
FLTK's own headers), X68000 console and SX (warnings only
in the SX kit headers / the build script's pad assembly).

Live check (Mac, same day): a scratch harness
(~/omnimsg-defercheck on the Mac; not part of the repo)
used the core exactly as the demo responder does -
on_offer -> omni_core_get_deferred, report printed from
on_download_complete - against a scripted Python fake peer
on loopback, port 24298. Scenario A reproduced the dry-run
wire shape (offer first, chat ~100 ms later): the log shows
offer, get_deferred queued, CHAT-LINE-A displayed, then the
download notices and download_complete. Scenario B (chat
first, then offer) shows the same chat-before-report order.
Both received files are byte-identical to what the peer
served (md5 e1c5f521c1fbed6c81b019def3fffd8c and
2005f0ac8658dde8686b91e0644f7a7b, matching the peer's
expected files). run.log remains in the scratch directory.

Loose your_files binaries refreshed: omnimsg.x 106,862 B,
md5 fa148691b569005a62fdb4c78909d2bf; omnimsg-sx.x
108,798 B, md5 0912d2534ca56e77092fe8b0cdda7f3c. The
Windows GUI binary was NOT deployed and the demo HD image
was NOT rebuilt; the video re-take re-stages from these
binaries.

### INETD serve wait: blocking accept experiment (2026-11-30)

Question: can an X68000 guest on the TCPPACK INETD stack serve
a file under pix68k GUI mode if the serve wait is the
vendor-pattern single blocking accept() instead of the current
60 s poll() on the listen socket? (The poll() build's failure
in GUI mode is recorded in the 2026-11-30 srvtest: from the
moment the wait began the guest never transmitted again.)

Method: a build-time variant, -DOMNI_X68K_BLOCKING_ACCEPT,
replaces the poll() wait in x68k_wait_and_serve_once() with one
plain blocking accept() (default build unchanged; the rebuilt
default omnimsg.x / omnimsg-sx.x are byte-identical to the
previous builds, md5 fa148691b569005a62fdb4c78909d2bf /
0912d2534ca56e77092fe8b0cdda7f3c). A scratch harness
(srvharness.c, not part of the repo) links the real core,
offers an 8192-byte PAYLOAD.TXT 20 s after start, and logs to
the console and HLOG.TXT on the guest (192.168.11.22, pix68k
GUI mode on the Mac, pcap on en0); the Windows PC
(192.168.11.15) probes and downloads. Two runs; artefacts in
~/workspace/omnivid-work/inetd-block/ (block1-wire.pcap,
block2-wire.pcap, harness22-after{1,2}.hdf, RESULTS.md).

Result: the variant FAILS as a fix, but it fails differently
from poll(), and the difference is informative.

- Liveness during an idle block: PASS (both runs). While the
  app sat in blocking accept() with only ARP/ICMP arriving,
  the guest answered everything: run 1 ping rounds at block
  age ~3.8 and ~4.4 min went 4/4 and 4/4 (the second after
  arp -d on the PC, so ARP itself was answered during the
  block); run 2 went 4/4 (offer+12 s) and 2/2 (offer+35 s).
  Under poll() the guest answered nothing at all from the
  start of the wait. So INETD's input threads DO run while
  the application is blocked inside a TI call in GUI mode;
  the poll() loop itself is what suppresses them.
- Transfer: FAIL (both runs). The PC's SYN (x4 retransmits)
  got no SYN-ACK and no RST; the guest never even sent an
  ARP request for the peer, i.e. TCP input processing never
  acted on the SYN. The connect timed out.
- Liveness after: FAIL. From ~5 s after the first SYN, ALL
  input processing was dead - ARP requests unanswered for
  the remaining minutes of both runs - and it never
  recovered while the app stayed in accept() (run 2's final
  frame dump and HLOG.TXT show the harness still waiting in
  accept ~3.5 min after the SYN).

Attribution: run 2 is the clean discriminator. No UDP
datagram was sent to the guest before the download (presence
and chat were deliberately withheld), yet the first SYN
alone killed input processing. Run 1 (where a UDP chat probe
preceded the SYN by 3 s) is consistent with the same cause.
So the poison is the TCP SYN arriving while the application
is blocked in the driver's accept: INETD's TCP input path
cannot complete a handshake into a listening socket whose
owner is blocked in _TI_accept under pix68k GUI mode, and
attempting it wedges the driver's whole input path.

Consequences: no change to the shipping serve path. The
poll() wait remains the default; it cannot serve on
INETD/pix68k either, but the blocking variant is not better
where it matters and could additionally block a frontend
indefinitely. The OMNI_X68K_BLOCKING_ACCEPT switch stays in
the tree, default off, so the experiment is reproducible.
Working serve paths remain: hfsnet (its stack runs
host-side), and the guest as downloader on INETD. Real
X68000 hardware is still untested - the vendor stack served
on real machines for years, so this verdict is scoped to
pix68k GUI mode + INETD 1.20. Verified after the change:
all 7 host test suites pass; Ubuntu console + FLTK GUI,
Windows console (CMake/MinGW) and GUI (manual MinGW recipe)
build; X68000 console + SX build (byte-identical outputs,
see above). No commit/push.

### send_offer return value: false "[error] offer failed" fixed (2026-11-30)

Found during the ix68k + hfsnet video verification: after a
completely successful serve, the SX frontend sometimes ended
with "[error] offer failed" (the FLTK frontend has the same
pattern). Host-side logs proved the transfer itself had fully
succeeded (ACCEPT, OM2G/OM2D exchange, all bytes, clean close,
matching hashes on both sides).

Cause: omni_core_send_offer() overloaded its int return value
- it returned (int)id on success and -1 on failure.
gen_xfer_id() mixes time and rand() over the full uint32_t
range, so about half of all ids have the top bit set; cast to
int, such an id reads as a negative number, and the frontends'
"< 0 means failure" test misreported success as failure.
Affected takes showed ids in the 3.9-billion range; clean
takes had ids 653,236,xxx and 485,285,415 (both < 2^31). The
console frontend discards the return value, so it never showed
the symptom.

Fix: the two meanings are separated, following the
get_file_size_bytes() pattern in the same file. The API is now
int omni_core_send_offer(const char *path, uint32_t *out_id):
0 on success, -1 on failure, and on success the new offer's id
is stored in *out_id when non-NULL. The wire format is
unchanged - offer ids remain full uint32_t (OM2O carries u32
BE); the id space is not masked. All four call sites updated
(gui_sx.c, gui_fltk.cpp, omnimsg.c, omni_demo.c); none of them
had used the returned id, so each passes NULL and keeps its
existing status logic, which is now correct.

Verification: all 7 host test suites pass. Builds: Ubuntu
console + FLTK GUI (CMake), Windows console (CMake/MinGW) and
GUI (manual MinGW recipe, 1,683,892 B), X68000 console and SX
- no new warnings (the SX build keeps its pre-existing kit
header and format-truncation warnings in untouched code).
Behavioural check on the Mac (scratch harness linking the
core, standing-server model): the very first send_offer call
generated id=3920905989 (0xe9b44705, top bit set) and returned
rc=0 with out_id=3920905989, matching the "[info] offered file
id=3920905989 ..." notice exactly; no "[error] offer failed".
Under the old API that call would have returned -374061307.
Refreshed your_files binaries: omnimsg.x 106,874 B
(md5 6e56dc56037f670af75d6c0cb6910ee0), omnimsg-sx.x
108,810 B (md5 6068475f145665f6573a0137040d4e2f). No
commit/push.

### Member list shows the local user (2026-11-30)

Members now includes this node itself. Since the
self-reception unification the core dropped own packets
entirely, so self never became a peer and the member list
showed only remote users. User decision (2026-11-30): show
self, as IP Messenger does.

IP Messenger comparison (from its public sources): IP
Messenger's member list DOES show the local user. Its
receive path has no self-skip: CheckSelfAlias drops only
alias copies (own identity arriving from a non-primary own
address), while own presence from the primary address is
registered via AddHost - the client even answers its own
BR_ENTRY with an ANSENTRY, refreshing the self entry. The
mechanism is loopback-dependent, though: if the stack never
returns the own broadcast, self never appears, and the entry
is subject to the same (manual-refresh) staleness handling
as any other.

omnimsg matches the visible behaviour and differs in
mechanism: the core registers its own entry LOCALLY during
omni_core_init() (self_register() in omni_core.c), so the
display is identical on every platform regardless of
broadcast loopback. Design points:

- The entry lives outside g_peers[] (new g_self_peer):
  peer_touch and the 135 s expiry sweep never touch it, so
  it cannot flap, be refreshed by packets, or expire. The
  self packet filter is unchanged - own packets are still
  dropped, so there is no double registration.
- omni_core_peer_count()/omni_core_peer_at() present it as
  index 0, ahead of the remote peers. omni_peer_info gained
  an is_self field so frontends can mark it.
- Address: the primary local address toward the first
  broadcast destination (the same address the send echo
  reports), falling back to the first local interface
  address (new sock_first_local_ip() in net_compat.h), and
  to 0.0.0.0 when neither can be determined. On X68000
  under INETD.X both probes report 0, so the entry shows
  0.0.0.0 there and frontends render a bare "(self)"
  without an address. (Unverified on real X68000 hardware,
  like the rest of the INETD behaviour.)
- No on_peers_changed is fired for the registration: it
  happens inside omni_core_init(), before the frontend's
  UI exists (the FLTK window is created after init), and
  every frontend renders the member list once after init.
- Demo safety: omni_demo's peer choice now skips the entry
  via is_self in addition to the existing local-address
  skip (the address test alone cannot recognise the entry
  when its address is 0.0.0.0). Role selection and state
  advancement are otherwise untouched and still keyed to
  the real peer.
- Frontends: FLTK renders "nick (ip) (self)" ("nick
  (self)" when the address is 0.0.0.0). SX draws nicks
  only, as for every member, so the self entry appears as
  its nick line unchanged. The console gained a /members
  command (it had no member listing before) with the same
  "(self)" marking.

No wire change: docs/protocol.md is untouched.

Verification: new host suite tests/test_self_entry.c
(self present after registration, remote peer follows
unmarked, expiry sweep removes the remote but never self)
plus all 7 existing suites pass. Builds, no new warnings:
Ubuntu console + FLTK GUI (CMake); Windows console
(CMake/MinGW) and GUI (manual MinGW recipe, 1,690,036 B,
md5 db37fb354f084f9ef51a3e527ed13a73); X68000 console
(106,932 B) and SX (108,586 B) - the SX build keeps its
pre-existing kit-header and gui_sx.c format-truncation
warnings in untouched code. Live check on the Mac
(scratch dir ~/omnimsg-selfcheck, console build): a single
instance (--nick SelfCheck, --broadcast 127.0.0.1) lists
"SelfCheck (127.0.0.1) (self)"; two instances on one port
(--nick Alpha / Beta, subnet broadcast) each list
themselves first with the Mac's LAN address
("Alpha (192.168.11.8) (self)", "Beta (192.168.11.8)
(self)") plus the other instance as a normal peer.
Refreshed your_files binaries: omnimsg.x 106,932 B
(md5 c42e216bb484b4521ab6e177afe5cc40), omnimsg-sx.x
108,586 B (md5 4db143ebfaea79e577573f761f31d11b). No
commit/push.

## 2026-11-30: INETD guest-as-server fixed by reverse-fetch offers

The X68000-as-server direction on pix68k + Keisoku Giken
INETD (inetd.x 1.20, elf2x68k libsocket) never worked: with
the shipping serve wait the guest went permanently silent
(srvtest-gui), and a plain blocking accept() wedged the same
way on the first SYN (inetd-block). This entry records the
root-cause probes, the falsified first hypothesis, and the
fix that replaces inbound serving on the X68000 build.

### Mechanism, as proven (pix68k GUI mode only; CI mode is
### invalid for receive tests - the input thread never runs)

Raw-probe runs (guest = srvprobe/srvprobe2/srvprobe3 on a
20 MB HD image, Windows orchestrator + en0 pcap;
artifacts in ~/workspace/omnivid-work/inetd-fix/):

1. Baseline is healthy: ARP, ICMP, UDP both ways and
   outbound TCP (guest as downloader) all work indefinitely.
2. The first inbound TCP SYN stops ALL of INETD's protocol
   processing permanently - no SYN-ACK, no RST, no ARP
   replies, no ICMP, no UDP delivery; outbound datagrams are
   swallowed (sendto keeps returning success, nothing reaches
   the wire). The application is told nothing: if it cycles
   through short driver calls it runs on happily for minutes
   (probe3 logged all 90 s of ticks as "sent"); if it is
   parked in a blocking receive, that call never returns.
3. The trigger does not depend on the application state or
   on a listener existing. Identical wedges were measured
   with the app (a) in a UDP pump loop that never calls
   accept (probe run 1 redo), (b) in a blocking accept
   (inetd-block runs 1-2), (c) in a blocking UDP recvfrom
   (probe run 2 / E4), (d) in the old 60 s poll() serve wait
   (srvtest-gui) - and (e) with NO listener at all: a single
   SYN to CLOSED port 9999, where the only correct answer is
   a RST, killed the stack the same way (probe3 / E1;
   baseline ping 4/4 and UDP echo OK immediately before,
   ping 0/4 and no echo after; the pcap shows the guest's
   last frame 0.3 s before the SYN and unanswered ARPs
   forever after).

So the handshake can never even begin, and NO accept-side
pattern (poll, blocking accept, non-blocking accept,
staying out of accept while a listener exists) can fix
guest-as-server: the SYN itself is the poison. The first
hypothesis of this investigation - keep the app out of
_TI_accept and the handshake would complete into the
backlog on its own - is falsified by (a)/(e): there is no
listener state in which an inbound SYN is survivable.
(~/workspace/omnivid-work/inetd-fix/PATCH-PLAN.md is
superseded; HYPOTHESIS.md kept for the record.)

A second, related landmine was found while verifying the
fix (below): after a successful OUTBOUND push transfer, the
fetcher's FIN arrived for a connection the guest had
already close()d - and wedged the stack identically (the
pcap shows the final data segment + guest FIN at one
instant, the peer's ACK, then the peer's FIN retransmitted
unanswered and ARP dead). Inbound segments that need a
connection-state transition for a block the application no
longer owns are the common shape of both failures; plain
ACKs to a closing block are harmless (every download ends
that way and the guest survives).

### The fix: reverse-fetch offers (wire change, protocol.md)

The X68000 build never listens, so it never needs an
inbound SYN:

- omni_core_send_offer() on __human68k__ registers the
  offer with tcp_port 0 and broadcasts it; it returns at
  once (previously it blocked up to 60 s in the serve wait;
  x68k_wait_and_serve_once and the OMNI_X68K_BLOCKING_ACCEPT
  experiment are deleted). Port 0 in OM2O now means
  "reverse-fetch offer" (the parser accepts 0; it rejected
  it before).
- A fetcher of a port-0 offer opens a temporary listener on
  an ephemeral port and broadcasts a new UDP packet
  OM2R|<id>|<ip>|<tcp_port>, re-sent every 5 s during a
  bounded 30 s wait. The connect-back address travels inside
  the packet (the fetcher's own address toward the server),
  so a relay that rewrites packet source addresses (hfsnet)
  cannot break the data path. The receive half of a download
  is shared with the pull path (receive_stream), so all
  checks (OM2D id/size match, .prt staging, never-overwrite
  naming) apply unchanged.
- The server core queues OM2R requests during the receive
  drain and executes them after it (same display-order
  discipline as deferred downloads): connect OUT to the
  fetcher, push the same OM2D stream serve_file_once sends
  after an OM2G (shared serve_send_stream), then WAIT for
  the fetcher to close before closing (revserve_drain_to_eof,
  5 s cap) so the fetcher's FIN is consumed as an EOF on a
  socket the application still owns - the ordering the
  download path has always had. One successful reverse serve
  consumes the offer (X68000 offers stay one-shot, as they
  were under the serve wait); a failed connect keeps it, so
  a re-sent OM2R retries.
- Desktop builds are unchanged as servers (standing listener
  + pull). An X68000 cannot FETCH a port-0 offer either (it
  would have to accept the push), so X68000-to-X68000 file
  transfer over INETD is not possible in either direction;
  over hfsnet the same reverse path is used for uniformity
  (outbound connections through the relay work exactly like
  downloads do). This limitation is stated in protocol.md.

Design comparison (repo rule): IP Messenger's sender
registers the attachment in its message and waits for the
receiver to connect inbound; its main window takes the
connection through a window-message accept event
(TcpEvent/FD_ACCEPT), so its message loop never blocks in
accept(), and the transfer itself runs on a worker thread.
omnimsg keeps that direction everywhere the platform
allows it (all desktop stacks). The reverse direction is a
deviation forced by the measured INETD behaviour above,
scoped to offers from Human68k builds (port 0); it is not a
preference for push over pull.

### Verification (all 2026-11-30, pix68k GUI mode + INETD)

- Harness level (srvharness2 = the production core +
  auto-offer of an 8192-byte pattern file; Windows python
  orchestrator winorch4.py doing the reverse fetch by hand):
  ack-before OK; offer arrived with tcp_port 0; reverse
  connection in 0.2 s; OM2D id/size/name correct; payload
  sha256 dbad062e...128d byte-identical; ping after 4/4;
  ack-after OK; guest OM0 after OK. SUMMARY all-true.
  (The first harness run without the drain-to-EOF step is
  what exposed the FIN landmine: download_ok=true but
  ping_after=0/4, ack_after=false.)
- Real frontends, guest as SERVER: SX GUI (demo mode,
  initiator at 192.168.11.11) + Windows FLTK GUI (demo
  mode, responder): all 7 script lines in canonical order,
  "[demo] demo complete" on the SX screen, and
  recv_demo-hello.txt on Windows with sha256
  eea588b3...869, byte-identical to the demo file body.
  (An earlier attempt at 192.168.11.12 failed for an
  unrelated reason: .12 is a real AirPlay receiver on this
  LAN, and the PC's neighbour entry sent the SYN-ACKs to
  the wrong MAC. Not a stack result; rerun at .11.)
- Real frontends, guest as DOWNLOADER (regression): SX GUI
  (demo responder at 192.168.11.22) + Windows GUI (demo
  initiator): full script, "[demo] demo complete", and the
  received demo file's bytes verified inside the written-
  back guest image.
- Builds, no new warnings: Ubuntu console + FLTK GUI
  (CMake); Windows console (MinGW cross, 294,733 B, md5
  262e7edb0541b2888beee1c1f1b4c213) and GUI (manual MinGW
  recipe, 1,686,769 B, md5 7cd7fca0b309978eb02b66242e889628);
  X68000 console (md5 c42e216bb484b4521ab6e177afe5cc40)
  and SX (md5 4db143ebfaea79e577573f761f31d11b) - the
  your_files copies carry the same hashes. All 7 host test
  suites pass (test_serialize, test_sjis, test_broadcast,
  test_presence, test_self_filter, test_deferred_get,
  test_filetransfer).

### Not verified

- Real X68000 hardware: everything above is pix68k. The
  vendor stack served for years on hardware, so the SYN
  wedge may be an emulator-timing interaction; the reverse
  path works regardless, but the claim "INETD wedges on
  inbound SYN" is an INETD x pix68k result, not an INETD
  result.
- hfsnet serving with the new path: not re-run live. The
  reverse path uses only broadcast UDP + outbound TCP, both
  proven on hfsnet by the download direction; the one
  hfsnet-specific unknown is the relay forwarding an
  outbound connection to an ephemeral port, which is an
  ordinary outbound connection from the relay's viewpoint.
- Whether a non-SYN inbound segment (e.g. a bare ACK) to a
  closed port also wedges the stack: untested; omnimsg
  cannot prevent stray inbound segments either way, and no
  part of the design depends on the answer.
- NetBSD/x68k: unaffected code path (POSIX listener), still
  unbuilt.

Full report with the probe-by-probe evidence:
~/workspace/omnivid-work/inetd-fix/REPORT.md. No commit/push.

## 2026-11-30: own address under INETD - one shared source

Three displays read "our own address": the member-list self
entry, the send echo's from-address, and the X68000 default
nick's "(ip)" suffix. Under INETD.X the nick suffix was lost
("Human68k" with no address, while hfsnet showed it), and the
self entry was assumed to be address-less there too. Measured
on pix68k GUI mode + INETD.X 1.20 (guest 192.168.11.22) with a
harness linking the real core, baseline vs fixed in one boot
(full log: ~/workspace/omnivid-work/addrprobe/plog.txt):

- The nick suffix had its own private probe in
  omni_core_init(): a throwaway UDP socket, connect() to the
  broadcast destination, then getsockname(). Reproduced in
  isolation in the harness: on an unbound socket under INETD
  that returns 0.0.0.0, so the suffix was silently skipped.
  (Desktop stacks assign the outgoing interface's address as
  the socket's local name on connect(); this stack only ever
  fills the local address in at bind() - the observable
  contract, matching the earlier in-tree finding that
  getsockname() here reports addresses for bound sockets
  only. The libsocket-internal half is inference: the
  toolchain ships libsocket as a binary only.)
- The self entry and the echo were NOT actually broken:
  their probes (sock_local_ip_toward / sock_first_local_ip)
  already read the TCPPACK interface list through the TI
  get_iface_list call, and the baseline run shows both
  carrying 192.168.11.22 under INETD. The "both probes
  report 0 under INETD" note written with the self entry was
  a stale assumption from Mac-only testing; it has been
  corrected in the code.

Fix: one shared source, own_primary_addr() in omni_core.c
(local address toward the first broadcast destination, else
the first local interface address, else 0), now used by all
three consumers; the nick block's getsockname() probe is
deleted. On X68000 both underlying probes are the TI walk,
so INETD and hfsnet take the identical path - hfsnet's guest
driver implements TI_get_iface_list and carries the same
"TCP/IP" resident block (guest/head.S, guest/hfsnet.c in
the hfsnet tree), so no hfsnet regression is possible from
the mechanism change (code-path argument; the ix68k rig was
busy with other work, so no live hfsnet re-run this time).
The X68000 reverse-fetch path also reads
sock_local_ip_toward() and is untouched. IP Messenger has
no equivalent of this issue (a platform-probe detail;
Windows getsockname() works there), so no design comparison
applies.

Fixed-run evidence (same boot): my_nick =
"Human68k(192.168.11.22)", self entry ip = 192.168.11.22
with the suffixed nick, echo on_chat ip = 192.168.11.22.

Verification: all 8 host suites pass. Builds, no new
warnings: Ubuntu console + FLTK GUI (CMake); Windows
console (CMake/MinGW, 299,860 B) and GUI (manual MinGW
recipe, 1,689,559 B, verification only, not deployed);
X68000 console (106,684 B) and SX (108,338 B; only the
pre-existing kit-header / gui_sx.c format warnings in
untouched code). Refreshed your_files binaries: omnimsg.x
106,684 B (md5 345cda495d9bda84bafdcfb6be034b2e),
omnimsg-sx.x 108,338 B (md5 0881211b2f9500f8ec6790cf5ead14be).
No commit/push.

## 2026-11-30: reverse-fetch verified live on hfsnet (ix68k rig)

The reverse-fetch path (previous entry's fix, written for
INETD) had never run on hfsnet, which presents the same TI
API to the guest. Verified live on the ix68k + hfsnet rig
(SX guest on the Mac, guest on-wire identity 192.168.11.8;
Windows GUI on DESKTOP-KC4KPMK, 192.168.11.15), with the
current tree on both sides: Windows GUI rebuilt with the
manual MinGW recipe (1,689,559 B, md5
4b46bd6f636555092a27722b754581a6, deployed to the PC);
omnimsg-sx.x rebuilt byte-identical to the shipped loose
binary (108,338 B, md5 0881211b2f9500f8ec6790cf5ead14be).
All 8 host suites pass. The rig used the dedupe host
variant (dual-homed Mac and PC on one /24); the product
hfsnet code was not touched.

Run 1, guest serves (demo mode both ends; the guest is
the initiator because 192.168.11.8 < 192.168.11.15): PASS.
All 7 demo lines in order, exactly once, on both logs;
"[demo] demo complete" on both sides. Windows log:
"reverse fetch: asking 192.168.11.8 to connect to
192.168.11.15:54693...", "reverse connection from
192.168.11.8", download complete. Host log at 13:10:13:
guest received the 34-byte OM2R, then OPEN + CONNECT
(result=1) and SEND 18 (OM2D header) + 14 (name) + 165
(body), RECV 0 (EOF drain), CLOSE. The hfsnet host
forwards the guest's OUTBOUND connection to the fetcher's
ephemeral port. Byte identity three ways: the file the
Windows side saved, the canonical demo body and the file
extracted from the written-back guest image all md5
e425634cdb6fb427931680d1f1729cfb. Post-transfer chat
exchanged both ways, exactly once each.

Run 2, desktop serves classic, guest fetches: PASS with
DATA2.TXT (333 B). Windows log: two "file connection from
192.168.11.8" (one per fetch); guest: "download complete:
recv_DATA2.TXT". Host log at 13:31:40: CONNECT result=1,
SEND 8 (OM2G + id), RECV 18 (header) + 342 (name + body).
The file extracted from the written-back image (stored
as RECV_DAT.TXT) is byte-identical to the source, md5
6384349d783d82e0e078b4ef184036d7. Post-transfer chat
exchanged both ways, exactly once each. So a guest fetch
from a classic desktop listener also works through
hfsnet: the guest only ever connects OUT, as designed.

Found on the way (not an hfsnet problem): the first
run-2 attempt offered WINSEND2.TXT and the guest failed
with "[error] too many existing files for WINSEND2.TXT"
after connecting and receiving the full stream (host log
13:25:54: RECV 377 = header + name + body). Cause: this
FD volume truncates file names to 8.3 (proof: DATA2.TXT
was stored as RECV_DAT.TXT; this morning's WINSEND.TXT
download is stored as RECV_WIN.TXT). Every never-
overwrite candidate for WINSEND2.TXT ("recv_WINSEND2",
"recv_WINSEND2_1", ... "_99") shares the 8-character
prefix RECV_WIN with that existing file, so all 100
existence probes hit it. A discriminator offer,
WINSEND3.TXT, failed with the same error exactly as
predicted (13:35:58), while the collision-free DATA2.TXT
succeeded. The core's Human68k naming assumes names
longer than the standard 8.3 form (counter placed after
character 8); on an 8.3 volume the counter is beyond the
truncation point and the scheme collapses whenever a
same-prefix recv_* file already exists. No fix adopted
here: the right scheme for 8.3 volumes (counter inside
the first 8 characters, or strict 8.3 naming on such
volumes) is a design decision left open. Volumes in
Human68k's own format, which accept the longer names,
are unaffected.

Rig left as found: guest image and hostdrv-a/OMNISX.X
restored to the pre-run copies, all test processes
stopped, the NetBSD ix68k instance untouched. No
commit/push.

## 2026-11-30: received-file naming is 8.3-safe on X68000

Defect (found live earlier the same day, see the hfsnet
entry above): the never-overwrite candidates
recv_<name>, recv_<name>_1 ... _99 assume names longer
than the standard Human68k 8.3 form. On a volume that
truncates to 8.3, every
candidate for WINSEND2.TXT collapsed onto the existing
RECV_WIN.TXT (from WINSEND.TXT) and the download failed
with "too many existing files" after the full stream had
arrived.

Fix (user direction: "name in 8.3 form"; X68000 builds
only, desktop naming unchanged). New header-only unit
src/recv_name.h generates the candidates in 8.3 form
from the start:

    R<stem><NN><ext>

- "R" marks the file as received (the old "recv_" prefix
  does not fit an 8.3 base alongside a counter).
- <stem> is the offered base name, SJIS-truncated to
  5 bytes (never splitting a double-byte character;
  "." and space become "_"), so stem + counter always
  fit the 8 base characters.
- <NN> is the never-overwrite counter 00-99, always
  present and INSIDE the 8 base characters, so all 100
  candidates are pairwise distinct by construction and
  no truncation can merge them.
- <ext> is the original extension (dot + at most
  3 bytes), split from the base at the last dot found
  by an SJIS-aware walk (never a trail byte).
- The in-progress file is R<stem>.PRT.
- After all 100 candidates, the same "too many existing
  files" error as before. Never overwrite, as before.

IP Messenger comparison (design rule): not applicable -
this is a host file-system naming detail of the X68000
port; IPMsg has no equivalent constraint.

tests/test_recv_name.c pins the generator: exact names
(WINSEND2.TXT -> RWINSE00.TXT; the SJIS name
"にほんご.bin" -> stem にほ (4 bytes) -> Rにほ00.bin),
every candidate <= 8.3, pairwise distinct, still
distinct under simulated 8.3 truncation, no split SJIS
characters, dot/space mapping, extension truncation,
counter clamping, the .PRT name. Host suites: 9/9 pass
(serialize, sjis, broadcast, presence, self_filter,
self_entry, deferred_get, recv_name, filetransfer).
Builds, no new warnings: Ubuntu console + FLTK GUI
(897,024 B, md5 34f41263f883952a488c720428addadd);
Windows console (305,544 B, md5
dcda229fc81b28b92d7e01199c7adb87) + GUI (1,690,071 B,
md5 d00a02a75829af6a6caa844d5fc19304); X68000 console
omnimsg.x 107,196 B md5 a05fef679457262719db37842e42585f
and SX omnimsg-sx.x 108,940 B md5
07744f92addfcb17a6eaf8954b7c15f3 (your_files copies
refreshed).

Live, ix68k + hfsnet (Mac SX guest, rig-only dedupe
host; guest FD image preloaded with this morning's
RECV_WIN.TXT - the exact collision precondition;
protocol-level offer fixture on the Windows PC):
- WINSEND2.TXT (347 B) -> RWINSE00.TXT, succeeds where
  the old scheme failed; bytes md5
  932e86c7a5313c8e40533fd73cfd91c0, identical.
- WINSEND3.TXT (333 B) -> RWINSE01.TXT (counter advanced
  past RWINSE00); md5 d012b2e1bd566c90bcdf9889cf0b1d4b,
  identical.
- FRESH1.TXT (500 B) -> RFRESH00.TXT; md5
  8fd0e6ca26b22e5c0f028875c02db210, identical.
Guest image and host OMNISX.X restored to the pre-run
copies afterwards; the NetBSD ix68k instance on the Mac
was not disturbed.

### pix68k pass (GUI mode + INETD, real frontends)

Same current build (reverse-fetch + Members self entry +
own_primary_addr + this 8.3 fix) re-verified on pix68k:

1. Members self entry / nickname suffix: SX guest on the
   20 MB HD image at 192.168.11.22 shows its own entry
   "SX-Window (192.168.11.22)" in Members before any peer
   appears (frame-dump capture). The Windows GUI's member
   list renders the same peer as "SX-Window(192.168.11.22)
   (192.168.11.22)", and its own self entry as
   "DESKTOP-KC4KPMK (192.168.11.15) (self)".
2. Demo both directions (SX demo mode <-> Windows GUI
   --demo, current GUI build md5 d00a02a75829af...):
   - Guest .22 (responder; Windows .15 initiates): all 7
     script lines in order on both logs, "[demo] demo
     complete" on both; Windows log shows "[info] file
     connection from 192.168.11.22" (guest connected OUT
     to the classic listener). The guest saved the demo
     file as Rdemo-00.txt on the HD image; sha256
     eea588b39f779b7c629f8939de2eee3aa1d0b2e21212bba62932686403154869,
     byte-identical to the expected demo body.
   - Guest .11 (initiator; guest serves): all 7 lines in
     order on the guest log, "[demo] demo complete";
     Windows fetched via reverse-fetch and its
     recv_demo-hello.txt hashes to the same sha256.
     Both sides alive afterwards in both directions.
     (The Windows-side log window for the .11 run sat
     behind the user's browser and was not captured; the
     guest log interleaves both sides' lines and the
     received file is byte-identical.)
3. 8.3 collision under INETD: FD image (8.3-truncating
   volume) with RECV_WIN.TXT (142 B) pre-placed and the
   current console core; the Windows fixture offered
   WINSEND2.TXT and the guest fetched it -> RWINSE00.TXT
   created next to the untouched RECV_WIN.TXT, md5
   932e86c7a5313c8e40533fd73cfd91c0, byte-identical,
   verified from the written-back image. The core's own
   notices in the guest log (HLOG.TXT): "receiving
   WINSEND2.TXT (347 bytes) -> RWINSE00.TXT", "download
   complete: RWINSE00.TXT".
   Driving note: the interactive console could not be
   driven under pix68k GUI mode - System Events queries
   hang against the emulator app (its window was not
   capturable either), and the console frontend does not
   consume redirected stdin (proven live: app online via
   GETCMD.TXT redirection, no fetch, /quit not executed).
   The fetch was therefore driven by a guest harness
   (getter.c, test tooling in the work dir) that links
   the production core and issues omni_core_get_deferred
   for the offer - the same pattern as the srvharness
   runs of the INETD investigation; the naming code under
   test is the core's receive path, shared by all
   frontends. OMNIMSG.X was omitted from this FD image
   to make room for the harness (GETTER.X 95,436 B).

Rig state afterwards: all test processes stopped on
Mac and PC, fixture task and files deleted, the NetBSD
ix68k instance untouched. No commit/push.

## 2026-11-30 evening: Windows <-> macOS GUI check (current builds)

Re-verification of the desktop pair with current-tree
builds was attempted; the network side checks out, but
driving the Mac GUI from the agent is currently blocked
(details below), so the GUI-driven transfers could not
be executed.

Builds (tree state: all code through the 8.3 fix; only
README.md changed afterwards):

- Windows GUI: fresh MinGW-cross build in the VM with
  the manual recipe, 1,690,071 B, md5
  cf2b355aeb11b4b24bdd6cf5d38ec1a3, deployed to
  E:\work\omni-pix68k\omnimsg-gui.exe (the previous
  d00a02a7 build is kept alongside as
  omnimsg-gui-d00a.exe). Same size as the d00a build;
  about 10% of bytes differ (build-environment noise -
  the sources are identical).
- macOS GUI: manual clang build on the Mac against
  FLTK 1.3.11 (~/ui-proto/fltk-1.3.11), 657,168 B, md5
  437553f66318e2e3960a31057333e032, in
  ~/omnimsg-winmac-build; run copy in ~/omni-winmac/.

Verified:

- Both GUIs launched with --broadcast 192.168.11.255.
  The Windows member list shows "DESKTOP-KC4KPMK
  (192.168.11.15) (self)" and "A1993 (192.168.11.8)",
  and the peer entry stayed fresh well past the 135 s
  expiry, so the Mac instance's presence reaches
  Windows with the current builds.
- Windows -> Mac chat: "hello mac from windows" sent
  from the Windows GUI; the core echo appears exactly
  once in the Windows log. (Its display on the Mac
  side is unverifiable - see the blocker.)

Blocker: the Mac GUI cannot be seen or driven by the
omni-vid drive agent. The FLTK app itself runs
(frontmost; CGWindowList reports its window at (0,25),
720x548, onscreen), but agent screenshots show only
the wallpaper (other applications' windows blanked),
screencapture -l of the window fails, System Events
returns -1719 (Accessibility not granted to
osascript), and CGEvent clicks/keys posted by the
agent's helpers do not reach the app (two Mac->Windows
chat attempts; nothing arrived on Windows). This
matches the TCC grants for the agent/helper context
having been lost; the si_driver bridge works precisely
because it is a signed, never-rebuilt binary whose
grants persist. A new driver binary would need fresh
grants in System Settings on the Mac, which cannot be
done remotely. (The com.renatus.omni-scshot agent was
not touched, per instruction.)

Consequences: the GUI-driven file transfers (Get on
the Mac for Windows -> Mac, Offer on the Mac for
Mac -> Windows) and the Mac -> Windows chat could not
be executed, so there is no SHA-256 transfer evidence
for this pair with the current builds. The desktop
transfer path itself is unchanged since the
2026-11-27 Win<->Mac verification (both directions,
SHA-256 match). Test payloads WIN2MAC.TXT and
MAC2WIN.TXT (3,121 B each; sha256 cbe3735c... and
77c7c488...) remain in the two run directories for a
retry.

Video: VNC (TCP 5900) is enabled on the Mac and
reachable from the PC; TigerVNC viewer 1.14.1
(placed at E:\work\vncviewer.exe) connects, but macOS
Screen Sharing demands the Mac account's
username/password (auth dialog observed on the PC),
so the composite recording cannot proceed without
the user. Options: the user enters the Screen Sharing
password on the PC once; or the omni-vid context's
TCC permissions (Screen Recording + Accessibility)
are granted again in System Settings, which would
also unblock the functional test above; or a
Windows-side-only composition.

Rig changes left in place: the PC drive script gained
startvnc/killvnc actions and run-job.ps1 an optional
third parameter (backup omni-vid-drive.ps1.bak-
20261130); the Mac mac-drive.sh gained startgui/
killgui/gfront/gwininfo/gwinmove/allwin actions
(backup mac-drive.sh.bak-20261130) - note the
agent-route startgui instance never showed a usable
window; the LaunchServices bundle route was used for
the test instance. All test processes stopped
afterwards. No commit/push.

## 2026-11-30 late evening: Win <-> Mac demo video (Windows-side only)

The user chose the Windows-side-only composition:
both GUIs ran in demo mode (`--demo --broadcast
192.168.11.255`) and only the PC's left screen was
recorded; the Windows log shows both sides. The Mac
(192.168.11.8) is the initiator, the PC the responder,
so the on-camera transfer is Mac -> Windows.

Discovery asymmetry found on the way: when the PC
starts first, the Mac learns the PC only from the
PC's periodic OM0 (45 s cadence) - the PC's unicast
fast-response OM0 was never learned from (four takes;
the Mac's first script line always arrived at the
PC's next periodic OM0 plus the 2 s greet delay), so
the responder's 20 s demo wait expired before the
first line. Starting the Mac first, or phasing its
start to the PC's OM0 cycle, completes the run;
peers are also learned from OM1, so the responder
picks the peer up from the first chat line itself.

Final take: the full 7-line script in order in the
Windows log, the offer (demo-hello.txt, 165 B)
downloaded by the responder, "[demo] demo complete";
the received file's SHA-256 matches the Mac's
original (eea588b3...). Deliverable:
omnimsg-demo-win-mac-2026-11-30.mp4 (21 s, cropped
to the GUI window; kept with the user's files, not
in the repo). The first two completed takes lost
the line-by-line progression in the gdigrab capture
of the launch burst; the delivered take starts the
Windows GUI first so the exchange plays on the
already-open window.

Rig changes: the Mac mac-drive.sh gained a
startguidemo action (backup
mac-drive.sh.bak-demo-20261130). NSAppSleepDisabled
was tried as a countermeasure and removed again -
it was not the cause. No commit/push for this entry.

## 2026-12-01: application icon set; embedded in the Windows GUI

The user supplied a finished icon set (a retro CRT
monitor in deep navy with two overlapping speech
bubbles, cyan in front and blue behind, on a
transparent background). It is now in the repo under
`assets/`, mirroring the supplied layout:
`assets/omnimsg.ico` (19 sizes, 16..256, 32bpp),
`assets/omnimsg.svg`, `assets/omnimsg.ai`, and
`assets/PNG/omnimsg-<size>.png` (20 sizes, 16..512).
The copies are byte-identical to the supplied files
(md5 checked).

Windows GUI embedding: `omnimsg-gui.rc` at the repo
root declares `IDI_ICON1 ICON "assets/omnimsg.ico"`,
and CMakeLists.txt adds it to the omnimsg-gui target
with target_sources on WIN32 only, so MSVC and MinGW
CMake builds embed it as the executable icon. The
manual MinGW recipe (see "Windows GUI cross build")
gained the matching windres step: compile the .rc to
a COFF object and add it to the link line.

Verified in the Muse VM: the persistent MinGW
windres compiles omnimsg-gui.rc cleanly, and objdump
of the resulting object shows a .rsrc directory with
RT_ICON (type 3, 19 entries, one per ICO size) and
RT_GROUP_ICON (type 14). A Linux CMake configure +
build is unaffected (console builds as before), and
all nine host tests in AGENTS.md pass.

Not verified at the time of writing: a full Windows
GUI link with the icon embedded (there is no Windows
FLTK build in this VM), and the icon's appearance in
Explorer / the taskbar.

Follow-up (2026-12-01): the icon set, the embedding
and the README headings were committed and pushed
(15f43bb, 8e3db9f, 207cdb8). The CI windows workflow
now links the GUI with the icon resource on every
push (see the next entry), so the link itself is
verified; the icon's appearance in Explorer / the
taskbar is still unverified.

## 2026-12-01: CI builds the GUI on all desktop platforms

The per-push workflows (windows, macos, ubuntu) now
provision FLTK 1.3.11 from the same SHA-256-verified
upstream archive as release.yml and build both the
console and the GUI frontend, failing the job if the
GUI binary is missing. Before this change they built
the console only, because no FLTK was installed on
the runners.

Windows uses the MSYS2/MinGW route of release.yml
and of the documented local recipe: an MSVC build of
FLTK was tried first, but its build step did not
finish on the runner (cancelled after about 30
minutes), so the workflow was switched to the proven
route. Its GUI step embeds the application icon with
windres, and release.yml's Windows GUI recipe gained
the same windres step (2bde1b1), so the released GUI
executable carries the icon too.

Verified: all three per-push workflows pass with the
GUI built, at 2bde1b1. A release-verify branch run
then passed all four release build jobs, and v0.1.1
was tagged and published from 2520bd8. The shipped
Windows omnimsg-gui.exe was checked after the
release: its .rsrc resource directory holds RT_ICON
with 19 entries, one per size in omnimsg.ico.

## 2026-12-01: bilingual README in the X68000 release package

At the user's request, the X68000 release ZIP now carries
the package README in both English and Japanese, as two
files: README-x68000.txt (English) and
README-x68000-ja.txt (Japanese).

The texts live in the repository as UTF-8 sources under
packaging/x68000/, instead of being generated by a heredoc
inside release.yml. At packaging time the workflow converts
them for reading on the X68000 itself: the English file is
written as ASCII with CRLF line endings, and the Japanese
file is converted from UTF-8 to Shift_JIS (CP932, via iconv)
with CRLF line endings.

Both texts have the same structure: contents, requirements
(TCP/IP driver resident; the CONFIG.SYS PROCESS line that
INETD.X needs; a normal SX-WINDOW ver3.1 environment for
the SX version), how to run the console and SX versions,
the reverse-fetch file-transfer rules (including that
X68000-to-X68000 transfer is not possible and that received
files are saved under 8.3 R<name><number> names), the
Shift_JIS wire text note, and the SX license and source
pointers.

Verified locally: the packaging conversion was run by hand;
the English output is pure ASCII with CRLF only, the
Japanese output decodes as CP932 with CRLF only and
round-trips to the source text, and release.yml parses as
YAML.

Release verification: a release-verify branch run passed
all four build jobs, and its X68000 artifact was downloaded
and checked - the ZIP holds both READMEs at the converted
sizes (English 4,276 bytes, Japanese 4,329 bytes). v0.1.2
was then tagged from 8eab65b and published; the shipped
omnimsg-x68000-v0.1.2.zip was downloaded from the Release
and checked again: omnimsg.x (107,104 bytes), omnimsg-sx.x
(108,848 bytes), SX-LICENSE.txt, README-x68000.txt (ASCII,
CRLF only) and README-x68000-ja.txt (CP932, CRLF only),
both READMEs carrying the full text including the
CONFIG.SYS PROCESS line and the reverse-fetch notes.

## 2026-12-01: the MSVC FLTK "hang" was the runner's tar, not MSBuild

Follow-up to the CI entry above: the MSVC build of FLTK
that "did not finish" was investigated, and the build was
never the problem. In the original run (46563853922) the
"Build FLTK (MSVC)" step produced no output at all for
26m46s, because every command before CMake in that step
is silent - and the silent command that never returned
was `tar -xjf`.

On the windows-2022 runner, `tar` in PowerShell resolves
to C:\Windows\System32\tar.exe (bsdtar / libarchive
3.8.9), whose build has no built-in bzip2 support. It
extracts a pre-decompressed plain .tar in under a second
and small .tar.bz2 files instantly, but stalls inside
the bzip2 path on the full-size FLTK 1.3.11 archive
before writing a single file (bisected in runs
46582644061 and 46583181731). Extractors that work on the
same archive: `cmake -E tar xjf` (about a second), 7-Zip,
and GNU tar - which is why the MSYS2 route never hit
this: there `tar` is GNU tar.

With extraction done by CMake, the original MSVC route
is fast: FLTK (Visual Studio 17 2022 generator, -j)
configures, builds and installs in 77 seconds, and the
omnimsg console and GUI follow (the icon .rc is handled
by CMake natively, no windres recipe needed).

The windows workflow is therefore back on MSVC
(eec3d99, cherry-picked from the msvc-diag investigation
branch): extraction via `cmake -E tar xjf`, a download
retry (one transient proxy error was seen during the
diagnosis), per-step timeouts, and a header comment
documenting the bsdtar pitfall. The fixed workflow was
proven green twice on the investigation branch (runs
46583599991 and 46583855984, about 2 minutes each).

release.yml is unchanged: its Windows job runs inside
MSYS2 (GNU tar), so it was never affected, and whether
the released Windows binaries should also switch from
MinGW to MSVC builds is a separate decision.

## 2026-12-01 (later) - Release Windows build moves to MSVC with the static runtime (v0.1.3)

At the user's direction, the release workflow's Windows job now uses
the same MSVC route as the per-push windows workflow (Visual Studio
2022 generator, FLTK extracted with `cmake -E tar`), replacing the
MSYS2/MinGW job with its manual GUI recipe. Both FLTK and the app
link the static MSVC runtime (/MT), so the shipped binaries keep the
MinGW builds' property of running without a VC++ redistributable
installed. Two details mattered:

- FLTK 1.3.11's CMake ignores a plain CMAKE_MSVC_RUNTIME_LIBRARY
  request: CMake/options.cmake sets the variable itself from its own
  FLTK_MSVC_RUNTIME_DLL option (default ON, i.e. /MD). The FLTK
  configure therefore passes -DFLTK_MSVC_RUNTIME_DLL=OFF; without it
  the GUI link fails with __imp_* unresolved externals against the
  /MT app objects (first /MT attempt, run 46586157533).
- Both workflows now verify the result in-job: neither exe may
  contain a VCRUNTIME140 / MSVCP140 / UCRTBASE import.

Verified end to end: the per-push windows run 46586473046 passed
with the CRT check; a release rehearsal (release-verify/msvc-mt,
run 46586756510) passed all four build jobs and its Windows artifact
was inspected offline (imports limited to Windows system DLLs;
RT_ICON with 19 entries). v0.1.3 was tagged at 5b8d95c and release
run 46587158170 then failed only in the x68000 job for an unrelated
reason (next entry), so the tag was moved to c9182b2 and re-run:
release run 46588710766 succeeded in all five jobs and v0.1.3 was
published. Post-release check of omnimsg-windows-x64-v0.1.3.zip:
omnimsg.exe 199,168 bytes and omnimsg-gui.exe 687,616 bytes (the
MinGW GUI binary was 1,717,317 bytes), imports limited to system
DLLs, RT_ICON 19 entries. The documented local MinGW cross-build
recipe above remains available for local builds; the release no
longer uses it.

## 2026-12-01 (later) - SXREF repinned after the elf2x68k-sx history rewrite

The first v0.1.3 release run failed in the x68000 job with
"fatal: unable to read tree (00e597e...)": the elf2x68k-sx history
was rewritten on 2026-12-01 (a documentation cleanup in that
repository, force-pushed; the tip tree is unchanged), which orphaned
the commit sx/build_sx.sh pinned as SXREF, so a fresh clone could no
longer check it out. SXREF now pins the rewritten history's head,
90cbe9bdefc920e6d9b15c650b9ef01471fa25f6, whose tree still carries
the fetch-at-build flow (samples/fetch_sxlib.sh, build_glue.sh).
A rehearsal (release-verify/msvc-mt2, run 46588115660) passed all
four jobs with omnimsg.x byte-size-identical to v0.1.2 (107,104
bytes) and omnimsg-sx.x at 108,952 bytes, and the re-tagged v0.1.3
release (above) shipped the same X68000 package. Note the standing
risk: another history rewrite in elf2x68k-sx would orphan the pin
again; the failure mode is loud (the release x68000 job fails at
checkout), never silent.

## 2026-12-01 - NetBSD/x68k distribution, phase 1 preparation

The user decided to also distribute a NetBSD/x68k build. Plan, in
phases: (1) console build inside a prepared NetBSD guest on the
Mac pix68k rig, LAN verification against the Mac/Windows builds,
and a manually attached release asset; (2) the FLTK GUI on the
same guest (pkgsrc fltk13); (3) only if the cadence ever justifies
it, a self-hosted runner on the Mac. A GitHub-hosted build is not
planned: there is no hosted NetBSD/m68k environment, the guest
image is ~2 GB, and LAN verification needs pcap privileges.

Source audit for NetBSD (no changes needed): the POSIX path is
generic - iconv, getifaddrs, poll and BSD sockets are all in the
NetBSD base system, and CMake links a separate iconv library only
on macOS. Byte order is already covered by design and by the
X68000 builds (byte-wise serialisation in net_serialize.h; m68k
and 68000 are both big-endian). Two things to watch at the first
native build: NetBSD's iconv() declares its input pointer as
const char ** (glibc: char **), which may warn but should not
error; and whether the base iconv accepts the "SHIFT_JIS" encoding
name at run time (nickname/chat conversion check).

Guest build (console, base cc only): netbsd/build_console.sh
produces ./omnimsg-netbsd from src/omnimsg.c + src/omni_core.c.
Verification checklist for the rig session, once the golden image
(fixed IP, working write-back) is ready on the NetBSD side:
build with the script; start it and confirm the peer list shows
the Mac/Windows instances (presence both ways); chat both ways
including a Japanese line (exercises iconv both directions);
file offer + /get both ways with a checksum match; then package
omnimsg-netbsd-x68k-<tag>.zip with a short README and attach it
to the current release manually.

## 2026-12-02 - NetBSD package: bundle the Noto Sans CJK font

Font test on the NetBSD guest (pix68k rig, report in the NetBSD
work notes): the GUI resolves fonts through Xft/fontconfig.
With no Japanese font, fc-match falls back to Luxi Sans and
Japanese text draws as blank glyphs. Placing the single-file
NotoSansCJKjp-Regular.otf (16,467,736 bytes, from the official
notofonts/noto-cjk repository) into /usr/X11R7/lib/X11/fonts/TTF
and running fc-cache makes the GUI's existing "Noto Sans CJK JP"
request resolve exactly, and Japanese renders (verified with a
Japanese nickname on the members list and the log banner).
An IPAex-only install does not fix it (the family-name request
is not substituted), though IPAex plus a fontconfig alias for
"Noto Sans CJK JP" also works.

User decision: bundle the Noto font itself in the NetBSD
package. packaging/netbsd/ now holds README-netbsd.txt and
FONT-LICENSE.txt (the font's (c) 2014-2021 Adobe notice plus
the SIL Open Font License 1.1 text; the font file itself states
the OFL in its name table). netbsd/make_package.sh assembles
omnimsg-netbsd-x68k-<version>.zip from guest-built binaries
plus the font, fetching the font from the official repository
and verifying SHA-256
68a3fc98800b2a27b371f2fb79991daf3633bd89309d4ffaa6946fd587f375b5
(the font is not committed to git). Remaining step: take the
current guest binaries (console + GUI, main 107e7a0) from the
NetBSD rig, run the script, and attach the zip to a release.

## 2026-12-02 - NetBSD package assembled

Guest binaries received from the NetBSD rig and verified:
console 46,424 bytes (SHA-256 b3766849...), GUI 68,672 bytes
(e8acb6c3...), both NetBSD 11.1 m68k ELF. Provenance checked on
the rig: the guest source tree's seven files hash-match the
repository blobs at 107e7a0 (including the iconv patch); the
console was rebuilt in the guest with netbsd/build_console.sh
(two builds, identical hash). netbsd/make_package.sh produced
omnimsg-netbsd-x68k-v0.1.3+107e7a0.zip (13,698,802 bytes):
omnimsg, omnimsg-gui, NotoSansCJKjp-Regular.otf (hash matches
the pin), FONT-LICENSE.txt, README-netbsd.txt, all re-verified
after extraction. The version label is provisional (binaries
are v0.1.3 plus the iconv patch from main); attaching the zip
to a GitHub release awaits the user's instruction.

Addendum: on the user's instruction the zip was attached to
the existing v0.1.3 release as omnimsg-netbsd-x68k-v0.1.3.zip
(same bytes), and the release notes gained a dated addendum
explaining the NetBSD build's provenance (main 107e7a0) and
the bundled font. The release now carries five platform zips.

## 2026-12-02 - README: note the GUI's Japanese font requirement

At the user's prompt: the Linux GUI specifies "Noto Sans CJK JP"
and only ever ran on hosts that already had it (this VM has
fonts-noto-cjk installed), so a font-less Linux install would
show the same blank-glyph symptom the NetBSD guest had, with
nothing in the README about it. A standard Ubuntu Desktop
install does include fonts-noto-cjk, so no bundling is needed
there; both READMEs now state the requirement and the
`sudo apt install fonts-noto-cjk` remedy, and note that the
NetBSD/x68k package bundles the font.

## 2026-12-02 - README: NetBSD/x68k platform coverage

The READMEs mentioned NetBSD only in the Build section's GUI
and font paragraphs; the platform list at the top and the
Download list did not include it even though the v0.1.3
release carries the package. Both READMEs now list
NetBSD/x68k in the platform list and the Download list, and
the Build section has a NetBSD/x68k subsection (console via
netbsd/build_console.sh, GUI via the CMake steps with pkgsrc
FLTK, package via netbsd/make_package.sh). The NetBSD demo
GIF (docs/demo-netbsd-windows.gif) also sits under the
SX-Window one.

Reminder for future releases: the NetBSD package is built
natively in a guest and attached to a release by hand (as
done for v0.1.3); release.yml does not produce it. When
cutting a new release, build and attach the NetBSD zip too,
or the Download list will overstate what the release holds.

## 2026-12-24 - SX-Window file picker panel

The SX frontend gained a file picker: an "Attach..." button on
the status line (or the `/attach` command) opens an in-window
panel over the members/log area with a drive row (DOS GETDPB
scan), 10 entries per page (directories first via TSFiles/
TSNFiles attribute filtering, then files with sizes, ".."
parent entry, 1024-entry cap), single-click directory entry /
file selection, Send/Enter to confirm, Cancel/ESC to abort,
cursor-key selection. The design follows SFGetFile from the
C MAGAZINE serial on SX-Window programming (originally by
Koichi Yamamoto, generalized by Tomooki Yoshino); the
implementation is original and uses no appendix code (user
decision 2026-12-24). Acknowledgements added to both READMEs.
The core is unchanged; confirming calls
`omni_core_send_offer()`. The main loop keeps polling while
the panel is open.

Verified: VM-local pix68k (SX HD image, INETD) screenshots of
the main window, the open panel, DOCS navigation, and Cancel
restoring the main window pixel-identically; selecting a file
issued an offer. Windows: pix68k on DESKTOP-KC4KPMK (scripted
input) picked DOCS/NOTE.TXT from the panel and the Windows GUI
received it via Get, SHA-256 matched
(f09d80d2...116ee); left-screen recording edited by cuts only
(omnimsg-sx-picker-windows-20261224.mp4). macOS: a console
build on the Mac mini received the same SX offer and
downloaded NOTE.TXT with matching SHA-256 (reverse-fetch).
Not verified: mouse operation of the panel (synthetic clicks
did not capture the mouse in the Windows pix68k window; the
click hit-testing is implemented but unexercised), real
X68000 hardware, and the Mac GUI (console only). Cursor keys
must be told apart by scan code in SX events (cursor-down
carries ascii 0x1b, the same as ESC; down = code 0x3e).
Inverted text did not render in this graph setup, so the
selection and current drive are shown with frames instead.

Redraw flicker fix (same day, after the user pointed at the
~22 s mark of the Windows video, where each scripted
cursor-down erased and redrew the whole panel): the picker
repaint is split into subregions (header/path, drive row,
entry list, selected name/buttons) with the panel and list
frames as chrome painted once on open; a selection move
repaints only the two rows whose frame changes plus the
selected-name line, and a clamped move repaints nothing.
Members/log updates while the panel is open are deferred
instead of repainting the panel. A burst of key events
without an idle gap coalesces into one picker repaint at
the final selection (capped at 16 keys). Verified on
VM-local pix68k: panel open, cursor-down selection, DOCS
navigation, and Cancel restoring the main window
pixel-identically (screenshots
omnimsg-sx-picker-*-20261224-v2.png).
Windows video retaken window-only (guest screen and GUI
window crops, no desktop/taskbar): omnimsg-sx-picker-
windows-20261224-v2.mp4, 20 s; the navigation burst shows
no blank panel frame, and NOTE.TXT again arrived with
matching SHA-256. The v1 video was deleted at the user's
request. macOS: the FLTK GUI (existing Dec 1 build) was
launched over SSH, received the SX picker's NOTE.TXT
offer, and Get (driven by keyboard focus, synthetic mouse
clicks did not land) downloaded it with matching SHA-256
(f09d80d2...116ee). A Mac video was attempted but SSH
screencapture returns wallpaper and menu bar only (TCC),
so no Mac video was made; the Terminal-window and
LaunchAgent routes remain off-limits.

## 2026-12-25 - v0.1.4 release

Released v0.1.4 (tag on 84c96ba) addressing the pre-release
concerns raised the same day:

- macos CI: the 2026-12-24 push run (51601567222) had been
  cancelled after 15 minutes (runner stall); the rerun and the
  new push runs (windows/macos/ubuntu) all passed.
- X68000 package READMEs (English and Japanese) now document
  the SX Attach... button and /attach alongside /send; they
  previously said there is no file picker.
- The SX demo GIF (docs/demo-windows-sx.gif) was remade from
  the 2026-12-24 picker video: 1200x462, 835,717 bytes,
  SX-Window/Windows label band matching the NetBSD GIF.
- SXREF repinned from 65e3c31 to elf2x68k-sx main 42b57dc
  after building omnimsg-sx.x at both refs locally and
  confirming byte identity (114,142 bytes, md5
  ef7dfe3417960fc7c759d5c26fd49e06 at both).
- Release rehearsal on release-verify/v0.1.4 (run
  51725799499): windows/macos/ubuntu/x68000 all passed.
  Tag run 51726280555 published the Release with 4 assets
  (windows 536,630 / macos 706,752 / ubuntu 424,384 /
  x68000 123,050 bytes).
- NetBSD/x68k zip attached by hand as usual: guest-rebuilt
  binaries (omnimsg 46,424 bytes, omnimsg-gui 68,672 bytes;
  SHA-256 identical to the 2026-12-02 build, as the
  NetBSD-relevant sources are unchanged since 107e7a0 apart
  from a comment), assembled with netbsd/make_package.sh,
  omnimsg-netbsd-x68k-v0.1.4.zip 13,698,802 bytes. The
  Release now has 5 assets.
- The stale msvc-diag remote branch was deleted (its final
  commit had been cherry-picked into main; the rest were
  diagnostic probes).

Unverified, as before: picker mouse operation and real
X68000 hardware.

## 2026-12-27 - macOS GUI packaged as omnimsg.app

The macOS GUI now ships as an application bundle. The zip
holds omnimsg.app (universal GUI), the console binary,
README.md and FLTK-LICENSE.txt, packed with ditto so the
bundle signature survives.

- packaging/macos/make_app.sh assembles the bundle:
  Info.plist from packaging/macos/Info.plist (bundle
  identifier io.github.renatus-novus-x.omnimsg,
  LSMinimumSystemVersion 10.13, NSLocalNetworkUsageDescription
  for the local-network permission prompt, version substituted
  from the tag; non-version builds get 0.0.0), omnimsg.icns
  generated from assets/PNG via iconutil (the 512@2x entry is
  upscaled from the 512px PNG; there is no 1024px source),
  ad-hoc codesign with --verify --deep --strict. No Developer
  ID and no notarization: first launch of a downloaded copy
  needs right-click > Open, and each build's new ad-hoc
  signature voids the previous build's firewall allowance.
- macos.yml assembles and verifies the bundle on every push;
  release.yml packages it.
- Finder launches start with "/" as the working directory,
  where received files cannot be written. The macOS GUI now
  moves to ~/Downloads (or $HOME) when the working directory
  is "/" or not writable (src/workdir_fallback.h, pure
  decision function, tests/test_workdir.c; 10 host tests
  pass). Console and other platforms unchanged.
- CI green: windows 52092051873, ubuntu 52092051795,
  macos 52092051700 (bundle assembly included).
- Release rehearsal on release-verify/v0.1.5-test (run
  52093020686): windows/macos/ubuntu/x68000 all passed,
  release job skipped as designed. The macos artifact was
  inspected: dist/omnimsg.app with Info.plist (version
  0.0.0 placeholder), universal omnimsg-gui, omnimsg.icns
  (509,902 bytes), _CodeSignature; console binary, README
  and FLTK-LICENSE.txt beside it; no bare omnimsg-gui.
- Real Mac (Intel Mac mini) check: the rehearsal .app was
  copied over, codesign --verify and plutil -lint passed,
  `open` launched it, its working directory was
  ~/Downloads (fallback working) and UDP 24250 was bound.
  A demo-mode pair against the Windows GUI (rehearsal
  build) completed: demo-hello.txt was created in
  ~/Downloads (165 bytes) and Windows received it
  byte-identical (SHA-256
  eea588b39f779b7c629f8939de2eee3aa1d0b2e21212bba62932686403154869
  on both sides). Test processes and files were cleaned up.

Unverified: Finder double-click by hand, the Gatekeeper
dialog on a quarantined download, the local-network
permission dialog's first appearance (launch was over SSH),
Apple Silicon execution (arm64 slice present, Intel only
verified), and a file received into ~/Downloads by the
.app itself (the Mac was the demo initiator; its working
directory and demo-file creation in ~/Downloads are the
evidence for the receive path). No tag or Release was made;
this ships with the next release.

## 2026-12-27 - v0.1.4 macOS asset replaced with the .app package

At the user's instruction, only the macOS asset of the v0.1.4
Release was replaced in place with the .app package; the other
four assets are unchanged and no new tag was made. The package
came from the release rehearsal artifact (run 52093020686,
built from main f587718, so it includes the .app support and
the ~/Downloads workdir fallback that the v0.1.4 tag predates):
on the Intel Mac mini the bundle version was set from the
0.0.0 rehearsal placeholder to 0.1.4 (PlistBuddy), the bundle
re-signed ad-hoc (codesign --force --deep --sign -, verified
--deep --strict), and the dist tree re-packed with ditto as
omnimsg-macos-universal-v0.1.4.zip (1,212,173 bytes, SHA-256
8700f6a094d3d35e39ec90dce933fc037d8b87ff4c2732d8a758435be7484bf6).
Checked before upload: bundle structure, plutil -lint,
executable bits in the zip, universal x86_64+arm64 slices for
both binaries, Info.plist version 0.1.4 with
NSLocalNetworkUsageDescription, and the iconutil-generated
icns entry types (ic04/ic05 for the small sizes, no icp4/icp5
PNG entries). Uploaded with gh release upload --clobber; a
dated EN/JA note was appended to the release notes. After
upload the asset was re-downloaded (SHA-256 match), unpacked
on the Mac mini (plist version 0.1.4, signature verify OK),
launched with `open` (process up, UDP 24250 bound) and closed
again; test files were removed.

Unverified: Gatekeeper dialog on a quarantined download,
Finder double-click by hand, Apple Silicon execution.

## 2026-12-28 - Chat message-ID deduplication (dual-homed LAN)

User report (screenshot, 2026-12-28 02:34): a chat line sent
from the Windows PC displayed twice on the macOS GUI. Both
machines are dual-homed (wired + Wi-Fi on 192.168.11.0/24), so
one broadcast is delivered once per interface pair; Members
already deduped by (IP, nick) but chat had no identifier, so
the receiver could not tell a duplicate delivery from the
same text sent twice.

Design, following IP Messenger (its packets carry a packet
number and the receiver caches seen packets): chat is now
OM1|<nick>|#<msgid>|<text>, msgid being 16 hex digits - a
random per-process boot value plus a per-message sequence.
Receivers keep a bounded ring cache of 128 seen (nick, msgid)
pairs and drop repeats; the nick, not the source address, is
in the key because copies may arrive from the sender's other
interface address. The boot value prevents a restarted
sender's sequence colliding with cached pairs. Identical text
sent twice carries different msgids and displays twice. The
self echo is not cached (own packets are dropped by the self
filter first); demo lines and --send go through
omni_core_send_chat() and get fresh IDs like any send.

Compatibility: legacy OM1|<nick>|<text> is still accepted and
displayed, undeduplicated. A legacy client receiving the new
form shows "#<msgid>|<text>" as the body - a cosmetic wart in
mixed-version use, chosen over a new packet tag (legacy
clients would print it as a raw unknown packet and stop
learning presence from chat) and over a trailing ID field
(same wart, plus ambiguity with '|' in the body). A legacy
body literally starting "#<16 hex digits>|" would be read as
a msgid; accepted as vanishingly unlikely.

OM0/OM2O checked for the same effect. OM0: peer table keyed
(IP, nick) absorbs same-address duplicates and the fast
response fires only on newly learned peers, so no double
reply; a sender heard from two addresses still appears as
two members (unchanged, deliberate - nick-only keying would
collapse distinct same-nick machines). OM2O: duplicate
deliveries did re-fire on_offer (duplicate offer log lines)
and, from the sender's other address, registered a second
offer entry. Fixed: offer_add_remote() now matches by
(nick, id), refreshes the stored host, and reports whether
the offer is new; on_offer fires only for new offers.

Verification: new tests/test_msg_dedupe.c (round trip, '|' in
body, duplicate drop, same text/new ID kept, other nick kept,
boot-value separation, legacy accepted, id-lookalike bodies
stay legacy, cache eviction bound, duplicate offers from both
interface addresses register once); all 11 host tests pass.
VM console build, Human68k console (omnimsg.x 107,708 bytes)
and SX build (omnimsg-sx.x 114,650 bytes) compile; the VM has
no FLTK, so the GUI build is covered by CI. Live check on the
dual-homed Mac mini (console build, test port 24260, user's
GUI on 24250 untouched): the same msgid packet injected via
broadcast and both interface unicasts displayed once; a
legacy packet injected twice displayed three times (broadcast
itself arrived twice - the original bug, still visible for
legacy senders); the same text sent twice via --send
displayed twice. Test processes/files removed afterwards.

Unverified: Windows GUI sender to macOS GUI receiver with
both on the new build (the reporter's exact setup; needs a
release or a hand-deployed Windows build), real X68000
hardware.

### Cross-platform verification (2026-12-28, user instruction)

- macOS (Intel Mac mini, console build of current main, test
  port 24260): same-msgid packet injected via broadcast and
  both interface unicasts displayed once; legacy packet
  injected twice displayed three times (the broadcast itself
  arrived twice - the original bug, still visible for legacy
  senders); same text sent twice via --send displayed twice.
- Windows (DESKTOP-KC4KPMK, MSVC console build, test port
  24260): presence fast reply once, no second reply for a
  known peer; legacy packet via 3 paths count=3; same msgid
  via 4 paths count=1; different msgid displayed; same text
  via --send twice count=2. Receiver stopped, port free.
- Ubuntu: CI build green (console+GUI); VM sandbox blocks
  outbound sendto() even to loopback, so no in-VM injection
  test - the shared core path is the one verified on macOS
  and Windows, plus the host unit tests.
- SX-Window: fresh HD image with the new omnimsg-sx.x booted
  in VM pix68k + INETD; window up, online, self member
  SX-Window(192.168.11.22), Attach... button present
  (screenshot omnimsg-sx-dedupe-main-20261228.png). Peer chat
  injection into the guest was not done: the VM guest is not
  on the LAN (echo link), and the Windows pix68k route was
  not run this time.
- NetBSD/x68k: guest build of current main succeeded for
  console (46,028 bytes) and GUI (69,404 bytes), receiver
  started in the guest; injected packets did not reach it
  (guest behind NAT at 10.0.2.15, LAN injection and ping
  failed), so dedupe display in the guest is unverified.
- CI: windows 52146499428, ubuntu 52146499468, macos
  52146499482 all success.

## 2026-12-28 - v0.1.5 release (all platforms)

User-ordered release of main 3bb7a38: macOS .app packaging
(first release where release.yml builds it natively) and chat
message-ID deduplication. SXREF repin checked and declined:
fresh checkouts at the pin 42b57dc and at elf2x68k-sx main
34b3092 (13 ahead) produced omnimsg-sx.x of 114,650 bytes
(md5 7ff9c4ae...) and 114,640 bytes (md5 527f7c6a...)
respectively - not byte-identical, so the pin stays.
(Note: sx/build_sx.sh reuses an existing .sxbuild checkout
regardless of SXREF; the comparison used fresh SXDIRs.)

Rehearsal on release-verify/v0.1.5 (run 52156933025): all
four build jobs success, release job skipped. macOS artifact
inspected: dist/omnimsg.app (plist version 0.0.0 placeholder
on rehearsal, icns small entries ic04/ic05 with no
icp4/icp5, universal x86_64+arm64, exec bits) + console
omnimsg + README.md + FLTK-LICENSE.txt, no bare omnimsg-gui.

Tag v0.1.5 (annotated, on 3bb7a38) pushed; release run
52157409076 first failed with the macos job cancelled while
queued (~15 min, runner scarcity, same as 2026-12-24);
rerunning the failed job succeeded and published the
release. Assets: windows 537,972 / macos 1,216,813 /
ubuntu 426,497 / x68000 123,937 bytes. Release notes
rewritten EN+JA (dedupe, .app, legacy "#<msgid>|" body
prefix compatibility note, unverified list).

NetBSD zip attached manually: guest binaries from the
2026-12-28 dedupe verification (console 46,028 bytes
SHA-256 43e6fe0c..., GUI 69,404 bytes SHA-256 d6aff253...,
NetBSD 11.1 m68k ELF) packaged with netbsd/make_package.sh
as omnimsg-netbsd-x68k-v0.1.5.zip (13,699,903 bytes,
SHA-256 9ea8343c...) and uploaded; five assets total.

Post-release recipient check: macOS asset re-downloaded
(SHA-256 aaa04766...), plist version 0.1.5, exec bits,
copied to the Intel Mac mini, codesign --verify --deep
--strict OK, launched with open (process up, UDP 24250
bound), then closed. Live new-to-new dedupe check with the
release console builds on test port 24261: Windows PC
--send twice with identical text, Mac receiver logged
exactly two lines (duplicate arrival itself not
independently proven in this run; injection tests above
cover that). Test files removed from both machines. A
pre-existing RECVTEST console process on the Mac (port
24260, not from this work) was left untouched.

Unverified: Windows GUI -> macOS GUI single display with
both on v0.1.5 (console-to-console verified instead),
SX/NetBSD receive display, real X68000 hardware,
Gatekeeper dialog on quarantined download, Apple Silicon
execution. The release-verify/v0.1.5 branch is kept,
following the v0.1.0/v0.1.4 precedent.

## 2026-12-29 - MIT license and SignPath signing preparation

User report: on Windows 11 with Smart App Control enabled, the
unsigned Windows binaries are blocked with no "run anyway" path
(Smart App Control checks cloud reputation and code signature
only; the LAN broadcast behaviour is irrelevant). The user chose
the SignPath Foundation free OSS signing route and the MIT
license.

Prepared (application itself needs the maintainer's account and
MFA, not submitted):

- LICENSE (MIT, copyright renatus-novus-x). README.md and
  README.en.md gained License and Code signing policy sections
  (exact SignPath attribution, sole-maintainer roles, privacy
  statement) and a Smart App Control note in the download
  section (current releases unsigned; disabling Smart App
  Control is irreversible and not recommended).
- Windows version resources: packaging/windows/version.rc.in
  generated per target from CMake (OMNI_VERSION from the tag in
  release.yml), embedding product name "Omni Messenger" and
  product version in both executables, as SignPath artifact
  configurations must enforce those metadata attributes. The
  GUI icon moved into the generated resource; omnimsg-gui.rc
  was removed. Verified with MinGW windres locally; MSVC build
  is covered by CI.
- release.yml: gated SignPath signing steps in the windows job
  (signpath/github-action-submit-signing-request@v3, project
  slug omnimsg, policy release-signing, artifact configuration
  windows-executables, version parameter). Skipped until the
  SIGNPATH_ORG_ID variable and SIGNPATH_API_TOKEN secret exist,
  and only on real releases (tag/manual), never on
  release-verify rehearsals, because every signing request
  needs manual approval. Signed executables replace unsigned
  ones in the zip when present; a signing failure fails the job
  rather than silently shipping unsigned.
- docs/signpath-application.md: eligibility map against
  https://signpath.org/terms.html, application draft, and the
  maintainer's step-by-step actions. Main risk recorded there:
  project reputation evidence is weak (1 star, about 45 total
  release downloads, no third-party coverage found), and
  SignPath explicitly requires verifiable reputation for
  executable programs, so rejection is a real possibility.
  MFA status and single-maintainer role acceptance are also
  unconfirmed.

## 2026-12-29 - Non-blocking file transfer, progress, cancel

A roughly 1 GB WSL-to-Windows download left the receiving GUI
showing "not responding" for the whole transfer: the transfer
loops ran to completion inside the single-threaded event loop.
The user asked for transfers that keep the UI responsive.

Design comparison (per AGENTS.md): IP Messenger downloads on a
worker thread spawned from its receive dialog, so its UI stays
live. omnimsg is single-threaded by design (and the X68000
target has no threads), so instead the desktop transfer paths
became poll-driven state machines: one download slot and one
upload slot in the core, advanced by a bounded step (at most
4 MiB per direction) from omni_core_poll() after the UDP drain,
on non-blocking sockets with 64 KiB chunks. Chat and presence
therefore keep flowing between steps. The wire protocol
(OM2O/OM2R/OM2G/OM2D), one-shot offer semantics, received-file
naming/.prt behaviour, deferred-get timing and demo mode are
unchanged. omni_core_get() now starts a download and returns;
completion is reported through on_download_complete, progress
through on_download_progress/on_upload_progress (throttled in
the core to about every 64 KiB plus a final report).
omni_core_cancel_download() cancels; the FLTK Get button becomes
Cancel during a download and the console gained /cancel.
Deferred gets stay queued while a download is busy; an upload
accept waits in the listen backlog while an upload is busy;
reverse serves run one at a time, with the drain-to-EOF wait as
a non-blocking state. A transfer with no progress for 30 s
(including a stalled connect) aborts with a message and removes
the partial file; the offer stays available on the serving
side. The FLTK timer pumps every 5 ms while a transfer is
active (50 ms otherwise); the console loop already ran at
10 ms. Progress shows as a percentage in the FLTK status line,
the console (percent-change lines) and the SX status line.

X68000 exception: transfers there remain blocking inside the
starting call. INETD reports every error as EIO, so would-block
cannot be distinguished from a real error, its recv() discards
bytes beyond the requested length, and non-blocking connect is
broken on xip.x; a state machine on that stack would be unsafe.
Progress callbacks still fire during the blocking transfer, but
the SX frontend only marks the window dirty, so the percentage
becomes visible at the next repaint rather than live. The
cancel flag is checked in the blocking loops. Streaming is
unchanged: 1 KiB serve/recv buffers plus a 2 KiB staging
buffer, so a file larger than memory downloads in constant
memory; the 64 KiB desktop buffers are not compiled for
X68000 (core BSS grew by 12 bytes there).

Also in this change:

- Free-space check before a download starts (before connecting,
  so a one-shot reverse-fetch offer is not consumed by a
  download that cannot fit): GetDiskFreeSpaceEx on Windows,
  statvfs on macOS/Linux/NetBSD, Human68k _DSKFRE (drive 0 =
  current drive; the same DOS call serves SX-Window). When the
  free space cannot be determined, the transfer proceeds as
  before.
- The FLTK offer bar ellipsizes long file names before the Get
  button instead of overlapping it (measured with fl_width,
  UTF-8-safe truncation); the status label is fitted the same
  way. SX already clipped its offer line; it now shows "..."
  at the clip point.
- Linux GUI startup warnings on WSL Ubuntu 26.04: "Fontconfig
  warning: using without calling FcInit()" came from FLTK's Xft
  loading touching fontconfig before initialization; the GUI
  now calls FcInit() itself when CMake finds fontconfig. The
  "undefined symbol: gdk_x11_drawable_get_xid" warning came
  from FLTK 1.3.11's GTK native file chooser probing for a GDK2
  symbol absent from GTK3 (fixed upstream after 1.3.11, the
  last 1.3.x); Linux now uses FLTK's own file chooser directly,
  Windows/macOS keep the native one. Both warnings were
  harmless; neither fix is yet confirmed on the user's WSL.

Verification: new tests/test_transfer_nb.c (stepped download
against a slow loopback server with interleaving proof,
monotonic progress, completion callback, cancel removing the
.prt, stall abort, stepped upload byte-verified, oversized
download refused); all 12 host tests pass; CI green on
windows/macos/ubuntu. Human68k and SX builds compile.
Real-machine check on test port 24370 (user's instances
untouched): Windows harness serving, Mac console receiving a
314,572,800-byte file; a chat line sent mid-transfer displayed
on the receiver at about 35% while progress continued, and a
second run completed with matching SHA-256
(08dba3807eaacf0555461ab942e02ce8c38c0aa7e776f3eaca6933d8f00600e0).
The first run stalled at about 60% for an undetermined reason
(the wired link between those two machines is known to drop)
and the new 30 s stall abort fired correctly, removing the
partial file. Unverified: X68000 real transfer, SX progress
visibility, the WSL warning fixes on the user's machine,
NetBSD GUI build with the new code.

## 2026-12-30 - v0.1.6 release

Released at the user's instruction. Contents since v0.1.5: MIT
license + code signing policy (SignPath application in
preparation, Windows still unsigned), Windows exe version
resources, gated SignPath workflow step, WSL documentation
(mirrored networking, firewall rules, Private profile),
non-blocking transfer both directions with progress/Cancel/30 s
stall timeout (X68000 remains blocking), offer-bar ellipsis,
Linux font/GTK-chooser warning fixes, free-space check before
download. Wire protocol unchanged.

Procedure: main clean, CI green, all 12 host tests pass. SXREF
pin unchanged (42b57dc; upstream main 34b3092 is 13 ahead, pin
still an ancestor; repin declined per the 2026-12-28 precedent
because fresh-checkout builds differed). Rehearsal
release-verify/v0.1.6 (run 52555065142): 4 jobs green, release
job skipped; artifacts inspected (.app/icns/universal/exec
bits, Windows version resource present, Ubuntu GUI started
under Xvfb with no warnings).

First tag attempt exposed a bug: the Windows exes' FileVersion
was 0.0.0 because CMakeLists tested `if (CMAKE_MATCH_1)`, and
for 0.x versions the major component "0" is false in CMake, so
the parsed version was discarded. Fixed in 906c818 (test the
match result), the just-published release and tag were deleted
and re-created on the fix, and the release workflow re-ran
green (run 52557820053). Re-downloaded assets verified: macOS
plist 0.1.6, Windows FileVersion/ProductVersion 0.1.6 in both
exes.

Assets: windows 545,319 / macos 1,233,974 / ubuntu 427,000 /
x68000 125,227 / netbsd 13,704,753 bytes.
https://github.com/renatus-novus-x/omnimsg/releases/tag/v0.1.6

NetBSD zip attached manually as usual: guest-rebuilt from main
8678e1b (the 906c818 fix touches only CMakeLists.txt; src/ and
netbsd/ unchanged) by the NetBSD/x68k chat, console 49,788
bytes SHA-256 cd5f7bc8..., GUI 76,324 bytes SHA-256
63afb604..., both NetBSD 11.1 m68k ELF, packaged with
netbsd/make_package.sh v0.1.6 (font SHA-256 verified).
Console --help verified in the guest; GUI linked, display not
verified.

Release notes EN/JA rewritten (changes, Windows unsigned /
Smart App Control + WSL alternative, protocol unchanged,
unverified list). Unverified: X68000 real transfer with the
new code, SX live progress, WSL warning fix on the user's
machine, NetBSD receive display and GUI display, Gatekeeper
dialog, Apple Silicon execution.
