# Storage Options PTZ IP Camera

[Download the tested Web UI package](./web-settings.bin?raw=true) · 831,463 bytes

**Use the Web UI update field only.** The system firmware update field takes a different type of file.

## Compatibility

Tested on one Storage Options PTZ camera with a Winbond W90N745 processor, 4 MiB flash, system firmware `17.22.2.41` and original Web UI `20.8.1.92`. Compatibility with other revisions and similar-looking cameras is unconfirmed. The update retains the original Web UI version number.

## Installation

1. Check the hardware and software versions. Keep a known-good copy of your original Web UI and back up your settings before proceeding.
2. Download `web-settings.bin` and compare its SHA-256 checksum with the value below.
3. In the camera's upgrade page, select **Upgrade Device Embedded Web UI** or **Update Web UI**. Choose the downloaded file and submit it once.
4. Keep power connected until the camera restarts. Reload the page with the browser cache cleared.
5. Choose **Modern Browser (Video + Audio)**. Select **Audio** to listen to the camera microphone and select it again to stop. Talkback and recording are unavailable in this mode.

~~~text
b73a17c7d4b3e08db392e2394aa6279471d4189916128203fd16cd2bdd79b510
~~~

## Startup movement

Open **System → Pan and tilt**, tick **Do not auto center on boot**, then select **Save settings**. Check for **Settings confirmed** before restarting. This also clears the startup preset selection while keeping saved positions. The installation reboot still uses the previous settings. This option cannot repair a faulty motor or position sensor.

## What changed

The viewer plays MJPEG video and decodes the camera's audio in the browser. This build also revises the English settings, includes a custom banner and removes the bundled ActiveX control. The camera's operating system and network services are unchanged. Keep the camera off the public internet.

The editable components are [listen.js](./listen.js), [ptz.htm](./ptz.htm) and [english.tsv](./english.tsv). Only the binary package goes into the updater.
