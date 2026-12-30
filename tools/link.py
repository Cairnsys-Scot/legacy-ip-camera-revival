"""Link the model-specific recording extension into the pinned RAM-loaded camera.
Coordinates below use camera/body.bin, excluding the 64-byte FLAT header.
No vendor code runs in the packager or the ARM fixtures.
"""
import struct
from formats import big, put, check, digest

SERVICES = dict(stock_header=0xf254, stock_http=0x2247c, stock_request_done=0x19d40, stock_log=0x230d0,
                stock_start_thread=0xd7aa4, stock_camera_read=0xe3300, stock_camera_write=0xe3334, stock_grab=0xe944, stock_camera_copy=0xe034c,
                stock_mic_wait=0xe3adc, stock_video_send=0xe1118,
                stock_video_message=0x13bf0, stock_snapshot=0x13e88,
                stock_symbol=0x331f0, stock_analyse=0x33640, stock_compare=0x336fc, stock_reset_detector=0x335fc,
                stock_ticks=0x86bc, stock_format=0xdf230,
                stock_field=0x2202c, stock_save=0xdc98, stock_mixer=0xe3670)
CALLS = {
    0x13008: ("clip_speed", "stock_mixer"),
    0x132e4: ("clip_mixer", "stock_mixer"),
    0x23024: ("clip_route", "stock_header"),
    0x19c1c: ("clip_http", "stock_http"),
    **{pc: ("clip_mixer", "stock_mixer") for pc in [0x1304c, 0x13450, 0x13790, 0x137f0]},
    0x13bb4: ("clip_launch", "stock_start_thread"),
    0x13678: ("clip_wait", "stock_mic_wait"),
    0x1edcc: ("clip_send", "stock_video_send"),
    0x136b0: ("clip_mic", "stock_camera_read"),
    0x13ab8: ("clip_mic", "stock_camera_read"),
    0x13a7c: ("clip_play", "stock_camera_write"),
    0x136d0: ("clip_mic", "stock_camera_read"),
    0x13d7c: ("clip_grab", "stock_grab"),
    0xe970: ("clip_video_read", "stock_camera_read"),
    0x13eec: ("clip_copy", "stock_camera_copy"),
    0x1e25c: ("clip_multipart", "stock_camera_copy"),
    0x13dac: ("clip_frame", "stock_camera_copy"),
    0x13c84: ("clip_demand", None),
    0x13d60: ("clip_demand", None),
    0x2400c: ("clip_status", "stock_format"),
    0x29894: ("clip_save", "stock_save"),
    0x14568: ("clip_sample", "stock_snapshot"),
    0x1496c: ("clip_detect", "stock_compare"),
    0x33318: ("clip_symbol", "stock_symbol"),
    0x3339c: ("clip_symbol", "stock_symbol"),
}


CNM_LAYOUT = (0xed980, 0x1f2e98)
CNM_CONFIG = 0x1f1280
CNM_GATES = 0x111944
CNM_SERVICES = dict(stock_header=0xfb8c, stock_http=0x22ff8, stock_request_done=0x1a510, stock_log=0x23c4c,
                stock_start_thread=0xda830, stock_camera_read=0xe608c,
                stock_grab=0xf27c, stock_camera_copy=0xe30d8, stock_video_message=0x140c0,
                stock_snapshot=0x14390, stock_symbol=0x352a0, stock_analyse=0x356f0, stock_compare=0x357ac,
                stock_reset_detector=0x356ac, stock_ticks=0x8d20, stock_format=0xe1fbc,
                stock_field=0x22ba8, stock_save=0xe560, stock_mixer=0xe63fc)
CNM_CALLS = {
    0x13244: ("clip_speed", "stock_mixer"),
    0x23ba0: ("clip_route", "stock_header"),
    0x1a3ec: ("clip_http", "stock_http"),
    **{pc: ("clip_mixer", "stock_mixer") for pc in [0x13288, 0x137c4, 0x13b9c, 0x13bfc]},
    **{pc: ("clip_mic", "stock_camera_read") for pc in [0x13a88, 0x13af8, 0x13b18]},
    0x14084: ("clip_launch", "stock_start_thread"),
    0x14270: ("clip_grab", "stock_grab"),
    0xf2a8: ("clip_video_read", "stock_camera_read"),
    0x143f4: ("clip_copy", "stock_camera_copy"),
    0x1ea80: ("clip_multipart", "stock_camera_copy"),
    0x142a0: ("clip_frame", "stock_camera_copy"),
    0x14160: ("clip_demand", None),
    0x14250: ("clip_demand", None),
    0x24bdc: ("clip_status", "stock_format"),
    0x2a9cc: ("clip_save", "stock_save"),
    0x14a74: ("clip_sample", "stock_snapshot"),
    0x14ea0: ("clip_detect", "stock_compare"),
    0x353c8: ("clip_symbol", "stock_symbol"),
    0x3544c: ("clip_symbol", "stock_symbol"),
}


def branch(pc, target, link=True):
    rel = target - pc - 8
    check(not rel % 4 and -(1 << 25) <= rel < (1 << 25), "ARM branch range")
    return struct.pack("<I", (0xeb000000 if link else 0xea000000) | ((rel // 4) & 0xffffff))


def sites(image):
    table = image[big(image, 28):]
    check(len(table) == big(image, 32)*4, "Relocation length")
    return [n for n, in struct.iter_unpack(">I", table)]


def motion_tables(body, decoder):
    """Original camera body coordinates. Return the bit state and 4 x 256 short codes."""
    state = big(body, decoder - 4)
    check(state == (0x10eed0 if decoder == 0x331f0 else 0x11207c), "Motion bit count")
    for base in (decoder - 0xa4, decoder - 0x20, decoder + 0x400):
        check((big(body, base), big(body, base+4)) == (state, state+4), "Motion bit buffer")
    table = bytearray()
    for i in range(4):
        high, bias, symbols = struct.unpack_from(">III", body, decoder + 0xd8 + 12*i)
        check(high + 68 <= len(body) and bias + 68 <= len(body) and
              symbols + 162 <= len(body), "Motion codebook bounds")
        limits = struct.unpack_from("<17i", body, high)
        offsets = struct.unpack_from("<17i", body, bias)
        for prefix in range(256):
            entry = 0
            for n in range(1, 9):
                key = prefix >> (8 - n)
                if key <= limits[n]:
                    index = key + offsets[n]
                    check(0 <= index < (162 if i & 1 else 12), "Motion symbol range")
                    entry = n << 8 | body[symbols + index]
                    break
            table.extend(struct.pack("<H", entry))
    return state, table


def attach(original, module, sym, cnm):
    services, calls = (CNM_SERVICES, CNM_CALLS) if cnm else (SERVICES, CALLS)
    layout, config, gates = (CNM_LAYOUT, CNM_CONFIG, CNM_GATES) if cnm else ((0xeac00, 0x1ee558), 0x1ec940, 0x10e7b0)
    for raw in [original, module]:
        check(raw[:4] == b"bFLT" and big(raw, 8) == 64 and big(raw, 36) == 1 and
              big(raw, 16) == big(raw, 28), "FLAT header")
    text = big(original, 12) - 64
    end = big(original, 20) - 64
    check((text, end) == layout, "Unexpected camera layout")
    # Keep the original text/data boundary, every vendor PC-relative distance
    # and every module text offset. Module constants are in RAM with text.
    prefix = bytearray(module[64:big(module, 16)])
    shift = len(prefix)
    check(shift % 16 == 0, "Alignment")
    bss = shift + ((end + 15) & ~15)
    limit = bss + big(module, 20) - big(module, 16)
    prefix[:4] = branch(0, shift, False)
    for name, dest in services.items():
        pc = sym[name]
        check(prefix[pc:pc+4] == bytes.fromhex("1eff2fe1"), "Service binding")
        prefix[pc:pc+4] = branch(pc, shift+dest, False)
    state, table = motion_tables(original[64:big(original,16)], services["stock_symbol"])
    slot = sym["clip_prefix"]
    check(prefix[slot:slot+2048] == bytes(2048) and len(table) == 2048, "Motion table slot")
    prefix[slot:slot+2048] = table
    fix = []
    for site in sites(module):
        target = big(prefix, site)
        if site == sym["config_ref"]:
            check(target == sym["test_config"], "Config binding")
            target = shift + config
        elif site == sym["clip_input_type"]:
            check(target == sym["test_config"], "Input type binding")
            target = shift + (0x111b00 if cnm else 0x10e96c)
        elif site == sym["clip_resolution"]:
            check(target == sym["test_config"], "Video resolution binding")
            mode = big(original, 64 + (0xee90 if cnm else 0xe5bc))
            check(mode == (0x1f10c0 if cnm else 0x1ec680), "Video settings")
            target = shift + mode + 13
        elif site == sym["clip_bits"]:
            check(target == sym["test_config"], "Motion state binding")
            target = shift + state
        elif site == sym["clip_gates"]:
            check(target == sym["test_config"], "Motion gate binding")
            target = shift + gates
        elif target >= shift:
            target += bss - shift
        check(0 < target < limit, "Module reference outside image")
        put(prefix, site, target)
        fix.append(site)
    check(all(sym[k] in fix for k in ("config_ref", "clip_gates", "clip_input_type", "clip_bits", "clip_resolution")), "Missing configuration binding")
    stock = bytearray(original[64:big(original, 16)])
    # Body offsets relative to the two call sites. Validate the request
    # cleanup, authentication handler frame and access log on both images.
    log = services["stock_log"]
    done = services["stock_request_done"]
    check(stock[done:done+12] == bytes.fromhex("000097e59d0100eb0b0000ea") and
          stock[log:log+12] == bytes.fromhex("1030a0e330300be50500a0e1") and
          stock[log-0x230:log-0x224] == bytes.fromhex("0dc0a0e1f0d82de904b04ce2") and
          stock[log+52:log+56] == bytes.fromhex("f0a81be9") and
          calls[log-172][0] == "clip_route" and calls[done-292][0] == "clip_http",
          "Audio socket handoff layout")
    for pc, (entry, service) in calls.items():
        expected = branch(pc, services[service]) if service else bytes.fromhex("003098e5")
        check(stock[pc:pc+4] == expected, "Unexpected camera call")
        stock[pc:pc+4] = branch(shift+pc, sym[entry])
    for site in sites(original):
        target = big(stock, site)
        check(site not in calls and 0 < target < end, "Stock reference outside image")
        put(stock, site, target+shift)
        fix.append(site+shift)
    check(len(fix) == len(set(fix)), "Overlapping relocations")
    head = bytearray(original[:64])
    for pos in [12,16,28]:
        put(head, pos, big(head,pos) + shift)
    put(head, 20, limit+64)
    put(head, 32, len(fix))
    result = bytes(head + prefix + stock) + struct.pack(f">{len(fix)}I", *sorted(fix))
    # Reverse all bindings independently to check every unmodified byte.
    restored = bytearray(result[64+shift:big(result,16)])
    for site in sites(original):
        put(restored, site, big(restored,site)-shift)
    for pc in calls:
        restored[pc:pc+4] = original[64+pc:68+pc]
    check(restored == original[64:big(original,16)], "Unrelated camera change")
    check(len(sites(result)) == len(fix), "Relocation table")
    return result


# Only the vendor body is needed from the offline page. Strip the previous
# module, undo its relocations and restore the reviewed call sites. The
# resulting body must match the stock camera with sorted relocation sites.
def vendor_app(app, cnm, from_page):
    if from_page:
        services, calls = (CNM_SERVICES, CNM_CALLS) if cnm else (SERVICES, CALLS)
        text, end = CNM_LAYOUT if cnm else (0xeac00, 0x1ee558)
        shift = big(app, 12) - 64 - text
        check(shift > 0 and app[64:68] == branch(0, shift, False), "Camera entry")
        head = bytearray(app[:64])
        body = bytearray(app[64+shift:big(app, 16)])
        offsets = [s-shift for s in sites(app) if s >= shift]
        for site in offsets:
            put(body, site, big(body, site)-shift)
        for pc, (_, target) in calls.items():
            body[pc:pc+4] = branch(pc, services[target]) if target else bytes.fromhex("003098e5")
        align(body, cnm, 0, restore=True)
        for pos in (12, 16, 28):
            put(head, pos, big(head, pos)-shift)
        put(head, 20, end+64)
        put(head, 32, len(offsets))
        data = bytes(head + body)
    else:
        offsets = sorted(sites(app))
        data = app[:big(app, 28)]
    original = data + struct.pack(f">{len(offsets)}I", *offsets)
    expected = ("7d4b9270aaa95542a18671da541895c5c181f9e2a2154e58b2d71337fec9b4e6" if cnm else
                "4573422e4c2b808b84e4e881a50d2da3b5594cd65ecc249f2be177515ca69065")
    check(digest(original) == expected, "Manufacturer camera body mismatch")
    return original


def align(data, cnm, offset, restore=False):
    literal, ref = (0xf3c10, 0x1f108) if cnm else (0xf0cfc, 0x1e8e4)
    old = b"--ipcamera\r\nContent-Type: image/jpeg\r\nContent-Length: %d\r\n\r\n"
    new = old.replace(b"%d", b"%6d")
    if restore:
        old, new = new, old
    at = offset + literal
    check(big(data, offset+ref) == literal+offset and data[at:at+64] == old.ljust(64, b"\0"),
          "Unexpected MJPEG format location")
    data[at:at+64] = new.ljust(64, b"\0")
