"""Assemble one model from reviewed stock components and fresh program builds."""
import base64
import json
import re
import secrets
import struct
import zlib

from formats import big, check, digest, flatpack, inventory, packed_flat, parse, put, set_check, unpack
from link import align, attach, vendor_app

MARK = b"\0CS-MIC-PER-DEVICE-SECRET-V1".ljust(49, b"\0")
EMPTY = b"\0" * 49
STOCK_SIZE = 0x400000
STOCK_REGIONS = (("kernel", 0x20000), ("rom", 0xe0000), ("web", 0x200000))


def model(camera):
    return json.loads((camera / "model.json").read_bytes())


def load_page(camera, page=None):
    html = (page or camera / "download.html").read_bytes()
    # Match only the two binary downloads. The PCB photograph is another large data URI.
    parts = re.findall(rb"decode\('([a-zA-Z0-9+/=]{30000,})'\)", html)
    check(len(parts) == 2, "Expected two embedded packages")
    system, web = [base64.b64decode(part, validate=True) for part in parts]
    verify_release(camera, system, web)
    return system, web


def verify_release(camera, system, web):
    info = model(camera)
    check(digest(system) == info["system_template_sha256"], "System template differs from release")
    check(digest(web) == info["web_release_sha256"], "Web UI differs from release")
    verify(camera, system, web)


def verify(camera, system, web):
    cnm = camera.name == "cnm"
    size = 0x119000 if cnm else 0x10c800
    check(len(system) == size+20 and system[:20] == struct.pack("<4s4I", b"BNEG", 1, 0, 0, size), "System header")
    files = inventory(system[20:])
    check(files["bin/init"][3].endswith(b"/bin/mic\ncamera&\nctls&\ntalk&\nsh\n"), "Startup")
    check(("bin/mypppd/pppd" in files) == cnm, "Unexpected camera family")
    for name in ("bin/camera", "bin/ctls", "bin/talk", "bin/wetctl"):
        unpack(files[name][3])
    parse(web, 133 if cnm else 126)
    check(web[12:16] == bytes(map(int, model(camera)["ui"].split("."))), "Web UI version")
    check(len(web) <= 0x200000, "Web partition exceeded")
    return files


def stock(camera, path):
    info = model(camera)
    check(path.stat().st_size == STOCK_SIZE, "Expected a 4 MiB stock flash dump")
    raw = path.read_bytes()
    parts = []
    for name, start in STOCK_REGIONS:
        data = raw[start:start + info[name+"_size"]]
        check(digest(data) == info[name+"_sha256"], "Unsupported stock " + name + " for " + camera.name)
        parts.append(data)
    # Bootloader and user parameters never enter the build.
    return parts[1], parts[2]


def web_image(camera, base, from_page):
    cnm = camera.name == "cnm"
    count = 133 if cnm else 126
    records = parse(base, count if from_page else 134 if cnm else 131)
    image = bytearray(base[:16])
    for path in (camera / "web-files.txt").read_text("ascii").splitlines():
        check(path.startswith("/") and not any(t in path for t in ("..", "\\", ":", "//")), "Web path")
        override = camera / "web" / path[1:]
        if override.is_file():
            data = override.read_bytes()
            image.extend(struct.pack("<I", len(path)) + path.encode("ascii") + b"\1")
            image.extend(struct.pack("<I", len(data)) + data)
        else:
            check(path in records, "Missing Web UI file " + path)
            image.extend(records[path][2])
    struct.pack_into("<II", image, 4, sum(image[12:]), len(image))
    parse(image, count)
    return bytes(image)


def assemble(camera, rom, programs, symbols, from_page):
    cnm = camera.name == "cnm"
    sources = inventory(rom)
    stock_app = vendor_app(unpack(sources["bin/camera"][3]), cnm, from_page)
    wet = sources["bin/wetctl"][3]
    if from_page:
        wet = unpack(wet)
    check(digest(wet) == "34bb9583240c5eea659ca4f6007847aff5c58f0745f5b5877454c6726b3556ad", "wetctl input")
    wet = packed_flat(wet, memory=8 if cnm else 6)
    module = programs["clip"]
    shift = big(module, 16)-64
    linked = bytearray(attach(stock_app, module, symbols, cnm))
    body = linked[64:]
    align(body, cnm, shift)
    linked[64:] = body
    app = packed_flat(bytes(linked), memory=7, boundary=0 if cnm else 49152)
    talk = packed_flat(programs["http_speaker"])
    viewer = programs["micviewer"]
    check(viewer.count(MARK) == 1, "Missing single device slot")
    slot = viewer.index(MARK)
    check(big(viewer, 12) <= slot and slot + 49 <= big(viewer, 16), "Device slot location")
    viewer = viewer.replace(MARK, EMPTY)
    tls = flatpack(viewer, slot)
    script = sources["bin/init"][3]
    if not from_page:
        check(script.endswith(b"camera&\nsh\n"), "Unexpected startup program")
        script = script[:-11] + b"/bin/mic\ncamera&\nctls&\ntalk&\nsh\n"

    size = 0x119000 if cnm else 0x10c800
    image = bytearray(rom.ljust(size, b"\0"))

    def link(at, word):
        put(image, at, word)
        set_check(image, at, at+32)

    def write(start, end, name, data, next_word=None, spec=0):
        check(start % 16 == end % 16 == 0 and start+32+len(data) <= end <= size,
              f"{name} exceeds its ROMFS slot by {start+32+len(data)-end} bytes")
        word = next_word if next_word is not None else end | 10
        image[start:start+32] = struct.pack(">4I16s", word, spec, len(data), 0, name.encode("ascii"))
        image[start+32:end] = data.ljust(end-start-32, b"\0")
        set_check(image, start, start+32)

    if cnm:
        # CNM extends ROMFS into the existing empty space after the last inode.
        init, wet_at, end = 0x14de0, 0x17e00, 0xb1810
        image[0xe10:0xf20] = bytes(0x110)
        link(0xdf0, 0xf20)
        link(0xd90, 0xfd415)
        link(0xe5cb0, 0xfd439)
        write(0xfd410, 0xfd430, "random", b"", 5, 0x10008)
        write(0xfd430, size, "ctls", tls, 10)
        put(image, 8, (0xfd450+len(tls)+15) & ~15)
    else:
        # This board uses the former PPPoE service slot for HTTPS.
        init, wet_at, end = 0x1ed10, 0x21d30, 0xba2d0
        image[0xad40:0xae50] = bytes(0x110)
        link(0xe10, 0xae5a)
        link(0xe3e10, 10)
        link(0xe3ca0, 0xe3e89)
        link(0xd90, 0x10c705)
        write(0xe3e80, 0xfb1c0, "ctls", tls, 0xfb1ca)
        write(0x10c700, 0x10c720, "random", b"", 5, 0x10008)
        put(image, 8, 0x10c720)

    # Keep the original 16-byte allowance for the Talk command.
    mic = init + 0x120
    app_at = (wet_at+32+len(wet)+15) & ~15
    talk_at = (app_at+32+len(app)+15) & ~15
    write(init, mic, "init", script)
    write(mic, wet_at, "mic", programs["micboot"])
    write(wet_at, app_at, "wetctl", wet)
    write(app_at, talk_at, "camera", app)
    write(talk_at, end, "talk", talk)
    set_check(image, 0, 512)
    files = inventory(image)
    check(files["bin/mic"][3] == programs["micboot"] and unpack(files["bin/ctls"][3]) == viewer and
          unpack(files["bin/camera"][3]) == linked and unpack(files["bin/talk"][3]) == programs["http_speaker"],
          "Program readback failed")
    return struct.pack("<4s4I", b"BNEG", 1, 0, 0, len(image)) + image


def slot_info(template):
    offset, _, _, packed = inventory(template[20:])["bin/ctls"]
    marker = b"\0\x31\0\xce\xff" + EMPTY
    check(packed.count(marker) == 1, "Expected a single blank device slot")
    slot = packed.index(marker)+5
    start = offset+32+20
    raw = unpack(packed)
    check(template[start:start+len(packed)] == packed and packed[slot:slot+49] == EMPTY, "Device slot")
    # The partial DEFLATE stream ends just before the zeroed stored block.
    index = 64 + len(zlib.decompressobj(31).decompress(packed[64:slot]))
    check(raw[index:index+49] == EMPTY, "Uncompressed device slot")
    return start+slot, start+len(packed)-8, index, raw


def personalise(template):
    slot, crc, index, raw = slot_info(template)
    key = b"\1" + secrets.token_bytes(48)
    check(any(key[1:]), "Random source unavailable")
    result = bytearray(template)
    result[slot:slot+49] = key
    expected = raw[:index] + key + raw[index+49:]
    struct.pack_into("<I", result, crc, zlib.crc32(expected[64:]))
    check(unpack(inventory(result[20:])["bin/ctls"][3]) == expected, "Personalisation check")
    return bytes(result)
