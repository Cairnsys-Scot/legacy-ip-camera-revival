"""Checked readers for the exact BNEG, ROMFS, bFLT and Web UI layouts."""
import gzip
import hashlib
import struct
import zlib
from struct import unpack_from


def check(condition, message):
    if not condition:
        raise ValueError(message)


def digest(data):
    return hashlib.sha256(data).hexdigest()


def u32(data, pos):
    return unpack_from("<I", data, pos)[0]


def big(data, offset):
    return struct.unpack_from(">I", data, offset)[0]


def put(data, offset, value):
    struct.pack_into(">I", data, offset, value)


def total(region):
    return sum(x for x, in struct.iter_unpack(">I", region)) & 0xffffffff


def set_check(data, start, end):
    put(data, start + 12, 0)
    put(data, start + 12, -total(data[start:end]) & 0xffffffff)


def inventory(image):
    """Check all ROMFS inodes, device nodes, links, bounds and checksums."""
    limit = big(image, 8)
    check(image[:8] == b"-rom1fs-" and total(image[:512]) == 0 and
            512 <= limit <= len(image) and not any(image[limit:]), "ROMFS header or end")
    nodes, spans, seen = {}, [], set()

    def walk(pos, parent):
        while pos:
            check(pos % 16 == 0 and 32 <= pos < limit-16 and pos not in seen and
                    len(seen) < 512 and parent.count("/") < 16, "Inode chain")
            seen.add(pos)
            word, spec, size = struct.unpack_from(">III", image, pos)
            name = image[pos+16:image.index(0, pos+16, min(pos+272, limit))]
            data = (pos + 32 + len(name)) & ~15
            check(name and b"/" not in name and data+size <= limit and total(image[pos:data]) == 0,
                    "Inode checksum or extent")
            key = parent + name.decode("ascii")
            check(key not in nodes, "Duplicate path")
            nodes[key] = (pos, word & 15, spec, bytes(image[data:data+size]))
            spans.append((pos, (data+size+15) & ~15))
            if word & 7 == 1 and name not in (b".", b".."):
                walk(spec, key + "/")
            pos = word & ~15

    walk(32, "")
    spans.sort()
    check(all(x[1] <= y[0] for x, y in zip(spans, spans[1:])) and spans[-1][1] <= limit,
            "Overlapping files")
    check(all(v[2] in seen for v in nodes.values() if v[1] & 7 in (0,1)), "Bad link")
    return nodes


def parse(data, expected_count=131):
    check(data[:4] == bytes.fromhex("bd9a0c44"), "Web signature")
    check(u32(data, 8) == len(data) and sum(data[12:]) == u32(data, 4), "Web length/checksum")
    pos = 16
    entries = {}
    while pos < len(data):
        start = pos
        n = u32(data, pos)
        pos += 4
        path = data[pos:pos+n].decode("ascii")
        pos += n
        kind = data[pos]
        pos += 1
        check(kind in (0, 1) and path not in entries, path)
        if kind:
            pos += 4 + u32(data, pos)
        check(pos <= len(data), path)
        entries[path] = (start, pos, data[start:pos])
    check(len(entries) == expected_count and pos == len(data), "Record count")
    return entries


def flatpack(raw, slot):
    check(raw[:4] == b"bFLT" and big(raw, 36) == 1, "Expected RAM-loaded FLAT executable")
    head = bytearray(raw[:64])
    put(head, 36, 5)
    compressor = zlib.compressobj(level=9, wbits=31, memLevel=7)
    # Independent stored block permits fixed-length browser personalisation.
    prefix = compressor.compress(raw[64:slot]) + compressor.flush(zlib.Z_SYNC_FLUSH)
    block = struct.pack("<BHH", 0, 49, 65535-49) + raw[slot:slot+49]
    tail = zlib.compressobj(level=9, wbits=-15)
    suffix = tail.compress(raw[slot+49:]) + tail.flush()
    return bytes(head) + prefix + block + suffix + struct.pack("<II", zlib.crc32(raw[64:]), len(raw)-64)


def unpack(data):
    check(data[:4] == b"bFLT" and big(data, 36) == 5, "Unexpected format")
    return data[:36] + struct.pack(">I", 1) + data[40:64] + gzip.decompress(data[64:])


def packed_flat(raw, memory=8, boundary=0):
    check(raw[:4] == b"bFLT" and big(raw, 36) == 1, "Unexpected uncompressed FLAT")
    # Tuning the deflate block size changes only the offline compressor.
    if memory == 8:
        body = zlib.compress(raw[64:], level=9, wbits=31)
    else:
        encoder = zlib.compressobj(level=9, wbits=31, memLevel=memory)
        body = b""
        if boundary:
            body = encoder.compress(raw[64:64+boundary]) + encoder.flush(zlib.Z_BLOCK)
        body += encoder.compress(raw[64+boundary:]) + encoder.flush()
    return raw[:36] + struct.pack(">I", 5) + raw[40:64] + body
