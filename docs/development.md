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
