# omnimsg wire protocol

Status: chat and file transfer are both implemented as described
below (merged from the ChatGPT-developed file-transfer tree on
2026-11-27).

## Chat (UDP)

- Transport: UDP broadcast on the same LAN subnet.
- Default UDP port: 24250.
- Default broadcast address: 255.255.255.255 (see
  "Broadcast addressing" below for the planned change).

Packet format (text, one packet per message):

```
OM1|<nick>|#<msgid>|<text>
```

- `<nick>`: 1-31 bytes in Shift_JIS, must not contain `|` or control
  characters. Enforced by the client when parsing `--nick`.
- `<msgid>`: message ID, `#` followed by exactly 16 lowercase hex
  digits: a random per-process boot value (8 digits) and a
  per-message sequence number (8 digits, starting at 1). ASCII
  only, so the field is Shift_JIS safe by construction.
- `<text>`: message body (Shift_JIS). CR and LF characters are stripped by the
  sender. May contain `|` (only the separators before the body are
  parsed).
- Duplicate suppression: on a LAN where the sender and receiver
  are both dual-homed (e.g. wired and Wi-Fi on the same subnet),
  one broadcast is delivered once per interface pair and would
  otherwise display two or more times. Receivers keep a bounded
  cache (128 entries, oldest evicted) of seen (nick, msgid)
  pairs and silently drop repeats. The nick, not the source
  address, is part of the key, because duplicate copies may
  arrive from different interface addresses of the sender. The
  boot value keeps a restarted sender's sequence from colliding
  with pairs receivers still hold. Identical text sent twice is
  two messages with different msgids and displays twice. This
  follows IP Messenger, whose packets carry a packet number and
  whose receiver caches seen packets.
- Compatibility: the legacy form `OM1|<nick>|<text>` (no msgid
  field) is still accepted and displayed; it cannot be
  deduplicated. A legacy body literally beginning
  `#<16 hex digits>|` would be read as a msgid field - accepted
  as vanishingly unlikely in typed chat. Conversely, a legacy
  client receiving the new form displays `#<msgid>|<text>` as
  the body (its parser takes everything after the second
  separator as text): a cosmetic wart during mixed-version use,
  chosen over a new packet tag, which legacy clients would
  print as a raw unknown packet and would also stop them
  learning the sender's presence from chat.
- Receivers must ignore packets that do not start with `OM1|` or have
  no second separator, and must not assume the packet is NUL
  terminated on the wire (length is the UDP datagram length).
- Self-reception: a node ignores any OM0/OM1/OM2O packet that
  originates from itself - source address is one of its own
  interface addresses AND the nick is its own. A multi-homed
  machine otherwise hears its own broadcasts on its other
  interfaces and would list itself as a member and print its
  own lines twice. Sent lines are instead echoed locally by
  the sender (exactly once), so the network copy is never
  displayed. Two instances running on the same machine with
  the same nickname are indistinguishable from self under
  this rule and do not see each other; give simultaneous
  instances distinct nicknames (`--nick`) and they behave as
  ordinary peers.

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
- Hello reply: when an OM0 teaches a receiver a peer it did not
  know yet, the receiver answers that peer with a single unicast
  OM0 after a random jitter of 50-300 ms (modelled on IP
  Messenger's BR_ENTRY/ANSENTRY exchange). A newcomer therefore
  collects the full member list within about a second of its
  entry broadcast instead of waiting for everyone's next
  periodic hello. Replies are owed only for peers newly learned
  from OM0 - never for a peer that was already known, and never
  for learning from OM1 or OM2O. This terminates: a reply that
  teaches the other side a new peer (the replier) earns exactly
  one reply back, after which both sides know each other and no
  further reply is owed. If many peers appear at once, pending
  replies are held in a small fixed table (8 slots, duplicates
  merged) and excess replies are dropped silently; the periodic
  hello still reaches those peers within 45 seconds.
- A peer expires 135 seconds after the last packet heard from it.
- Presence is informational only (member lists); chat and file
  transfer do not depend on it.
- Older builds without OM0 print it as an unknown packet; this is
  cosmetic and does not affect chat or file transfer.

## Broadcast addressing

- OM0, OM1 and OM2O are sent to every address in the
  broadcast destination list (at most 8). A failed send to
  one destination does not stop the others. Receiving is
  unaffected by the list.
- Default (no `--broadcast` option): the list is built
  automatically from the subnet-directed broadcast address
  of each local interface (host part all ones, e.g.
  192.168.11.255 on 192.168.11.0/24). Interfaces that are
  down, loopback or have no broadcast address are skipped.
- If no directed broadcast address can be determined, the
  list falls back to the single limited broadcast address
  255.255.255.255.
- `--broadcast <ip[,ip...]>` replaces the list with the
  given addresses; duplicates are removed and an invalid
  entry is a configuration error. This also covers
  multi-homed hosts.
- Rationale: some stacks do not treat 255.255.255.255 as a
  broadcast address at all. The X68000 TCPPACK stack
  (INETD.X) routes it like an ordinary off-subnet unicast
  and silently drops it when no default router is configured
  (measured 2026-11-29; see docs/development.md). The
  directed address is the only broadcast form its
  documentation defines, and it is delivered normally. On a
  single subnet both forms reach exactly the same hosts;
  neither crosses a router.
- Platform notes:
  - Windows: GetAdaptersAddresses(); the directed address
    is computed from each up, non-loopback IPv4 unicast
    address and its on-link prefix length.
  - macOS/Linux: getifaddrs(); the broadcast address
    reported by the OS for each up, non-loopback interface
    is used.
  - X68000: libsocket cannot report the netmask, and under
    INETD.X the usual connect()+getsockname() probe learns
    nothing (INETD records local endpoints only for bound
    sockets; the probe was measured to return 0.0.0.0 for
    every target). The client therefore asks the stack
    itself through TCPPACK's driver interface (TI
    get_iface_list, the same call TCPPACK's own tools use),
    which returns each interface's own broadcast address.
    If that is unavailable it falls back to the probe with
    a /24 assumption, and then to 255.255.255.255.

Crossing subnets (future work):

- Adding another subnet's directed broadcast address to
  `--broadcast` only delivers if the router forwards
  directed broadcasts, which most routers disable by
  default, and presence would still be one-way unless both
  sides do it.
- The planned route for cross-subnet reach is direct peer
  addresses: OM0/OM1/OM2O sent by unicast to configured
  peer IPs. Ordinary routing carries them, and file
  transfer is already unicast TCP. Not yet specified in
  detail.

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

A `tcp_port` of 0 marks a **reverse-fetch offer**: the
offering node cannot accept TCP connections, so the pull
model is inverted for that offer. This is how X68000
(Human68k) builds offer files - on the Keisoku Giken INETD
stack an inbound TCP SYN permanently stops the driver's
networking (measured on pix68k; see docs/development.md,
2026-11-30), so the X68000 never listens at all.

To fetch a reverse-fetch offer, the fetcher opens a
temporary TCP listener (ephemeral port) and broadcasts a
reverse-fetch request:

```
OM2R|<id>|<ip>|<tcp_port>
```

`<ip>`/`<tcp_port>` are the address the server should
connect to - the fetcher's own address on the route toward
the server, stated explicitly because a relay (hfsnet) can
present a different packet source address than the
fetcher's real one. The request is broadcast like the other
UDP packets and re-sent every few seconds while the fetcher
waits (bounded); only the node holding `<id>` as a local
offer acts on it. The server then connects OUT to the
fetcher and pushes the same OM2D stream a pull download
would have produced, without an OM2G request first; it
waits for the fetcher to close before closing its own side
(the sender's FIN must be consumed while the receiver still
holds the socket - the ordering the pull path has always
had). One successful reverse serve consumes the offer, as
X68000 offers have always been one-shot. A fetcher that
cannot accept connections itself (an X68000) cannot fetch a
port-0 offer, so X68000-to-X68000 transfer is not possible
with this mechanism; desktop fetchers are unaffected.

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
  start, /send refuses to offer). X68000 offers are the exception:
  they carry tcp_port 0 (reverse fetch, above) and no listener is
  ever created.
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
