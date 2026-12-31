# Building the firmware on Windows

If you just want to install the existing release, use the [offline pages](../README.md#get-the-two-bin-files-without-compiling). They contain a reusable System template with an empty device slot and the matching Web UI. Opening the page does not contact a camera.

## 1. Set up the tools once

1. Extract the whole project into a writable folder, for example `C:\Camera`. Keep the two camera folders and the shared files together. Use the folder that contains `build.py` as your working directory.
2. Install 64-bit **Python 3.12** with the Windows Python launcher. The build uses only the standard library. Open PowerShell in the project folder. Run `py -3.12 --version`. If you have Python 3.12 without the launcher, substitute `python` for `py -3.12` below.
3. Install the **GNU Arm compiler and binutils**. The reference build used STM32CubeIDE **1.11.0** with its bundled GNU Tools for STM32 **10.3-2021.10**, GCC **10.3.1 20210824**. There is no IDE project to import. The script looks under `C:\ST\STM32CubeIDE*\STM32CubeIDE\plugins\*\tools\bin` and on PATH. Keep `arm-none-eabi-gcc.exe`, `nm`, `readelf`, `objcopy` with the same Arm prefix and the compiler's libraries together.
4. Download **mbedtls-3.6.8.tar.bz2** from the [Mbed TLS 3.6.8 release assets](https://github.com/Mbed-TLS/mbedtls/releases/tag/mbedtls-3.6.8). Use that exact archive, leaving it compressed in your Windows Downloads folder or beside `build.py`. GitHub's automatic source ZIP has different contents. The build checks SHA-256 before extraction.

Expected archive SHA-256

```text
bc54b818e87f49c0b3281dd85d24adaede0e63b4e822e3fbd49c005a38b9595b
```

To locate your compiler or check the archive in PowerShell, use

```powershell
Get-ChildItem C:\ST -Recurse -Filter arm-none-eabi-gcc.exe | Select-Object -ExpandProperty FullName
Get-FileHash "$HOME\Downloads\mbedtls-3.6.8.tar.bz2" -Algorithm SHA256
```

## 2. Check and compile

The first command below checks the offline pages and tests personalisation in memory. The second builds both cameras. Double-clicking `Build.cmd` runs the second command and leaves the console open.

```powershell
py -3.12 .\build.py --verify
py -3.12 .\build.py
```

Other choices, run individually as needed

| Goal | PowerShell command |
| --- | --- |
| Compile only CNM | `py -3.12 .\build.py cnm` |
| Compile only Storage Options | `py -3.12 .\build.py storage-options` |
| Generate files from both pages without a compiler | `py -3.12 .\build.py --from-page` |
| Use tools in other folders | `py -3.12 .\build.py cnm --gcc "D:\Arm\bin\arm-none-eabi-gcc.exe" --mbedtls "D:\SDK\mbedtls-3.6.8.tar.bz2"` |
| Choose a private output parent | `py -3.12 .\build.py --out "D:\Camera builds"` |

Compilation is offline. No serial port, camera connection, old build cache, Python packages or separate Make installation is required.

## 3. Find the files

Wait for **Release checks passed** and the printed output paths. Inside `build/<run>/` each selected camera has three files.

| Folder | Private System file | Web UI file |
| --- | --- | --- |
| `cnm` | `CNM-System-USB-Clock-Private.bin` | `CNM-Web-UI-Controls.bin` |
| `storage-options` | `Storage-Options-System-FTP-Rate-Private.bin` | `Storage-Options-Web-UI-Controls.bin` |

The third file is `download.html`, generated from the same build before personalisation. Use it for additional cameras of that exact type. The System BIN includes a fresh 48-byte secret, so its hash changes each time. The reusable System template and Web UI must match the hashes in the camera's `model.json` for a standard build. Never flash the blank template or publish the private BIN. See [installation order](../README.md#before-installing).

## Alternative input from original stock flash

This route compiles without either download page. Use an original unmodified 4 MiB flash read from one supported model. A web-upgrade BIN or a dump of an already modified camera will fail. Keep the dump outside the project. Select one model per command and substitute the actual path.

```powershell
py -3.12 .\build.py cnm --stock "D:\Private\cnm-stock.bin"
py -3.12 .\build.py storage-options --stock "D:\Private\storage-stock.bin"
```

For a read-only check without compiling, open the extracted camera's `download.html` and expand **Optional check of an original flash backup**. It reads only the three reference regions locally. Both the checker and the packer use the offsets in `tools/package.py` and the lengths and SHA-256 values in `model.json`. A match cannot establish physical compatibility.

The packer checks the kernel, ROMFS and Web UI regions against the selected model's sizes and SHA-256 values. Only ROMFS and Web UI content enter the upgrade files. The bootloader and settings are excluded. Keep the board checks intact.

## Editing the project

| Change | Edit here |
| --- | --- |
| PCB reference | The JPEG named in each camera's `model.json` is embedded into its offline generator. Keep it outside `web/` so it stays out of both BIN files. |
| HTTP pages and assets | `cameras/<camera>/web/` under the original paths. `web-files.txt` gives record order. Unchanged assets come from the selected input. |
| HTTPS viewer | `cameras/<camera>/https.html`. The compiler rebuilds the embedded page and script hash. |
| Microphone startup or CNM USB timing | `cameras/<camera>/mic_boot.c` or `cameras/cnm/clip_usb.c` |
| Recording, rate and audio | `src/clip_ftp.c`, `src/clip_rate.c`, `src/clip_audio.c`, `src/clip_media.c` |
| Talk and secure viewer | `src/http_speaker.c`, `src/speaker.c`, `src/ram_call.c` and `src/call_*.c` |
| Packaging and offline download text | `tools/package.py`, `tools/download.html.in` and the model fields in `tools/pages.py` |

Preserve the legacy Web UI byte encodings and line endings. To change an existing vendor file, place the replacement at its exact path under `web/`. Removing an override while building from the release page falls back to that release's copy. Use stock input to recover the original vendor copy.

For intentional source edits, run for example

```powershell
py -3.12 .\build.py cnm --custom
```

Custom builds retain input, layout, capacity and readback checks but skip the exact release output comparisons. Their filenames and generated page are marked custom. Treat them as untested. The script leaves the checked-in pages unchanged. When preparing another release, retain the original base, review the new layout and update the manifests together with the pages. Verify a rebuild from both input routes before distributing it. Changes to the application hooks may also require changes to `tools/link.py`.

## What the build checks

`tools/compile_arm.py` cross-compiles **clip**, **micboot**, **http_speaker** and **micviewer** for ARM7TDMI, checks relocations and converts them to bFLT. `tools/link.py` recovers the reviewed vendor application from the selected input and attaches the compiled extension. `tools/package.py` rebuilds ROMFS and the Web UI, checks partition bounds and reads back the embedded programs. Temporary compiler objects and the extracted TLS library are discarded after each run.

If verification fails, re-extract the project and check for line-ending changes. If an ARM hash differs, check the exact compiler version. Other compiler or compression versions can change output bytes. A ROMFS capacity error means the program needs to be smaller. Do not enlarge the slot or bypass model checks to force a build.

Before submission, check that only project source, documentation, licence notices, intended UI assets and the two reusable pages are included. Keep all dumps, device logs, recordings, compiled outputs and secrets private.
