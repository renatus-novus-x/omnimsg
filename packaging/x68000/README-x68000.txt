omnimsg for X68000
==================

Omni Messenger (omnimsg) is a serverless LAN messenger.
This package is the X68000 edition. A Japanese version of
this document is in README-x68000-ja.txt.

Contents
--------

  omnimsg.x       Human68k console version
  omnimsg-sx.x    SX-Window version
  README-x68000.txt
                  This document (English)
  README-x68000-ja.txt
                  Japanese version of this document
                  (Shift_JIS, so it can be read on X68000)
  SX-LICENSE.txt  License terms for the SX-Window version

Requirements
------------

- A TCP/IP driver that provides the TCPPACK TI interface,
  resident before omnimsg is started. Either of these works:

    * TCPPACK INETD.X (Keisoku Giken TCPPACK)
    * hfsnet (the shared-folder TCP/IP driver)

  With INETD.X, CONFIG.SYS needs this line, otherwise
  INETD.X cannot create its threads and does not stay
  resident:

    PROCESS = 32 10 100

- omnimsg-sx.x also needs a normal SX-WINDOW ver3.1
  environment. FLOAT2.X is a stock component of the
  SX-WINDOW system disk; keep it loaded as usual.

- A peer to talk to: omnimsg on Windows, macOS or Ubuntu
  on the same LAN (subnet). See "File transfer" below for
  the one combination that does not work.

Running the console version
---------------------------

Make the TCP/IP driver resident first, then run:

  omnimsg.x

Options:

  --nick <name>            Nickname (default: OS name and
                           IP address, e.g. Human68k(192.168.0.2))
  --port <port>            UDP port (default: 24250)
  --broadcast <ip[,ip...]> Broadcast addresses (default:
                           the subnet broadcast of each
                           interface)
  --send <text>            Send one message and exit
  --help                   Show help

Type a line and press Enter to send it as chat.
Interactive commands:

  /help          Show help
  /quit          Exit
  /members       List the members on the LAN (including
                 yourself)
  /send <path>   Offer a file to everyone on the LAN
  /files         List files offered by others
  /get <id>      Download an offered file

Running the SX-Window version
-----------------------------

Start omnimsg-sx.x from SX-WINDOW ver3.1, with the TCP/IP
driver resident. Type a message in the input field at the
bottom and press Enter to send it.

To offer a file, click the "Attach..." button at the
right end of the status line (or type "/attach" in the
input field) and pick a file in the panel: click a
drive or folder to move, click a file to select it,
then click "Send" (Enter also confirms, Esc cancels).
Typing "/send <file name>" in the input field also
works, as in the console version.

Demo mode: if a file named DEMO is in the folder the
application starts in, omnimsg-sx.x starts in demo mode
and exchanges a short scripted chat and a small file with
the first peer it finds.

File transfer
-------------

Files are offered over UDP and downloaded over TCP.

On X68000, /send does not open a listening port. The offer
carries port 0, and when a receiver downloads the file, it
asks the X68000 to connect out to the receiver instead
(reverse-fetch). The receiver therefore has to be able to
accept a TCP connection, so file transfer between two
X68000 machines is not possible, in either direction.
Transfers between X68000 and Windows / macOS / Ubuntu
work in both directions.

An offer can be downloaded by one receiver only; after
that the offer is used up.

A downloaded file is saved under an 8.3 name of the form
R<name><number>, for example RREADM00.TXT: "R", up to
five bytes of the original name, a two-digit number
(00-99) and the original extension. Existing files are
never overwritten.

Japanese text
-------------

Nicknames, chat messages and file names are sent in
Shift_JIS, which X68000 uses as-is. Characters that
cannot be represented in Shift_JIS cannot be sent.

License and source
------------------

The SX-Window version is distributed free of charge under
the included SX-LICENSE.txt. Please read it before
redistributing omnimsg-sx.x.

The project source, build scripts and full documentation
(README, docs/protocol.md and docs/development.md) are in
the source repository:

  https://github.com/renatus-novus-x/omnimsg

The SX wrapper generator used to build omnimsg-sx.x is
available at the elf2x68k-sx commit pinned in
sx/build_sx.sh in that repository.
