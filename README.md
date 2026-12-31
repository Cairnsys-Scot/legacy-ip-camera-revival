# Cairnsys Legacy IP Camera Revival

**Standing against enshittification.**

An IP camera can still have a working sensor, microphone and pan-and-tilt mechanism long after its browser plug-in stops working. This project updates the camera's own web interface so you can use it from a phone or computer without ActiveX.

Cairnsys firmware modifications for two Winbond W90N745 IP cameras. Use a modern browser for live MJPEG video, pan and tilt, two-way audio and motion-triggered or continuous MKV recording over FTP.

**Experimental firmware for the two tested 4 MiB boards only.** Match the camera, board and both original versions before proceeding. Similar-looking cameras can have different flash layouts. An incompatible update can prevent booting.

> **Do not install either BIN unless the PCB matches the linked photograph.** Compare the printed board number and layout, flash capacity and both original firmware versions. Both cameras have a W90N745 processor, so that marking alone cannot identify the correct package.

| Camera | PCB photo and checks | System | Web UI | Offline generator |
| --- | --- | --- | --- | --- |
| CNM | [55-54101G](cameras/cnm/README.md) | 21.37.2.47 | 10.0.4.19 | [cameras/cnm/download.html](cameras/cnm/download.html) |
| Storage Options PTZ, S29GL032N | [APM-MJPEG-PT-V1.2](cameras/storage-options/README.md) | 17.22.2.41 | 20.8.1.92 | [cameras/storage-options/download.html](cameras/storage-options/download.html) |

While signed in, check Device Info or Device Status, or read `sys_ver` and `app_ver` at `/get_status.cgi`. Keep the rest of that response private. If you have an original 4 MiB flash read, each offline page can compare the three factory firmware regions locally. A match still requires a physical PCB check.

## Get the two BIN files without compiling

1. Download the repository using **Code → Download ZIP** and extract it. Open the correct `download.html` from the table in your browser. GitHub's file preview shows the source. The extracted page works offline.
2. Click **Generate private System BIN** once for each camera. Keep this file private. Every click creates a new device secret.
3. Click **Download Web UI BIN**. This file is the same for every camera of that model. Find both files in your browser's downloads.

The pages contain everything needed for these downloads. No camera login, compiler, web server or flash dump is needed. If a page opens as text, confirm you extracted the ZIP and opened the HTML file in a browser.

## Build from source

On Windows, install Python 3.12 and Arm GCC 10.3.1, then put the official Mbed TLS 3.6.8 archive in Downloads. See the [step-by-step build guide](docs/BUILD.md) for the exact files, tool locations and optional stock-firmware build.

Double-click **Build.cmd** or open PowerShell in the folder containing this README and run

```powershell
py -3.12 .\build.py
```

To build only one camera, append `cnm` or `storage-options`. The console prints the output directory. Each run creates a new `build/<run>/<camera>/` with the two BIN files and a reusable offline page.

This builds the four Cairnsys ARM programs, links them with the manufacturer's camera software and repacks the Web UI. The default build takes the required original components from the checked-in offline pages. The manufacturer kernel, drivers and application are supplied as compiled components. See [third-party components](THIRD_PARTY.md).

## Before installing

- Keep two verified flash reads and a working UART recovery method. Stop recording, connect wired Ethernet, use stable power and leave power connected throughout each update.
- **Storage Options loses PPPoE.** Use HTTP port 80. **CNM** uses a separate USB audio timing implementation. Never cross-flash the models.
- Use an isolated, trusted network. HTTP and FTP carry unencrypted data. Do not expose the cameras to the internet.

Sign in as administrator. On CNM use **Maintain → Upgrade Firmware** in HTTP mode. On Storage Options use **System → Firmware and Web UI**. Follow the field names in the offline page.

1. Upload the **System** BIN in the firmware field. Wait for a complete restart and check HTTP, HTTPS and the upgrade menu.
2. Upload the matching **Web UI** BIN in the Web UI field unless that exact Controls release is already installed. Wait for restart and reload with **Ctrl+F5**.

## Using the camera

| Feature | CNM | Storage Options |
| --- | --- | --- |
| Audio settings | Beside Maintain | Audio and video |
| Target frame rate at 640×480 | Below Reset image | Microphone bar above the video |
| Microphone | USB | Analogue WM8731 |
| Current System build | USB Clock | FTP Rate |

The 1–30 fps target applies to live video and FTP MKV clips. Low light, audio priority and FTP traffic can reduce the actual rate. Changing resolution or restarting resets the target to 15 fps. Check **Stats**. On CNM, start at 15 fps until tested in daylight.

For Talk, grant microphone permission. If your browser blocks microphone access over HTTP, the viewer offers a same-tab HTTPS option on port 8443. Verify the certificate fingerprint against UART. Start at low volume.

## Project layout

- [cameras/cnm](cameras/cnm/) and [cameras/storage-options](cameras/storage-options/) hold board-specific code, UI files and one offline generator each.
- [src](src/) holds shared ARM, audio, recording and streaming code.
- [tools](tools/) holds the compiler driver, image readers, linker, packer and download-page template.
- [docs/BUILD.md](docs/BUILD.md) explains editing, rebuilding and verification.

The 30 December 2026 packages were checked offline against the existing releases. Package checks do not establish reliable operation on hardware. Keep personal firmware, camera settings and recordings out of issues and pull requests.

## Earlier Storage Options release

The [Storage Options archive](./archive/storage-options/) contains the original installation guide, camera photo and earlier listen-only Web UI with its source files. The [existing download page](https://cairnsys-scot.github.io/legacy-ip-camera-revival/) is for that earlier release. Use the matching offline generator above for the current builds. Keep the System and Web UI files from the same release together.

## Tell us about your camera

Open an issue in the **Issues** tab and include the following details.

- Manufacturer, model and hardware revision
- System firmware and web interface versions, if shown separately
- Browser, operating system and device
- What you tried, what you expected and what happened

Remove credentials, serial numbers, network addresses and private footage before posting. Please do not attach full firmware dumps or configuration backups to public issues.

## Before testing

Keep older cameras off the public internet. A browser update does not address security defects in the underlying firmware. Use a VPN for remote access and check the exact hardware revision before applying any firmware update.
