#!/usr/bin/env python3
"""Offline validator + synthetic vector generator for BitChat wire packets (v1).

Stdlib only for parsing. Ed25519 verification is optional: if neither
`cryptography` nor `PyNaCl` is installed the signature is only length-checked
and reported as SKIP.

Reference implementation (do not "fix" these quirks, they are the truth):

  * header is 14 bytes: version u8, type u8, ttl u8, timestamp u64 BE,
    flags u8, payloadLen u16 BE
  * flags: 0x01 HAS_RECIPIENT, 0x02 HAS_SIGNATURE, 0x04 IS_COMPRESSED,
    0x08 HAS_ROUTE (v2 only, ignored in v1)
  * body: sender u8[8], recipient u8[8] if HAS_RECIPIENT, payload,
    signature u8[64] if HAS_SIGNATURE
  * padding target: smallest b in {256,512,1024,2048} with n + 16 <= b,
    otherwise n. Padding is applied only when the needed count is 1..255.
    Consequence: sizes 241..256, 497..768, 1009..1792 are emitted UNPADDED.
  * BLEOutboundPacketPolicy sends ANNOUNCE/MESSAGE frames unpadded (only
    Noise frames are padded); the signature preimage is still padded to the
    block of the unsigned size.
  * signature preimage: same packet with ttl=0, no signature, padded to the
    block of the *unsigned* size. It is therefore 64 bytes shorter than the
    sent packet and can even live in a different block.
  * IS_COMPRESSED: payload is [u16 original size BE][raw DEFLATE]. The
    signature covers those wire bytes, not the inflated text.
  * announce payload: TLV, type u8, len u8: 0x01 nickname, 0x02 noise public
    key (32 B), 0x03 signing public key (32 B). A lone trailing type byte is
    tolerated by the official decoder.
  * peerID (sender field) = SHA256(noisePublicKey)[0..7]

Usage:
    python verify_packet.py --hex 0102...
    python verify_packet.py packet.hex
    python verify_packet.py --self-test
    python verify_packet.py --gen vectors/
"""

import argparse
import hashlib
import json
import struct
import sys
import time
import zlib
import zlib
from pathlib import Path

HEADER = 14
SENDER = 8
RECIP = 8
SIG = 64
BLOCKS = (256, 512, 1024, 2048)

F_HAS_RECIPIENT = 0x01
F_HAS_SIGNATURE = 0x02
F_IS_COMPRESSED = 0x04

T_ANNOUNCE = 0x01
T_MESSAGE = 0x02
T_LEAVE = 0x03
T_NOISE_HS = 0x10
T_NOISE_ENC = 0x11
T_FRAGMENT = 0x20
T_REQ_SYNC = 0x21
T_FILE = 0x22
T_VOICE = 0x29

TYPE_NAMES = {
    T_ANNOUNCE: "ANNOUNCE",
    T_MESSAGE: "MESSAGE",
    T_LEAVE: "LEAVE",
    T_NOISE_HS: "NOISE_HANDSHAKE",
    T_NOISE_ENC: "NOISE_ENCRYPTED",
    T_FRAGMENT: "FRAGMENT",
    T_REQ_SYNC: "REQUEST_SYNC",
    T_FILE: "FILE_TRANSFER",
    T_VOICE: "VOICE_FRAME",
}

BROADCAST = b"\xff" * 8
MAX_TEXT = 80           # orbit_bitchat::kMaxText
MAX_PACKET = 2048       # orbit_bitchat::kMaxPacket

LEVELS = ("OK", "INFO", "WARN", "SKIP", "ERROR")


# --------------------------------------------------------------------------
# padding
# --------------------------------------------------------------------------

def optimal_block_size(n):
    total = n + 16
    for b in BLOCKS:
        if total <= b:
            return b
    return n


def padded_size(n):
    """Final size the official encoder produces for an n-byte unpadded frame."""
    target = optimal_block_size(n)
    pad = target - n
    return target if 1 <= pad <= 255 else n


def pad_to(data, size):
    if size <= len(data):
        return data
    n = size - len(data)
    return data + bytes([n]) * n


def is_canonical_unpadded(n):
    return padded_size(n) == n and n not in BLOCKS


# --------------------------------------------------------------------------
# optional crypto
# --------------------------------------------------------------------------

def _ed25519_sign(seed, msg):
    try:
        from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey
        return Ed25519PrivateKey.from_private_bytes(seed).sign(msg)
    except ImportError:
        pass
    try:
        from nacl.signing import SigningKey
        return bytes(SigningKey(seed).sign(msg).signature)
    except ImportError:
        return None


def _x25519_pub(seed):
    try:
        from cryptography.hazmat.primitives import serialization
        from cryptography.hazmat.primitives.asymmetric.x25519 import X25519PrivateKey
        return X25519PrivateKey.from_private_bytes(seed).public_key().public_bytes(
            serialization.Encoding.Raw, serialization.PublicFormat.Raw)
    except ImportError:
        pass
    try:
        from nacl.signing import SigningKey
        # X25519 pub == Ed25519 pub is false; but for a *test* noise key any
        # 32 bytes work. Derive deterministically so goldens stay stable.
        return hashlib.sha256(b"x25519-fallback" + seed).digest()
    except ImportError:
        return hashlib.sha256(b"x25519-fallback" + seed).digest()


def ed25519_secret_key(seed):
    """TweetNaCl secret key format: seed || public, 64 bytes."""
    try:
        from cryptography.hazmat.primitives import serialization
        from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey
        key = Ed25519PrivateKey.from_private_bytes(seed)
        # Raw private format is the 32-byte seed only; TweetNaCl wants seed||pub.
        return key.private_bytes(
            serialization.Encoding.Raw,
            serialization.PrivateFormat.Raw,
            serialization.NoEncryption()) + key.public_key().public_bytes(
                serialization.Encoding.Raw, serialization.PublicFormat.Raw)
    except ImportError:
        return seed + hashlib.sha256(b"sk-fallback" + seed).digest()


def ed25519_verify(pub, sig, msg):
    """Returns (ok|bad|skip, detail)."""
    if len(pub) != 32 or len(sig) != 64:
        return "skip", "malformed key/signature length"
    try:
        from cryptography.exceptions import InvalidSignature
        from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PublicKey
        try:
            Ed25519PublicKey.from_public_bytes(pub).verify(sig, msg)
            return "ok", "Ed25519 verified"
        except InvalidSignature:
            return "bad", "Ed25519 signature rejected"
    except ImportError:
        pass
    try:
        from nacl.exceptions import BadSignatureError
        from nacl.signing import VerifyKey
        try:
            VerifyKey(pub).verify(msg, sig)
            return "ok", "Ed25519 verified"
        except BadSignatureError:
            return "bad", "Ed25519 signature rejected"
    except ImportError:
        return "skip", "no cryptography/PyNaCl, length-only check"


# --------------------------------------------------------------------------
# checks
# --------------------------------------------------------------------------

class Checks:
    def __init__(self):
        self.items = []

    def add(self, level, code, msg):
        assert level in LEVELS, level
        self.items.append((level, code, msg))

    def codes(self):
        return {c for _, c, _ in self.items}

    def has_error(self):
        return any(lv == "ERROR" for lv, _, _ in self.items)

    def sorted(self):
        return sorted(self.items, key=lambda x: LEVELS.index(x[0]))


class Packet:
    def __init__(self):
        self.raw = b""
        self.version = 0
        self.type = 0
        self.decompressed = None
        self.ttl = 0
        self.ts = 0
        self.flags = 0
        self.decl_len = 0
        self.sender = b""
        self.recip = None
        self.payload = b""
        self.sig = None
        self.pad_len = 0
        self.padded = False
        self.need = 0
        self.nickname = None
        self.noise_pub = None
        self.sign_pub = None
        self.decompressed = None


def parse_tlv(data):
    """Official TLV reader: 1-byte type, 1-byte length.

    Returns (entries, problems). A lone trailing type byte is tolerated
    (allowTrailingHeaderRemainder), anything else short is a problem.
    """
    out, problems = [], []
    i, n = 0, len(data)
    while i < n:
        if i + 1 >= n:
            break  # trailing lone type byte: tolerated by official decoder
        t, ln = data[i], data[i + 1]
        i += 2
        if i + ln > n:
            problems.append(f"TLV 0x{t:02x} claims {ln} B, only {n - i} left")
            break
        out.append((t, data[i:i + ln]))
        i += ln
    return out, problems


def signing_preimage(pkt):
    """Re-encode without signature, ttl=0, padded to its own block."""
    flags = pkt.flags & ~F_HAS_SIGNATURE
    body = struct.pack(">BBBQ", 1, pkt.type, 0, pkt.ts)
    body += bytes([flags])
    body += struct.pack(">H", len(pkt.payload))
    body += pkt.sender
    if pkt.recip is not None:
        body += pkt.recip
    body += pkt.payload
    return pad_to(body, padded_size(len(body)))


def analyze(data, sign_pub=None, noise_pub=None, me=None):
    chk = Checks()
    pkt = Packet()
    pkt.raw = data
    n = len(data)

    if n < HEADER + SENDER:
        chk.add("ERROR", "HDR_TRUNC", f"{n} B, minimum is {HEADER + SENDER}")
        return pkt, chk

    pkt.version, pkt.type, pkt.ttl = data[0], data[1], data[2]
    pkt.ts = struct.unpack(">Q", data[3:11])[0]
    pkt.flags = data[11]
    pkt.decl_len = struct.unpack(">H", data[12:14])[0]

    if pkt.version != 1:
        chk.add("ERROR", "VERSION",
                f"version={pkt.version}; this port only speaks v1 "
                f"(v2 has a 16-byte header and a u32 length)")
        return pkt, chk

    has_r = bool(pkt.flags & F_HAS_RECIPIENT)
    has_s = bool(pkt.flags & F_HAS_SIGNATURE)
    compressed = bool(pkt.flags & F_IS_COMPRESSED)

    pkt.need = HEADER + SENDER + (RECIP if has_r else 0) + pkt.decl_len + (SIG if has_s else 0)

    if pkt.decl_len > MAX_PACKET:
        chk.add("WARN", "LEN_HUGE",
                f"declared payload {pkt.decl_len} B > kMaxPacket {MAX_PACKET}")
    if n < pkt.need:
        chk.add("ERROR", "LEN_OVERRUN",
                f"{n} B on the wire, header+flags need {pkt.need} B "
                f"(payload {pkt.decl_len} B)")
        return pkt, chk

    # --- padding -----------------------------------------------------------
    # A packet is either padded (tail = pad byte repeated) or unpadded. The
    # pad count is derived, never trusted blindly: it must land exactly on the
    # header+body length and on the block the official encoder would pick.
    body_end = n
    if 1 <= data[-1] <= 255:
        cand = n - data[-1]
        if cand == pkt.need and data[cand:] == bytes([data[-1]]) * data[-1]:
            if padded_size(cand) == n:
                body_end = cand
                pkt.pad_len = n - cand
                pkt.padded = True
    if not pkt.padded:
        if n != pkt.need:
            # The reference decoder only requires raw.size >= expectedSize and
            # ignores everything after the frame, so bad padding is accepted on
            # the wire. Report it, but not as a rejection.
            extra = n - pkt.need
            if 1 <= extra <= 255:
                chk.add("WARN", "PAD_BYTES",
                        f"{extra} B of padding expected but the tail is not "
                        f"{extra} x 0x{extra:02x} (last byte 0x{data[-1]:02x})")
            else:
                chk.add("WARN", "TRAILING", f"{extra} B past the declared frame")
            return pkt, chk
        if pkt.type in (T_ANNOUNCE, T_MESSAGE):
            chk.add("INFO", "BLE_UNPADDED",
                    "ANNOUNCE/MESSAGE BLE frames are deliberately unpadded")
        elif not is_canonical_unpadded(n):
            chk.add("WARN", "UNPADDED",
                    f"{n} B frame was not padded; the official encoder would "
                    f"have used {padded_size(n)} B")
    elif n not in BLOCKS:
        chk.add("WARN", "PAD_SIZE", f"padded frame is {n} B, not a block size")

    # --- fields ------------------------------------------------------------
    off = HEADER
    pkt.sender = data[off:off + SENDER]
    off += SENDER
    if has_r:
        pkt.recip = data[off:off + RECIP]
        off += RECIP
    pkt.payload = data[off:off + pkt.decl_len]
    off += pkt.decl_len
    if has_s:
        pkt.sig = data[off:off + SIG]
        off += SIG

    name = TYPE_NAMES.get(pkt.type)
    if name is None:
        chk.add("WARN", "TYPE_UNKNOWN", f"type 0x{pkt.type:02x} is not a known type")
    if compressed:
        # Wire form: u16 BE original length, then a raw DEFLATE stream (RFC 1951).
        # Android uses Deflater(DEFAULT_COMPRESSION, true) and Apple
        # compression_encode_buffer(COMPRESSION_ZLIB): both are headerless.
        if len(pkt.payload) < 2:
            chk.add("ERROR", "COMPRESSED_BAD", "compressed payload is shorter than its u16 header")
        else:
            declared = struct.unpack(">H", pkt.payload[:2])[0]
            try:
                inflated = zlib.decompress(pkt.payload[2:], -15)
            except zlib.error as exc:
                chk.add("ERROR", "COMPRESSED_BAD", f"raw deflate does not inflate ({exc})")
            else:
                if len(inflated) != declared:
                    chk.add("ERROR", "COMPRESSED_BAD",
                            f"declared {declared} B, inflated {len(inflated)} B")
                else:
                    pkt.decompressed = inflated
                    chk.add("OK", "COMPRESSED", f"raw deflate -> {len(inflated)} B")
    if pkt.flags & 0x08:
        chk.add("INFO", "ROUTE_IGNORED", "HAS_ROUTE set, meaningless in v1")

    # Live rule: both clients drop a packet whose clock is more than ten
    # minutes off. A saved .hex older than that is reported as stale on purpose.
    now_ms = int(time.time() * 1000)
    if abs(pkt.ts - now_ms) > 10 * 60 * 1000:
        chk.add("ERROR", "TS_SKEW",
                f"timestamp {pkt.ts} is {(now_ms - pkt.ts) // 1000}s from now; "
                f"the official client rejects over 600s")

    if pkt.recip is not None:
        if pkt.recip == BROADCAST:
            chk.add("INFO", "BROADCAST", "recipient 0xFF x8")
        elif me is not None and pkt.recip != me:
            chk.add("INFO", "RCPT_NOT_ME", "direct packet for someone else, ignore")

    # --- type specific -----------------------------------------------------
    # TLV and text checks run on the decompressed body; signature and peerID
    # always cover the wire bytes.
    body = pkt.payload
    if compressed:
        body = pkt.decompressed if pkt.decompressed is not None else b""

    if pkt.type == T_ANNOUNCE:
        entries, problems = parse_tlv(body)
        for prob in problems:
            chk.add("ERROR", "TLV_OVERRUN", prob)
        tlvs = dict(entries)
        pkt.nickname = tlvs.get(0x01)
        pkt.noise_pub = tlvs.get(0x02)
        pkt.sign_pub = tlvs.get(0x03)
        for tag, key in ((0x01, "nickname"), (0x02, "noise key"), (0x03, "signing key")):
            if tag not in tlvs:
                chk.add("ERROR", "TLV_MISSING", f"announce without TLV 0x{tag:02x} ({key})")
        if pkt.noise_pub is not None and len(pkt.noise_pub) != 32:
            chk.add("ERROR", "READ_KEY", f"noise key is {len(pkt.noise_pub)} B, want 32")
        if pkt.sign_pub is not None and len(pkt.sign_pub) != 32:
            chk.add("ERROR", "READ_KEY", f"signing key is {len(pkt.sign_pub)} B, want 32")
        if pkt.nickname is not None:
            try:
                nick = pkt.nickname.decode("utf-8")
                if nick == "":
                    chk.add("WARN", "NICK_EMPTY",
                            "empty nickname: app accepts it, firmware must show a fallback")
                elif len(pkt.nickname) > 15:
                    chk.add("WARN", "NICK_TOO_LONG",
                            f"{len(pkt.nickname)} B nickname, Identity::nickname is char[16]")
            except UnicodeDecodeError:
                chk.add("WARN", "NICK_UTF8", "nickname is not valid UTF-8")

    if pkt.type == T_MESSAGE:
        if len(body) > MAX_TEXT:
            chk.add("WARN", "TEXT_TOO_LONG",
                    f"{len(body)} B > kMaxText {MAX_TEXT} "
                    f"(Incoming::text is char[{MAX_TEXT + 1}])")
        try:
            body.decode("utf-8")
        except UnicodeDecodeError:
            chk.add("WARN", "UTF8_INVALID", "message body is not valid UTF-8")

    # --- identity / signature ---------------------------------------------
    effective_noise = pkt.noise_pub if pkt.noise_pub is not None else noise_pub
    if effective_noise is not None and len(effective_noise) == 32:
        derived = hashlib.sha256(effective_noise).digest()[:8]
        if derived != pkt.sender:
            chk.add("ERROR", "PEERID_MISMATCH",
                    f"sender {pkt.sender.hex()} != SHA256(noisePub)[:8] {derived.hex()}")
        else:
            chk.add("OK", "PEERID", "sender == SHA256(noisePub)[:8]")

    key = pkt.sign_pub if pkt.sign_pub is not None else sign_pub
    if pkt.sig is None:
        chk.add("ERROR", "SIG_MISSING",
                "packet is unsigned; the official client drops unsigned announces/messages")
    elif key is not None:
        result, detail = ed25519_verify(key, pkt.sig, signing_preimage(pkt))
        if result == "ok":
            chk.add("OK", "SIG", f"{detail} over {len(signing_preimage(pkt))} B preimage")
        elif result == "bad":
            chk.add("ERROR", "SIG_INVALID", detail)
        else:
            chk.add("SKIP", "SIG", detail)
    else:
        chk.add("SKIP", "SIG",
                "no signing key in this packet (MESSAGE) and --sign-pub not given")

    if not chk.has_error() and not any(lv == "WARN" for lv, _, _ in chk.items):
        chk.add("OK", "PACKET", "structurally valid")

    return pkt, chk


# --------------------------------------------------------------------------
# rendering
# --------------------------------------------------------------------------

def render(pkt, chk, label=""):
    lines = []
    if label:
        lines.append(f"== {label}")
    lines.append(f"{len(pkt.raw)} B  v{pkt.version} type=0x{pkt.type:02x} "
                 f"{TYPE_NAMES.get(pkt.type, '?')} ttl={pkt.ttl} "
                 f"ts={pkt.ts} flags=0x{pkt.flags:02x}")
    lines.append(f"   sender={pkt.sender.hex()} "
                 f"recipient={pkt.recip.hex() if pkt.recip else '-'} "
                 f"payload={len(pkt.payload)} B "
                 f"sig={'64 B' if pkt.sig else '-'} "
                 f"pad={pkt.pad_len if pkt.padded else 'none'}")
    if pkt.nickname is not None:
        lines.append(f"   nickname={pkt.nickname!r}")
    for level, code, msg in chk.sorted():
        lines.append(f"   {level:<5} {code:<14} {msg}")
    verdict = "ERROR" if chk.has_error() else (
        "WARN" if any(lv == "WARN" for lv, _, _ in chk.items) else "OK")
    lines.append(f"verdict: {verdict}")
    return "\n".join(lines), verdict


# --------------------------------------------------------------------------
# synthetic vectors
# --------------------------------------------------------------------------

SEED_A = hashlib.sha256(b"orbit-bitchat/vector/A").digest()
SEED_B = hashlib.sha256(b"orbit-bitchat/vector/B").digest()

SIGN_PUB_A = None
NOISE_PUB_A = None
SENDER_A = None


def _hdr(typ, ttl, ts, plen, flags):
    return struct.pack(">BBBQ", 1, typ, ttl, ts) + bytes([flags]) + struct.pack(">H", plen)


def build(typ, ttl, ts, sender, payload, recip=None, signed=True,
          seed=SEED_A, extra_flags=0, pad=False):
    """Encode like the BLE outbound policy: the signature preimage is always
    padded, but ANNOUNCE/MESSAGE final frames go on the wire unpadded."""
    flags_u = (F_HAS_RECIPIENT if recip is not None else 0) | extra_flags
    unsigned = (_hdr(typ, 0, ts, len(payload), flags_u) + sender
                + (recip or b"") + payload)
    if signed:
        pre = pad_to(unsigned, padded_size(len(unsigned)))
        sig = _ed25519_sign(seed, pre)
        if sig is None:
            sig = bytes(SIG)
        full = (_hdr(typ, ttl, ts, len(payload), flags_u | F_HAS_SIGNATURE)
                + sender + (recip or b"") + payload + sig)
    else:
        full = _hdr(typ, ttl, ts, len(payload), flags_u) + sender + (recip or b"") + payload
    return pad_to(full, padded_size(len(full))) if pad else full


def tlv(t, v):
    return bytes([t, len(v)]) + v


def _corrupt_sig(packet, payload_len):
    """Flip the last signature byte, leaving the padding untouched."""
    data = bytearray(packet)
    sig_end = HEADER + SENDER + (RECIP if data[11] & F_HAS_RECIPIENT else 0) + payload_len + SIG
    data[sig_end - 1] ^= 0x01
    return bytes(data)


def deflate_raw(data):
    """Raw RFC 1951 stream, what Deflater(.., true) and Apple COMPRESSION_ZLIB emit."""
    engine = zlib.compressobj(9, zlib.DEFLATED, -15)
    return engine.compress(data) + engine.flush()


def announce_payload(nick, noise, sign, trailer=b""):
    return tlv(0x01, nick) + tlv(0x02, noise) + tlv(0x03, sign) + trailer


class Case:
    def __init__(self, name, data, expect="ok", codes=(), note="", fw=None, check=None):
        self.name = name
        self.data = data
        self.expect = expect          # ok | warn | error
        self.codes = set(codes)       # must appear among the reported codes
        self.note = note
        # What parseIncoming() should return. None means "derive from expect",
        # which is wrong wherever the firmware should *ignore* rather than reject.
        self.fw = (expect != "error") if fw is None else fw
        self.check = check or {}      # kwargs for analyze()


def build_cases():
    global SIGN_PUB_A, NOISE_PUB_A, SENDER_A
    SIGN_PUB_A = _ed25519_sign(SEED_A, b"") and None  # placeholder, set below
    try:
        from cryptography.hazmat.primitives import serialization
        from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey
        SIGN_PUB_A = Ed25519PrivateKey.from_private_bytes(SEED_A).public_key().public_bytes(
            serialization.Encoding.Raw, serialization.PublicFormat.Raw)
    except ImportError:
        SIGN_PUB_A = hashlib.sha256(b"sign-pub-fallback/A").digest()
    NOISE_PUB_A = _x25519_pub(SEED_A)
    SENDER_A = hashlib.sha256(NOISE_PUB_A).digest()[:8]

    sign_b = None
    try:
        from cryptography.hazmat.primitives import serialization
        from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey
        sign_b = Ed25519PrivateKey.from_private_bytes(SEED_B).public_key().public_bytes(
            serialization.Encoding.Raw, serialization.PublicFormat.Raw)
    except ImportError:
        sign_b = hashlib.sha256(b"sign-pub-fallback/B").digest()

    ts = int(time.time() * 1000)   # live vectors must not be stale
    ts_stale = 1704067200000       # 2024-01-01: rejected on skew by both clients
    ann = announce_payload(b"A", NOISE_PUB_A, SIGN_PUB_A)
    ann_orbit = announce_payload(b"ORBIT", NOISE_PUB_A, SIGN_PUB_A)

    cases = []

    cases.append(Case(
        "announce_min", build(T_ANNOUNCE, 7, ts, SENDER_A, ann),
        note="smallest realistic signed announce: 157 B unpadded BLE frame"))

    cases.append(Case(
        "announce_orbit", build(T_ANNOUNCE, 7, ts, SENDER_A, ann_orbit),
        note="firmware default nickname"))

    cases.append(Case(
        "announce_ts_stale", build(T_ANNOUNCE, 7, ts_stale, SENDER_A, ann),
        expect="error", codes=["TS_SKEW"], fw=False,
        note="2024 timestamp: both clients reject it on the 10 minute skew rule"))

    cases.append(Case(
        "announce_nick_empty",
        build(T_ANNOUNCE, 7, ts, SENDER_A, announce_payload(b"", NOISE_PUB_A, SIGN_PUB_A)),
        expect="warn", codes=["NICK_EMPTY"],
        note="TLV length 0: official decoder yields \"\", it does not reject"))

    cases.append(Case(
        "announce_nick_255",
        build(T_ANNOUNCE, 7, ts, SENDER_A,
              announce_payload(b"N" * 255, NOISE_PUB_A, SIGN_PUB_A)),
        expect="warn", codes=["NICK_TOO_LONG"],
        note="max TLV nickname; Identity::nickname is char[16] -> must truncate"))

    cases.append(Case(
        "announce_tlv_truncated",
        build(T_ANNOUNCE, 7, ts, SENDER_A,
              tlv(0x01, b"AB") + bytes([0x02, 255]) + b"x" * 10),
        expect="error", codes=["TLV_OVERRUN"],
        note="TLV claims 255 B with 10 B present: parser must not read past payload"))

    cases.append(Case(
        "announce_trailing_type_byte",
        build(T_ANNOUNCE, 7, ts, SENDER_A,
              announce_payload(b"AB", NOISE_PUB_A, SIGN_PUB_A, trailer=b"\x05")),
        note="lone trailing TLV type byte: official decoder tolerates it"))

    cases.append(Case(
        "announce_unsigned", build(T_ANNOUNCE, 7, ts, SENDER_A, ann, signed=False),
        expect="error", codes=["SIG_MISSING"],
        note="official client rejects an announce without HAS_SIGNATURE"))

    bad_sig = bytearray(build(T_ANNOUNCE, 7, ts, SENDER_A, ann))
    need = HEADER + SENDER + len(ann) + SIG
    bad_sig[need - 1] ^= 0x01  # last signature byte; padding stays intact
    cases.append(Case(
        "announce_sig_bad", bytes(bad_sig),
        expect="error", codes=["SIG_INVALID"], note="single bit flip in signature"))

    cases.append(Case(
        "announce_peerid_mismatch",
        build(T_ANNOUNCE, 7, ts, hashlib.sha256(b"spoof").digest()[:8], ann),
        expect="error", codes=["PEERID_MISMATCH"],
        note="valid signature, but sender != SHA256(noisePub)[:8]"))

    cases.append(Case(
        "announce_padded_legacy", build(T_ANNOUNCE, 7, ts, SENDER_A, ann, pad=True),
        note="legacy padded wire frame: receivers must still accept it"))

    cases.append(Case(
        "announce_bad_pad_zero",
        bytes(bytearray(build(T_ANNOUNCE, 7, ts, SENDER_A, ann, pad=True))[:-1]) + b"\x00",
        expect="warn", codes=["PAD_BYTES"],
        note="PKCS#7 pad value 0: malformed, but the reference decoder still "
             "accepts the frame and ignores the tail"))

    msg80 = b"M" * 80
    cases.append(Case(
        "message_80", build(T_MESSAGE, 7, ts, SENDER_A, msg80, signed=True),
        check=dict(sign_pub=SIGN_PUB_A, noise_pub=NOISE_PUB_A),
        note="exactly kMaxText bytes: must fit text[81]"))

    cases.append(Case(
        "message_81", build(T_MESSAGE, 7, ts, SENDER_A, b"M" * 81),
        expect="warn", codes=["TEXT_TOO_LONG"],
        check=dict(sign_pub=SIGN_PUB_A, noise_pub=NOISE_PUB_A),
        note="one byte over: naive memcpy into char[81] overflows by 1"))

    cases.append(Case(
        "message_broadcast_ff",
        build(T_MESSAGE, 7, ts, SENDER_A, b"hello mesh", recip=BROADCAST),
        check=dict(sign_pub=SIGN_PUB_A, noise_pub=NOISE_PUB_A),
        note="HAS_RECIPIENT + 0xFF x8: must be treated as broadcast, not dropped"))

    cases.append(Case(
        "message_broadcast_none", build(T_MESSAGE, 7, ts, SENDER_A, b"hello mesh"),
        check=dict(sign_pub=SIGN_PUB_A, noise_pub=NOISE_PUB_A),
        note="broadcast with no recipient field: the other legal encoding"))

    cases.append(Case(
        "message_direct_other",
        build(T_MESSAGE, 7, ts, SENDER_A, b"psst",
              recip=hashlib.sha256(b"someone-else").digest()[:8]),
        check=dict(sign_pub=SIGN_PUB_A, noise_pub=NOISE_PUB_A),
        fw=False,
        note="direct packet for a third party: parse ok, must not be displayed"))

    cases.append(Case(
        "message_utf8_invalid", build(T_MESSAGE, 7, ts, SENDER_A, b"\xa9bad"),
        expect="warn", codes=["UTF8_INVALID"],
        check=dict(sign_pub=SIGN_PUB_A, noise_pub=NOISE_PUB_A),
        note="lone continuation byte; must not crash the UI"))

    cases.append(Case(
        "message_sig_bad_unknown", _corrupt_sig(
            build(T_MESSAGE, 7, ts, SENDER_A, b"trust me", recip=BROADCAST), len(b"trust me")),
        expect="error", codes=["SIG_INVALID"],
        check=dict(sign_pub=SIGN_PUB_A, noise_pub=NOISE_PUB_A),
        note="bad signature from a sender with no cached announce: the firmware "
             "accepts it because verification is skipped for unknown peers"))

    cases.append(Case(
        "message_unsigned_unknown",
        build(T_MESSAGE, 7, ts, SENDER_A, b"no sig", recip=BROADCAST, signed=False),
        expect="error", codes=["SIG_MISSING"],
        check=dict(sign_pub=SIGN_PUB_A, noise_pub=NOISE_PUB_A),
        note="unsigned message: the official client drops it, the firmware shows it"))

    edge_nick = b"N" * 150
    edge_payload = announce_payload(edge_nick, NOISE_PUB_A, SIGN_PUB_A)
    cases.append(Case(
        "announce_preimage_250",
        build(T_ANNOUNCE, 7, ts, SENDER_A, edge_payload, recip=BROADCAST),
        expect="warn", codes=["NICK_TOO_LONG"],
        check=dict(sign_pub=SIGN_PUB_A, noise_pub=NOISE_PUB_A),
        note="220 B payload -> 250 B unsigned frame; its signing preimage is also "
             "250 B because the pad would be 262 > 255"))

    cases.append(Case(
        "header_truncated", build(T_ANNOUNCE, 7, ts, SENDER_A, ann)[:20],
        expect="error", codes=["HDR_TRUNC"], note="20 B < 22 B minimum"))

    huge = bytearray(build(T_ANNOUNCE, 7, ts, SENDER_A, ann))
    huge[12:14] = b"\xff\xff"
    cases.append(Case(
        "len_huge", bytes(huge), expect="error", codes=["LEN_OVERRUN"],
        note="declared payload 65535 B with 157 B on the wire"))

    v2 = (struct.pack(">BBBQ", 2, T_MESSAGE, 7, ts) + bytes([F_HAS_SIGNATURE])
          + struct.pack(">I", 5) + SENDER_A + b"hello" + bytes(SIG))
    cases.append(Case(
        "v2_packet", pad_to(v2, padded_size(len(v2))),
        expect="error", codes=["VERSION"],
        note="v2 header: 16 B and a u32 length; a v1 parser must bail, not misread"))

    cases.append(Case(
        "unknown_type", build(0x33, 7, ts, SENDER_A, b"junk"),
        expect="warn", codes=["TYPE_UNKNOWN"], fw=False,
        note="forward compatibility: decoded by the app, ignored by this port"))

    comp_text = b"compressed broadcast " * 3
    comp_payload = struct.pack(">H", len(comp_text)) + deflate_raw(comp_text)
    cases.append(Case(
        "message_compressed",
        build(T_MESSAGE, 7, ts, SENDER_A, comp_payload, recip=BROADCAST,
              extra_flags=F_IS_COMPRESSED),
        expect="ok", codes=["COMPRESSED"], fw=True,
        check=dict(sign_pub=SIGN_PUB_A, noise_pub=NOISE_PUB_A),
        note="real path: Deflater(DEFAULT_COMPRESSION, true) -> u16 BE len + raw "
             "DEFLATE; the official app compresses every payload >= 100 B"))

    cases.append(Case(
        "message_compressed_garbage",
        build(T_MESSAGE, 7, ts, SENDER_A, struct.pack(">H", 100) + b"\xff" * 40,
              recip=BROADCAST, extra_flags=F_IS_COMPRESSED),
        expect="error", codes=["COMPRESSED_BAD"], fw=False,
        check=dict(sign_pub=SIGN_PUB_A, noise_pub=NOISE_PUB_A),
        note="IS_COMPRESSED with bytes that are not DEFLATE: must be dropped, "
             "not piped to the UI as binary"))

    lie = deflate_raw(b"four")
    cases.append(Case(
        "message_compressed_size_lie",
        build(T_MESSAGE, 7, ts, SENDER_A, struct.pack(">H", 1000) + lie,
              recip=BROADCAST, extra_flags=F_IS_COMPRESSED),
        expect="error", codes=["COMPRESSED_BAD"], fw=False,
        check=dict(sign_pub=SIGN_PUB_A, noise_pub=NOISE_PUB_A),
        note="declared original size 1000 B, stream inflates to 4: the official "
             "decoder requires the exact size, and so must the firmware"))

    long_ann = announce_payload(b"N" * 200, NOISE_PUB_A, SIGN_PUB_A)
    cases.append(Case(
        "announce_compressed",
        build(T_ANNOUNCE, 7, ts, SENDER_A,
              struct.pack(">H", len(long_ann)) + deflate_raw(long_ann),
              extra_flags=F_IS_COMPRESSED),
        expect="warn", codes=["NICK_TOO_LONG"], fw=True,
        check=dict(sign_pub=SIGN_PUB_A, noise_pub=NOISE_PUB_A),
        note="long-nickname announce is >= 100 B, so the app compresses it: the "
             "TLV parser must run after inflate"))

    return cases


# --------------------------------------------------------------------------
# commands
# --------------------------------------------------------------------------

def cmd_selftest():
    cases = build_cases()
    failures = 0
    for case in cases:
        pkt, chk = analyze(case.data, **case.check)
        got = "error" if chk.has_error() else (
            "warn" if any(lv == "WARN" for lv, _, _ in chk.items) else "ok")
        missing = case.codes - chk.codes()
        ok = got == case.expect and not missing
        if not ok:
            failures += 1
        print(f"{'PASS' if ok else 'FAIL'} {case.name:<26} "
              f"expect={case.expect:<5} got={got:<5}"
              + (f" missing={sorted(missing)}" if missing else ""))
        if not ok:
            print(render(pkt, chk)[0].replace("\n", "\n     "))
    print(f"\n{len(cases) - failures}/{len(cases)} cases as expected")
    return 1 if failures else 0


def cmd_gen(outdir):
    out = Path(outdir)
    out.mkdir(parents=True, exist_ok=True)
    cases = build_cases()
    index = []
    for case in cases:
        data = case.data
        (out / f"{case.name}.hex").write_text(data.hex() + "\n", encoding="ascii")
        _, chk = analyze(data, **case.check)
        index.append({
            "name": case.name,
            "bytes": len(data),
            "expect": case.expect,
            "fw": case.fw,
            "codes": sorted(chk.codes()),
            "check": {k: (v.hex() if isinstance(v, bytes) else v)
                      for k, v in case.check.items()},
            "note": case.note,
            "hex": data.hex(),
        })
        print(f"wrote {case.name}.hex  {len(data):4d} B  expect={case.expect}")
    (out / "index.json").write_text(json.dumps(index, indent=2), encoding="utf-8")
    print(f"wrote {out / 'index.json'}")
    return 0


def read_hex(text):
    text = text.strip()
    for prefix in ("0x", "0X"):
        if text.startswith(prefix):
            text = text[len(prefix):]
    text = "".join(ch for ch in text if ch not in " \t\r\n:,-_")
    return bytes.fromhex(text)


def cmd_file(path, sign_pub, noise_pub, me):
    raw = Path(path).read_text(encoding="utf-8", errors="ignore")
    lines = [ln for ln in raw.splitlines() if ln.strip()]
    if not lines:
        print(f"{path}: empty")
        return 1
    worst = 0
    for i, line in enumerate(lines):
        try:
            data = read_hex(line)
        except ValueError as exc:
            print(f"{path}: line {i + 1}: {exc}")
            worst = 1
            continue
        pkt, chk = analyze(data, sign_pub=sign_pub, noise_pub=noise_pub, me=me)
        text, verdict = render(pkt, chk, label=f"{path}:{i + 1}" if len(lines) > 1 else path)
        print(text)
        if verdict == "ERROR":
            worst = 1
    return worst


def cmd_emit(name):
    """Print one vector as JSON, including the signing preimage and secret key.

    This is the bridge for the C++ harness: it can sign the same preimage with
    the vendored TweetNaCl and the signature must match, byte for byte.
    """
    for case in build_cases():
        if case.name != name:
            continue
        pkt, chk = analyze(case.data, **case.check)
        if pkt.sig is None:
            print(f"{name}: unsigned case, nothing to emit")
            return 1
        payload = {
            "name": name,
            "packet": case.data.hex(),
            "preimage": signing_preimage(pkt).hex(),
            "sk": ed25519_secret_key(SEED_A).hex(),
            "sign_pub": (pkt.sign_pub or SIGN_PUB_A).hex(),
            "noise_pub": (pkt.noise_pub or NOISE_PUB_A).hex(),
            "peerid": pkt.sender.hex(),
            "sig": pkt.sig.hex(),
            "expect": case.expect,
            "codes": sorted(chk.codes()),
            "note": case.note,
        }
        print(json.dumps(payload, indent=2))
        return 0
    print(f"{name}: no such vector")
    return 1


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("file", nargs="?", help="file with one hex packet per line")
    ap.add_argument("--hex", help="packet as a hex string")
    ap.add_argument("--self-test", action="store_true", help="run the built-in vectors")
    ap.add_argument("--gen", metavar="DIR", help="write the synthetic vectors to DIR")
    ap.add_argument("--emit", metavar="NAME", help="dump one vector as JSON (for the C harness)")
    ap.add_argument("--sign-pub", help="Ed25519 public key (32 B hex) for MESSAGE checks")
    ap.add_argument("--noise-pub", help="X25519 public key (32 B hex) to check the peerID")
    ap.add_argument("--me", help="own peerID (8 B hex) to classify direct packets")
    args = ap.parse_args(argv)

    sign_pub = bytes.fromhex(args.sign_pub) if args.sign_pub else None
    noise_pub = bytes.fromhex(args.noise_pub) if args.noise_pub else None
    me = bytes.fromhex(args.me) if args.me else None

    if args.gen:
        return cmd_gen(args.gen)
    if args.emit:
        return cmd_emit(args.emit)
    if args.self_test:
        return cmd_selftest()
    if args.hex:
        try:
            data = read_hex(args.hex)
        except ValueError as exc:
            print(f"--hex: {exc}")
            return 1
        if not data:
            print("--hex: empty packet")
            return 1
        pkt, chk = analyze(data, sign_pub=sign_pub, noise_pub=noise_pub, me=me)
        text, verdict = render(pkt, chk)
        print(text)
        return 1 if verdict == "ERROR" else 0
    if args.file:
        return cmd_file(args.file, sign_pub, noise_pub, me)

    ap.print_help()
    return 0


if __name__ == "__main__":
    sys.exit(main())
