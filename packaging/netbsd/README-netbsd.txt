Omni Messenger for NetBSD/x68k
================================

Serverless LAN messenger: no dedicated server, no accounts.
This package is the NetBSD/x68k build (m68k, big-endian).

Contents
--------
  omnimsg                     Console version
  omnimsg-gui                 GUI version (FLTK, runs under X)
  NotoSansCJKjp-Regular.otf   Japanese font for the GUI
  FONT-LICENSE.txt            The font's license (SIL OFL 1.1)
  README-netbsd.txt           This file

Requirements
------------
  * NetBSD/x68k with a working network interface
  * For the GUI: X11, and FLTK 1.3 (pkgsrc x11/fltk13) at run time
    is NOT needed - the GUI binary is linked against the FLTK
    libraries, which must be present (install x11/fltk13 from
    pkgsrc if your system does not have them).

Installing the Japanese font (GUI)
----------------------------------
The GUI asks fontconfig for "Noto Sans CJK JP". Without a
Japanese font the text data still arrives intact, but Japanese
characters draw as blank glyphs. Install the bundled font once:

  # cp NotoSansCJKjp-Regular.otf /usr/X11R7/lib/X11/fonts/TTF/
  # fc-cache -f

The font is Noto Sans CJK JP (Regular), (c) 2014-2021 Adobe,
licensed under the SIL Open Font License 1.1 - see
FONT-LICENSE.txt. Unmodified; source:
https://github.com/notofonts/noto-cjk
(Sans/OTF/Japanese/NotoSansCJKjp-Regular.otf)

How to run
----------
Console:

  ./omnimsg [--port N] [--broadcast A.B.C.D] [--nick NAME]

  Type a line and press Enter to chat. Commands: /members,
  /send <file>, /get <id>, /quit. --send <text> sends one line
  and exits.

GUI (under X):

  ./omnimsg-gui [--port N] [--broadcast A.B.C.D] [--nick NAME]
                [--demo]

  Click a member to select, type in the input box to chat,
  use the file button to offer a file, and /get happens from
  the offer line in the log. --demo runs the automatic demo
  conversation with the first peer found.

Notes
-----
  * Wire text is Shift_JIS; the GUI and console convert to and
    from the terminal/display encoding automatically.
  * File transfer is pull-model and one-shot: an offer serves
    exactly one receiver, then it is consumed.
  * Default ports: UDP 24250, file TCP 24251.

Source: https://github.com/renatus-novus-x/omnimsg
