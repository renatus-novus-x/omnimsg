[English](README.en.md) | [日本語](README.md)

[![windows](https://github.com/renatus-novus-x/omnimsg/workflows/windows/badge.svg)](https://github.com/renatus-novus-x/omnimsg/actions?query=workflow%3Awindows)
[![macos](https://github.com/renatus-novus-x/omnimsg/workflows/macos/badge.svg)](https://github.com/renatus-novus-x/omnimsg/actions?query=workflow%3Amacos)
[![ubuntu](https://github.com/renatus-novus-x/omnimsg/workflows/ubuntu/badge.svg)](https://github.com/renatus-novus-x/omnimsg/actions?query=workflow%3Aubuntu)

# <img src="assets/PNG/omnimsg-256x256.png" width="48" align="middle" alt="omnimsg icon"> Omni Messenger

Omni Messenger (omnimsg): a minimal, serverless, cross-platform LAN messenger.

![omnimsg demo: Windows and SX-Window exchanging messages and a file](docs/demo-windows-sx.gif)

![omnimsg demo: NetBSD/x68k and Windows exchanging messages and a file](docs/demo-netbsd-windows.gif)

Features:
  - text chat (UDP broadcast within the same subnet)
  - file transfer (offered over UDP, downloaded over TCP, pull model)
  - Japanese text in nicknames, chat and file names (Shift_JIS on
    the wire; see docs/protocol.md)
  - no server required
  - builds on:
      * Windows
      * macOS / Linux
      * X68000 (Human68k / SX-Window, elf2x68k / elf2x68k-sx + libsocket)
      * NetBSD/x68k

Architecture
------------
Three frontends (console, FLTK GUI, SX-Window) drive one
screen-less core through callbacks; platform differences stay
in the compat layer under it.

![Architecture](docs/architecture-en.png)

[Architecture diagram in Japanese](docs/architecture-ja.png)

Usage
-----
Interactive chat:
```bash
  omnimsg --nick Alice --broadcast 192.168.0.255
  omnimsg --nick Bob   --broadcast 192.168.0.255
```
Send one message and exit:
```bash
  omnimsg --nick Alice --broadcast 192.168.0.255 --send "hello"
```
Options:
```bash
  --nick <name>            nickname (default: host name, or OS name on X68000)
  --port <port>            UDP port (default: 24250, file TCP uses port+1)
  --broadcast <ip[,ip...]> broadcast addresses (default: subnet broadcasts,
                           fallback: 255.255.255.255)
  --send <text>           send one message and exit
  --help                  show help
```
Interactive commands:
```bash
  /help                show help
  /quit                exit
  /members             list the members on the LAN (including yourself)
  /send <path>         offer a file to everyone on the LAN
  /files               list files offered by others
  /get <id>            download an offered file (saved as recv_<name>,
                       on X68000 as R<name><number> in 8.3 form,
                       never overwriting an existing file)
  /cancel              cancel the in-progress download
```

Chat and presence keep flowing during a transfer (except on
X68000). Progress is shown as a percentage; in the GUI the Get
button becomes Cancel while a download runs.
On X68000, /send serves one receiver without opening a TCP listener:
the offer is broadcast with port 0, and when a receiver downloads,
it asks the X68000 to connect out to it instead (reverse-fetch);
the file is then pushed over that outbound connection. Because the
receiver must be able to accept a connection, file transfer between
two X68000 machines is not possible; transfers between X68000 and
Windows / macOS / Ubuntu work in both directions.

Your own messages are echoed locally exactly once; packets that
originate from your own machine under your own nickname are ignored
on receive, so running two instances on one machine works cleanly
as long as they use distinct `--nick` values. The member list
does include yourself: the core registers your own entry locally
at startup (marked "(self)"), so it is shown on every platform
whether or not the network stack loops your own broadcasts back.

Japanese text: nicknames, messages and file names travel as
Shift_JIS. X68000 and a Japanese Windows console (CP932) use that
as-is; the macOS/Linux builds convert between the UTF-8 terminal
and Shift_JIS automatically. Characters outside Shift_JIS cannot
be sent.

Demo mode
---------
The GUI frontends have an automatic demo mode for showing two
machines talking to each other unattended. When a peer appears,
the side with the smaller (IP, then nick) greets in Japanese,
the other side introduces itself, they exchange two more chat
lines, the first side offers a small text file
(`demo-hello.txt`), the other downloads it automatically and
confirms, and the first side closes. Each step waits at most
about 20 seconds; on a timeout the demo stops quietly and the
app keeps working normally.

- FLTK GUI: start with `omnimsg-gui --demo`.
- SX-Window GUI: put a file named `DEMO` in the folder the app
  starts in (SX apps launched from the desktop get no arguments).

The console version has no demo mode.

Download
--------

Download the latest console and GUI binaries from [GitHub Releases](https://github.com/renatus-novus-x/omnimsg/releases/latest).

- Windows x64
- macOS Universal (Intel and Apple Silicon)
- Ubuntu x64
- X68000 (Human68k console and SX-Window)
- NetBSD/x68k (console and FLTK GUI, Japanese font bundled)

The Windows binaries are not code-signed yet, so Smart App
Control on Windows 11 may block them from starting (a signing
application is in preparation). It is a security feature, so we
do not recommend disabling it.

As an alternative, the Ubuntu build runs under WSL (Windows
Subsystem for Linux). WSL2 uses NAT networking by default, which
does not pass LAN broadcasts, so other machines would not be
found. On Windows 11, mirrored networking makes WSL appear on
the same network as the LAN. Configure it from PowerShell, then
run `wsl --shutdown` and start Ubuntu again:

```powershell
Set-Content -Path "$env:USERPROFILE\.wslconfig" -Value "[wsl2]`nnetworkingMode=mirrored"
```

In mirrored mode the Windows firewall blocks inbound traffic to
WSL, so also add inbound allow rules from an administrator
PowerShell (UDP 24250 for presence and chat, TCP 24251 for file
transfer):

```powershell
New-NetFirewallRule -DisplayName "omnimsg UDP" -Direction Inbound -Protocol UDP -LocalPort 24250 -Action Allow -Profile Private
New-NetFirewallRule -DisplayName "omnimsg TCP" -Direction Inbound -Protocol TCP -LocalPort 24251 -Action Allow -Profile Private
```

These rules apply to the Private profile only. If the connection
is treated as a public network they have no effect, so check
`NetworkCategory` with `Get-NetConnectionProfile` and, on a home
LAN, switch it to Private (adjust the interface name):

```powershell
Set-NetConnectionProfile -InterfaceAlias "Wi-Fi" -NetworkCategory Private
```

Peers then appear in Members within one presence interval
(45 seconds); restarting omnimsg-gui is not needed.

Under WSL Ubuntu the GUI may additionally need the Xft library
and a Japanese font (`sudo apt install libxft2 fonts-noto-cjk`);
the console version runs as is.

The macOS GUI is `omnimsg.app`; double-click to launch it. It is
not notarized, so the first launch needs right-click > Open.
macOS asks for local-network permission on first launch. When
launched from Finder, received files are saved to `~/Downloads`.

Build
-----
Windows / macOS / Linux:
```bash
  cmake -S . -B build
  cmake --build build
```
This builds the console version and, when FLTK 1.3 is found, the
GUI version (`omnimsg-gui`). The GUI is a single FLTK frontend for
Windows / macOS / Ubuntu / NetBSD-x68k with a member list, chat
log, file offer bar and input box (layout modeled on IP Messenger).

Japanese text in the GUI needs a Japanese font. On Linux the GUI
asks for Noto Sans CJK JP, which a standard Ubuntu Desktop
install already includes; if Japanese renders as blank glyphs,
install it with `sudo apt install fonts-noto-cjk`. The
NetBSD/x68k package bundles the font.

X68000 (elf2x68k):
```bash
  make -f Makefile.x68k
```
SX-Window version (elf2x68k-sx environment required):
```bash
  bash sx/build_sx.sh        # produces omnimsg-sx.x
```
NetBSD/x68k:
```bash
  sh netbsd/build_console.sh   # console version, base-system cc only
```
The GUI version builds on NetBSD/x68k with FLTK 1.3 (from
pkgsrc) using the same CMake steps as Windows / macOS / Linux.
The distribution package is assembled with
`netbsd/make_package.sh` and bundles the Japanese font
(Noto Sans CJK JP).
Notes (X68000)
--------------
- Receive is implemented as non-blocking by checking how many bytes are waiting
  in the receive buffer (SO_SOCKLENRECV).
- Keyboard input is non-blocking (IOCS _B_KEYSNS/_B_KEYINP), so incoming messages
  are displayed while you type; your partially typed line is redrawn afterwards.
  See the [development notes](docs/development.md) for emulator results and hardware verification status.
- The current elf2x68k libsocket does provide poll(); on X68000 /send
  no longer waits on a listen socket (see the reverse-fetch note
  above). On POSIX the main loop waits with poll() (stdin + UDP +
  TCP listen).
- Sleeping uses IOCS _ONTIME via TRAP #15 to obtain a 1/100-second tick, then busy-waits.

Documentation
-------------
- [Wire protocol](docs/protocol.md)
- [Development notes](docs/development.md) for implementation status, known issues, and test results
- [Contributor guide](AGENTS.md) for project rules for contributors and AI assistants

## License

Omni Messenger is released under the [MIT License](LICENSE).
The GUI statically links [FLTK](https://www.fltk.org/) 1.3
(LGPL with the FLTK static-linking exception); binary packages
include its license text as `FLTK-LICENSE.txt`.

## Code signing policy

Windows release binaries are to be code-signed through the
SignPath Foundation free signing program for open source
projects (application in preparation; current releases are
still unsigned).

Free code signing provided by [SignPath.io](https://about.signpath.io), certificate by [SignPath Foundation](https://signpath.org)

- Committers and reviewers: renatus-novus-x (sole maintainer;
  changes from non-committers are reviewed by the maintainer)
- Approvers: renatus-novus-x
- Privacy policy: This program will not transfer any
  information to other networked systems unless specifically
  requested by the user or the person installing or operating
  it. (Chat and file transfer go only to peers on the same LAN,
  as described above; there is no server and no telemetry.)

## Acknowledgements

The SX-Window file picker was implemented from scratch, following the design of SFGetFile (originally by Koichi Yamamoto) from the C MAGAZINE serial on SX-Window programming by Tomooki Yoshino.

This project was developed with Muse, Meta's personal AI agent (builds, emulator verification, and documentation).

If you are interested in a personal agent, you can try Muse here: https://muse.ai/join (enter the code **RARMB6** in Settings within 48 hours of joining, and both you and I receive bonus tokens)
