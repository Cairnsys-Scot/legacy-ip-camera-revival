"""Compile the four ARM7TDMI programs used in one camera release."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import base64
import gzip
import hashlib
import os
import re
import struct
import subprocess
import tarfile

from clip_header import header as clip_header

ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT / "src"
DIGEST = "bc54b818e87f49c0b3281dd85d24adaede0e63b4e822e3fbd49c005a38b9595b"
ARCHIVE = "mbedtls-3.6.8.tar.bz2"
LIBS = """aes asn1parse asn1write base64 bignum bignum_core bignum_mod bignum_mod_raw
block_cipher cipher cipher_wrap constant_time ctr_drbg ecdh ecdsa ecp ecp_curves
ecp_curves_new gcm md memory_buffer_alloc oid pk pk_ecc pk_wrap pkparse platform
platform_util sha1 sha256 ssl_ciphersuites ssl_msg ssl_tls ssl_tls12_server x509 x509_crt"""



def unpack_tls(archive, dest):
    if hashlib.sha256(archive.read_bytes()).hexdigest() != DIGEST:
        raise ValueError("Wrong Mbed TLS archive. Expected official " + ARCHIVE + " with SHA-256 " + DIGEST)
    with tarfile.open(archive) as tar:
        members = [m for m in tar if m.isfile() and m.name.startswith(("mbedtls-3.6.8/include/", "mbedtls-3.6.8/library/"))]
        tar.extractall(dest, members=members, filter="data")
    return dest / "mbedtls-3.6.8"


def viewer_page(camera, out):
    html = (camera / "https.html").read_bytes()
    scripts = re.findall(rb"<script>(.*?)</script>", html, re.S)
    if len(scripts) != 1:
        raise ValueError("The HTTPS viewer requires exactly one executable inline script")
    digest = base64.b64encode(hashlib.sha256(scripts[0]).digest()).decode()
    compressed = gzip.compress(html, compresslevel=9, mtime=0)
    header = ("HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\n"
              "Cache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\n"
              "Referrer-Policy: no-referrer\r\nPermissions-Policy: microphone=(self), camera=()\r\n"
              "Content-Security-Policy: default-src 'none'; frame-ancestors 'none'; "
              f"script-src 'sha256-{digest}' blob:; style-src 'unsafe-inline'; "
              "connect-src 'self' wss:; img-src blob: data:; form-action 'none'; base-uri 'none'\r\n"
              f"Content-Length: {len(compressed)}\r\nContent-Encoding: gzip\r\nConnection: close\r\n\r\n")

    data = header.encode() + compressed
    (out / "system_page.inc").write_text(", ".join(map(str, data)), encoding="ascii")
    return data


def tls_objects(gcc, sdk, dest, name):
    flags = ["-I", str(SRC), "-I", str(sdk / "include"),
             '-DMBEDTLS_CONFIG_FILE="call_tls.h"', "-fno-pie", "-DSERIAL_TEST"]
    if name == "micboot":
        flags.extend(["-DMIC_BOOT", "-DSEED_TEST"])
        libs = ["sha256", "platform_util"]
    elif name == "http_speaker":
        flags.append("-DHTTP_SPEAKER")
        libs = ["sha1", "base64", "platform_util", "constant_time"]
    else:
        flags.extend(["-DCAMERA_VIEWER", "-DCAMERA_SYSTEM", "-DMIC_VIEWER"])
        libs = LIBS.split() + ["chacha20", "chachapoly", "poly1305", "x509_create", "x509write_crt", "pkwrite", "hkdf"]

    def compile_object(lib):
        obj = dest / (lib + ".o")
        fast = name == "micviewer" and lib in ("chacha20", "chachapoly", "poly1305", "aes", "gcm")
        cmd = [gcc, "-mcpu=arm7tdmi", "-marm", "-mfloat-abi=soft", "-O2" if fast else "-Os", "-ffreestanding",
               "-ffunction-sections", "-fdata-sections", *flags, "-c", sdk / "library" / (lib + ".c"),
               "-o", obj]
        p = subprocess.run(cmd, capture_output=True, text=True)
        if p.returncode:
            raise ValueError(p.stderr[:1500])
        return obj

    with ThreadPoolExecutor(max_workers=6) as pool:
        objects = list(pool.map(compile_object, libs))
    return flags, objects

def build(name, camera, output, gcc, sdk):
    cnm = camera.name == "cnm"
    prefix = str(gcc.with_name("arm-none-eabi-"))
    stem = output / name
    sources = [SRC / "ram_start.S"]
    tls = name == "micviewer"
    if name == "clip":
        flags = ["-I", str(SRC)]
        if cnm:
            flags.append("-DCNM_CLIP")
            sources.append(camera / "clip_usb.c")
        clip_header(output)
        sources.append(SRC / "clip_native.S")
        flags.extend(["-DSERIAL_TEST", "-DCAMERA_SYSTEM", "-DMIC_VIEWER", "-fno-pie", "-I", str(output)])
        sources.extend(SRC / (f + ".c") for f in ("clip_main", "clip_rate", "clip_media", "clip_audio",
                                                 "clip_ftp", "ram_test", "call_string", "local_io"))
    else:
        flags, objects = tls_objects(gcc, sdk, output, name)
        if name == "micboot":
            sources.extend([SRC / "ram_test.c", camera / "mic_boot.c", *objects])
        elif name == "http_speaker":
            sources.extend(SRC / (f + ".c") for f in
                           ("ram_test", "call_string", "local_io", "speaker", "call_ws", "http_speaker"))
            sources.extend(objects)
        elif tls:
            page = viewer_page(camera, output)
            flags.extend(["-I", str(output)])
            identity = SRC / "system_identity.c"
            if cnm:
                data = identity.read_bytes().replace(b"CN=Cairnsys Camera", b"CN=IP Camera")
                identity = output / "system_identity.c"
                identity.write_bytes(data)
            sources.extend([SRC / "ram_test.c", SRC / "local_io.c", SRC / "call_media.c",
                            SRC / "call_crypto.c", SRC / "ram_call.c", *objects,
                            identity, SRC / "mic_entropy.c", SRC / "speaker.c", SRC / "call_ws.c",
                            SRC / "call_local.c", SRC / "call_string.c"])
        else:
            raise ValueError("Unsupported program")
    cmd = [gcc, "-mcpu=arm7tdmi", "-marm", "-mfloat-abi=soft", "-Os", "-Wall",
           "-Wextra", "-Werror", "-fpie", "-mno-single-pic-base", "-fvisibility=hidden",
           "-ffreestanding", "-fno-builtin", "-fno-unwind-tables", "-nostdlib",
           "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections,--emit-relocs",
           "-T", SRC / "ram.ld", *flags, *sources, "-lgcc", "-o", stem.with_suffix(".elf")]
    subprocess.run(cmd, check=True)
    elf = stem.with_suffix(".elf")
    relocs = subprocess.check_output([prefix + "readelf", "-rW", elf], text=True)
    absolute = []
    in_image = False
    for line in relocs.splitlines():
        if line.startswith("Relocation section "):
            section = line.split("'")[1]
            in_image = section in (".rel.text", ".rel.data")
            if not in_image and not section.startswith(".rel.debug"):
                raise ValueError("Unexpected relocations: " + section)
        if not in_image:
            continue
        if "R_ARM_ABS32" in line:
            absolute.append(int(line.split()[0], 16))
            continue
        if "R_ARM_" in line and line.split()[2] not in (
                "R_ARM_CALL", "R_ARM_JUMP24", "R_ARM_REL32", "R_ARM_V4BX", "R_ARM_PREL31"):
            raise ValueError("Non-PC-relative relocation: " + line)
    symbols = {}
    for line in subprocess.check_output([prefix + "nm", "-a", elf], text=True).splitlines():
        fields = line.split()
        if len(fields) == 3:
            if fields[2].startswith("$t") or fields[2].endswith(("_from_arm", "_from_thumb", "_veneer")):
                raise ValueError("Unsupported mixed-state linker stub or Thumb code: " + fields[2])
            symbols[fields[2]] = int(fields[0], 16)
    if name == "clip":
        import json
        names = {k: v for k, v in symbols.items() if k.startswith(("clip_", "stock_")) or
                 k in ("ram_test", "config_ref", "test_config", "capture_enabled", "status_code",
                       "events", "clips_saved", "mic_total", "mic_data", "frame_ready", "frame_data",
                       "frame_time", "alarm_latched", "active_alarm", "mic_epoch", "frame_epoch")}
        stem.with_suffix(".json").write_text(json.dumps(names, indent=2), encoding="ascii")
    raw = stem.with_suffix(".raw")
    subprocess.run([prefix + "objcopy", "-O", "binary", elf, raw], check=True)
    body = raw.read_bytes()
    text, data, end = (symbols[k] for k in ("_data", "_bss", "_end"))
    if not (symbols["_start"] == 0 < text < data == len(body) <= end <= (1900544 if name == "clip" else 655360 if tls else 524288)):
        raise ValueError("Unsupported layout")
    # FLAT v4 relocation offsets and the corresponding absolute words are BE.
    image = bytearray(body)
    table = bytearray()
    for site in sorted(absolute):
        if site % 4 or site + 4 > data or absolute.count(site) != 1:
            raise ValueError("Bad relocation site")
        target, = struct.unpack_from("<I", body, site)
        if not 0 < target < end:
            raise ValueError("Bad relocation target")
        struct.pack_into(">I", image, site, target)
        table.extend(struct.pack(">I", site))
    stack = 32768 if tls or name == "clip" else 16384
    header = struct.pack(">4s9I24x", b"bFLT", 4, 64, text + 64, data + 64,
                         end + 64, stack, data + 64, len(absolute), 1)
    stem.with_suffix(".bflt").write_bytes(header + image + table)

    data = stem.with_suffix(".bflt").read_bytes()
    if tls and page not in data:
        raise ValueError("Embedded HTTPS viewer mismatch")
    print(f"  {name:14} {len(data):>7,} bytes", flush=True)
    return data


def compile_all(camera, output, gcc, sdk):
    output.mkdir(parents=True, exist_ok=True)
    os.environ["LC_ALL"] = "C"
    return {name: build(name, camera, output, gcc, sdk)
            for name in ("clip", "micboot", "http_speaker", "micviewer")}
