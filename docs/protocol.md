# omnimsg wire protocol

Status: chat and file transfer are both implemented as described
below (merged from the ChatGPT-developed file-transfer tree on
2026-11-27).

## Chat (UDP)

- Transport: UDP broadcast on the same LAN subnet.
- Default UDP port: 24250.
- Default broadcast address: 255.255.255.255.

Packet format (text, one packet per message):

```
OM1|<nick>|<text>
```

- `<nick>`: 1-31 bytes in Shift_JIS, must not contain `|` or control
  characters. Enforced by the client when parsing `--nick`.
- `<text>`: message body (Shift_JIS). CR and LF characters are stripped by the
  sender. May contain `|` (only the first two separators are parsed).
- Receivers must ignore packets that do not start with `OM1|` or have
  no second separator, and must not assume the packet is NUL
  terminated on the wire (length is the UDP datagram length).

## Presence (UDP)

Packet format (text):

```
OM0|<nick>
```

- A client broadcasts OM0 when it starts, once more 5 seconds
  later (in case the first packet or replies to it were lost),
  and then every 45 seconds.
- Receivers keep a peer table keyed by (sender host, nick). A peer
  is also learned from any OM1 or OM2O packet, so presence works
  even if an OM0 packet is lost.
- A peer expires 135 seconds after the last packet heard from it.
- Presence is informational only (member lists); chat and file
  transfer do not depend on it.
- Older builds without OM0 print it as an unknown packet; this is
  cosmetic and does not affect chat or file transfer.

## Text encoding

- All text on the wire (nicknames, chat text, file names) is
  **Shift_JIS**. This is the native console encoding on X68000
  (Human68k) and on a Japanese Windows console (code page 932).
  macOS and Linux terminals are UTF-8, so those builds convert
  between UTF-8 and Shift_JIS at the console boundary (iconv, in
  `src/net_compat.h`). Characters that Shift_JIS cannot represent
  are replaced with `?` on POSIX hosts.
- Field separators are `|` bytes **at Shift_JIS character
  boundaries**. The trail byte of a 2-byte character can itself
  be 0x7C (`|`) or 0x5C (`\`), so parsers and file-name handling
  must walk text character by character (`src/sjis.h`) and never
  search for separators byte by byte. A `|` inside a 2-byte
  character is data, not a separator.
- The file name in the OM2D response header is Shift_JIS, like
  the name in the offer packet.

## Endianness rules

- Any binary integer added to the protocol is big-endian
  (network byte order), encoded/decoded byte by byte with the helpers
  in `src/net_serialize.h`. C structs are never sent as-is.

## File transfer

Announce by UDP, transfer by TCP pull model (receiver explicitly
downloads). Default TCP port: UDP port + 1 (24251).

UDP offer:

```
OM2O|<nick>|<id>|<tcp_port>|<name>|<size>
```

TCP get request (8 bytes):

| Offset | Size | Contents |
|---:|---:|---|
| 0 | 4 | ASCII `OM2G` |
| 4 | 4 | File ID (uint32, big-endian) |

TCP data response:

| Offset | Size | Contents |
|---:|---:|---|
| 0 | 4 | ASCII `OM2D` |
| 4 | 4 | File ID (uint32, big-endian) |
| 8 | 8 | File size (uint64, big-endian) |
| 16 | 2 | Filename length (uint16, big-endian) |
| 18 | variable | Filename |
| following | variable | File data (raw bytes) |

Implementation rules (see docs/development.md for status):

- Offers are identified by (sender host, ID), not by ID alone, so the
  same ID from different hosts does not collide, and a local offer is
  never overwritten by a received one.
- The TCP listener is always ready before an offer is sent: on
  Windows/macOS/Ubuntu it starts at program startup (if it cannot
  start, /send refuses to offer); on X68000 /send creates the listener
  first and broadcasts the offer second.
- Zero-byte files are valid offers and transfer successfully.
- The receiver compares the TCP response size with the offered size
  and rejects mismatches.
- Downloads are written to a temporary `recv_<base>.prt` file and
  renamed on success only; an existing `recv_<name>` is never
  overwritten (`recv_<base>_1<ext>`, `_2`, ... are used instead).
  The names obey the Human68k limits (single dot, name part at
  most 18 characters, extension at most 3).
- Offer packets with non-numeric or out-of-range numeric fields, or
  control characters in the name, are ignored.
