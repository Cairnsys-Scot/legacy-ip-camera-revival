"""Build or verify the Cairnsys camera packages with Python 3.12."""
import argparse
import datetime
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parent
sys.dont_write_bytecode = True
sys.path.insert(0, str(ROOT / "tools"))

import compile_arm
import package
import pages
from formats import check, digest

MODELS = ("cnm", "storage-options")


def compiler(path):
    if path:
        candidates = [path]
    else:
        candidates = sorted(Path("C:/ST").glob("STM32CubeIDE*/*/plugins/*/tools/bin/arm-none-eabi-gcc.exe")) if os.name == "nt" else []
        if shutil.which("arm-none-eabi-gcc"):
            candidates.append(Path(shutil.which("arm-none-eabi-gcc")))
    for exe in candidates:
        if exe.is_file():
            version = subprocess.check_output([exe, "-dumpfullversion"], text=True).strip()
            if path or version == "10.3.1":
                print("Compiler", exe, version, flush=True)
                return exe.absolute()
    raise ValueError("Install Arm GCC 10.3.1 or supply --gcc with the full executable path. See docs/BUILD.md.")


def archive(path):
    filename = compile_arm.ARCHIVE
    for candidate in ([path] if path else [ROOT / filename, Path.home() / "Downloads" / filename]):
        if candidate.is_file():
            return candidate
    raise ValueError("Place " + filename + " in Downloads or use --mbedtls. See docs/BUILD.md.")


def build(camera, args, temp, gcc, sdk):
    print(camera.name, flush=True)
    if args.stock:
        rom, base = package.stock(camera, args.stock)
    else:
        original, base = package.load_page(camera)
        rom = original[20:]
        if args.verify or args.from_page:
            check(pages.render(camera, original, base) == (camera / "download.html").read_bytes(),
                  "Download page does not match the template")
            return original, base

    out = temp / camera.name
    programs = compile_arm.compile_all(camera, out, gcc, sdk)
    if not args.custom:
        for name, expected in package.model(camera)["arm_sha256"].items():
            check(digest(programs[name]) == expected, name + " differs from release. Check compiler and sources.")
    symbols = json.loads((out / "clip.json").read_bytes())
    system = package.assemble(camera, rom, programs, symbols, not args.stock)
    web = package.web_image(camera, base, not args.stock)
    if args.custom:
        package.verify(camera, system, web)
    else:
        package.verify_release(camera, system, web)
    return system, web


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("camera", choices=("all", *MODELS), nargs="?", default="all")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--verify", action="store_true", help="check both embedded packages without writing files")
    mode.add_argument("--from-page", action="store_true", help="produce BINs directly from offline HTML without compiling")
    mode.add_argument("--stock", type=Path, help="build one camera from a matching original 4 MiB dump instead of HTML")
    parser.add_argument("--custom", action="store_true", help="permit source changes, retain layout checks")
    parser.add_argument("--gcc", type=Path, help="full path to arm-none-eabi-gcc")
    parser.add_argument("--mbedtls", type=Path, help="path to the official " + compile_arm.ARCHIVE)
    parser.add_argument("--out", type=Path, default=ROOT / "build", help="parent directory for a fresh private run")
    args = parser.parse_args()
    if args.custom and (args.verify or args.from_page):
        parser.error("--custom requires compilation")
    if args.stock and args.camera == "all":
        parser.error("--stock requires one camera name")
    cameras = [ROOT / "cameras" / c for c in (MODELS if args.camera == "all" else (args.camera,))]
    with tempfile.TemporaryDirectory(prefix="cairnsys-") as work:
        temp = Path(work).resolve()
        gcc = sdk = None
        if not (args.from_page or args.verify):
            check(sys.version_info >= (3, 12), "Please use Python 3.12 for compilation")
            gcc = compiler(args.gcc)
            sdk = compile_arm.unpack_tls(archive(args.mbedtls), temp / "sdk")
        results = {}
        for camera in cameras:
            system, web = build(camera, args, temp, gcc, sdk)
            private = package.personalise(system)
            package.verify(camera, private, web)
            page = pages.render(camera, system, web, args.custom)
            print("  " + ("Custom layout checks passed" if args.custom else "Release checks passed"))
            results[camera] = private, web, page
        if args.verify:
            return
        args.out.mkdir(parents=True, exist_ok=True)
        run = Path(tempfile.mkdtemp(prefix=datetime.datetime.now().strftime("%Y%m%d-%H%M%S-"), dir=args.out.resolve()))
        for camera, (private, web, page) in results.items():
            dest = run / camera.name
            dest.mkdir()
            sysname, webname = pages.names(camera, args.custom)
            for name, data in ((sysname, private), (webname, web), ("download.html", page)):
                with (dest / name).open("xb") as handle:
                    handle.write(data)
                check((dest / name).read_bytes() == data, "Output readback failed")
            print("  Files in", dest)
        print("Keep System BINs private. Generate a different one for each camera.")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit("Build failed: " + str(error))
