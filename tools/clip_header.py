"""Build just the immutable Matroska track metadata for the ARM writer."""
import struct


def element(key, data):
    assert len(data) < 16383
    size = (len(data) | 0x4000).to_bytes(2, "big")
    return bytes.fromhex(key) + size + data


def header(out):
    ebml = element("1a45dfa3", element("4282", b"matroska") +
                   element("4287", bytes([4])) + element("4285", bytes([2])))
    info = element("1549a966", element("2ad7b1", (1000000).to_bytes(3, "big")) +
                   element("4d80", b"Cairnsys") + element("5741", b"Cairnsys"))
    def track(n, codec, media):
        return element("ae", b"".join(element(k, bytes([n])) for k in ("d7", "73c5", "83")) +
                       element("9c", bytes([0])) + element("86", codec) + media)
    video = track(1, b"V_MJPEG", element("e0", element("b0", b"WW") + element("ba", b"HH")))
    audio = track(2, b"A_PCM/INT/LIT", element("e1", element("b5", struct.pack(">f", 8000)) +
                                             element("9f", bytes([1])) + element("6264", bytes([16]))))
    data = ebml + bytes.fromhex("1853806701ffffffffffffff") + info + element("1654ae6b", video + audio)
    text = f"#define WIDTH_AT {data.index(b'WW')}\n#define HEIGHT_AT {data.index(b'HH')}\n"
    text += f"#define RATE_AT {data.index(struct.pack('>f', 8000))}\n"
    depth = data.index(bytes.fromhex("6264400110")) + 4
    text += f"#define DEPTH_AT {depth}\n"
    text += "static const unsigned char mkv_header[] =\n{\n    " + ", ".join(map(str, data)) + "\n};\n"
    (out / "clip_header.inc").write_text(text, encoding="ascii")
