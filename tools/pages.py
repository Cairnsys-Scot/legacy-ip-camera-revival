"""Render an offline generator. It contains only an empty device slot."""
import base64
import json
from pathlib import Path

from formats import check
from package import STOCK_REGIONS, STOCK_SIZE, model, slot_info

HERE = Path(__file__).resolve().parent


def names(camera, custom=False):
    prefix = "CNM" if camera.name == "cnm" else "Storage-Options"
    release = "USB-Clock" if camera.name == "cnm" else "FTP-Rate"
    return (prefix + "-System-" + ("Custom" if custom else release) + "-Private.bin",
            prefix + "-Web-UI-" + ("Custom" if custom else "Controls") + ".bin")


def render(camera, system, web, custom=False):
    info = model(camera)
    slot, crc, index, raw = slot_info(system)
    sysname, webname = names(camera, custom)
    labels = {"kernel": "Kernel", "rom": "System (ROMFS)", "web": "Web UI"}
    regions = [[labels[name], start, info[name + "_size"], info[name + "_sha256"]]
               for name, start in STOCK_REGIONS]
    fields = dict(DUMPSIZE=str(STOCK_SIZE), REGIONS=json.dumps(regions),
                  PHOTO=base64.b64encode((camera / info["pcb_photo"]).read_bytes()).decode(),
                  BOARD=info["pcb"], PRINTED=info["pcb_date"], NAME=info["name"], SYSVER=info["system"], UIVER=info["ui"],
                  SYSNAME=sysname, WEBNAME=webname, SYSSIZE=f"{len(system):,}", WEBSIZE=f"{len(web):,}",
                  SLOT=str(slot), CRC=str(crc), TAIL=str(len(raw)-index),
                  LOGO=base64.b64encode((HERE / "brand.gif").read_bytes()).decode())
    if camera.name == "cnm":
        fields.update(
            EDITION="USB audio timing &middot; 30 December 2026",
            LOCATION="upper right, above R81 and R82",
            LAYOUT="Look for the metal crystal Y1 above and to the left of U1, and switch SW1 to the right of U2.",
            COMPAT="Only this CNM board has been checked. Never use these files on Storage Options cameras.",
            MENU="Sign in as administrator via HTTP or the original Mode 2. Open Maintain &rarr; Upgrade Firmware.",
            SYSFIELD="Upgrade Device Firmware", WEBFIELD="Upgrade Device Embeded Web UI",
            TIPS="Look below Reset image for the target frame rate and beside Maintain for Audio settings. "
                 "Keep 15 fps until tested in daylight. For 48 kHz audio, check cs_usbclock=1 and cs_hz=48000 "
                 "in get_status.cgi after startup. The USB clock change leaves calendar time unchanged.")
    else:
        fields.update(
            EDITION="FTP recording &middot; 30 December 2026",
            LOCATION="top edge, next to the row of six holes",
            LAYOUT="Look for the audio chip to the left of U1 and the MCLK pad between U1 and U2.",
            COMPAT="S29GL032N flash only. This update removes PPPoE. Never use these files on CNM cameras.",
            MENU="Sign in as administrator on HTTP port 80 and open System &rarr; Firmware and Web UI.",
            SYSFIELD="Update system firmware", WEBFIELD="Update Web UI",
            TIPS="Look on the microphone bar for the target frame rate. Open Audio and video for gain, rate "
                 "and recording format. Allow several seconds for microphone clock checks. Leave Bridge gaps "
                 "off initially. It affects live playback only. Check cs_gap in get_status.cgi for lost banks.")
    if custom:
        fields["EDITION"] = "Custom build &middot; unverified"
    html = (HERE / "download.html.in").read_text("utf-8")
    if custom:
        html = html.replace("Skip this step if the same Controls release is installed.", "Use the matching custom Web UI.")
        html = html.replace("bytes &middot; Controls", "bytes &middot; Custom")
    for key, value in fields.items():
        html = html.replace("@@" + key + "@@", value)
    for key, value in (("SYSTEM", system), ("WEB", web)):
        html = html.replace("@@" + key + "@@", base64.b64encode(value).decode())
    check("@@" not in html, "Unfilled template field")
    return html.encode("utf-8")
