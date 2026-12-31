# Storage Options PTZ IP Camera · Earlier release

> **Archived instructions.** For the current firmware, use the [Storage Options hardware and download guide](../../cameras/storage-options/README.md). Keep the System and Web UI files from the same release together.

![Black Storage Options PTZ IP camera with infrared LEDs and Wi-Fi antenna](./camera.jpg)

> **Do not install either file unless your camera's PCB matches this photograph.** Disconnect power before inspection. With the Ethernet socket at the bottom, look for **APM-MJPEG-PT-V1.2** along the top edge and `2011.1.17` below it. Check the component layout, 4 MiB S29GL032N flash and both original versions. If anything differs or is uncertain, stop.

[![Storage Options APM-MJPEG-PT-V1.2 main PCB](../../cameras/storage-options/storage%20options%20newer%20chipset.jpg)](../../cameras/storage-options/storage%20options%20newer%20chipset.jpg)

See the [board identification guide](../../cameras/storage-options/README.md) for further checks. The offline generator linked there is for the newer firmware release. Keep both files from the same release together.

**[Open the Cairnsys firmware download page](https://cairnsys-scot.github.io/legacy-ip-camera-revival/)**

**Upgrading from an earlier Cairnsys release?** Install both files in order even if your login page already offers HTTP and HTTPS. The system update contains the HTTPS viewer. The Web UI update adds touch controls to the HTTP viewer. The full update uses **two files**. Your browser creates the first one specifically for your camera. You won't find it in the GitHub file list.

> **Check compatibility before downloading.** The tested camera uses a Winbond W90N745 processor and S29GL032N flash (4 MiB). Its original system firmware is **17.22.2.41** and its Web UI is **20.8.1.92**. Similar-looking cameras may have different hardware. Stop if you can't confirm a match. This unofficial update removes PPPoE.

## 1. Connect and check the camera

1. Connect the camera to your router with an Ethernet cable. Use a trusted, isolated local network and stable power. Keep the camera off the public internet.
2. Open `http://<camera-IP>/` in your browser, replacing `<camera-IP>` with the camera's local address. Use HTTP port 80.
3. Choose **Server Push Mode** and sign in as an administrator. Open **For Administrator** and check the versions under **Device Info** or **Device Status**.
4. Back up your settings and keep a known-good copy of the original firmware. Make sure you can recover the camera if an update fails.

## 2. Download both files

Open the **[firmware download page](https://cairnsys-scot.github.io/legacy-ip-camera-revival/)** in a separate tab. Leave the camera tab open.

1. Click **Download System Firmware**. Your browser creates `system-cairnsys.bin` locally with a unique secret. Keep this file private.
2. Click **Download Web UI** to save `web-modes.bin`. This adds the two viewing modes to the login screen.

> **Updating multiple cameras?** For best security, download a fresh System Firmware file for each camera. You can reuse the same Web UI file across all compatible cameras.

The older `web-settings.bin` in this folder is a listen-only update. Skip it for this installation.

## 3. Install the system firmware first

1. Return to the camera tab. Under **For Administrator**, open **Upgrade Device Firmware**.
2. In the **Upgrade Device Firmware** row, choose `system-cairnsys.bin` and click **Submit** once.
3. Leave power and Ethernet connected while the camera restarts. Wait until you can open the camera over HTTP and sign in again. If it doesn't come back online, stop here.

## 4. Install the Web UI

1. Sign in again and return to **For Administrator → Upgrade Device Firmware**.
2. This time use the **Upgrade Device Embedded Web UI** row. Choose `web-modes.bin` and click **Submit** once.
3. Wait for the restart, then reopen the camera over HTTP. If the old login page appears, press **Ctrl + F5** to refresh it.

## 5. Choose a viewing mode

- **HTTP** gives faster video, pan and tilt controls and listening. Choose this for everyday viewing on an isolated network.
- **HTTPS** adds two-way audio. Select it on the login screen to connect on port 8443. Only one HTTPS viewer can connect at a time.

The camera uses a self-signed certificate that changes after each reboot. Before signing in over HTTPS, compare the certificate's SHA-256 fingerprint with the camera's `CS CERT SHA256` message on its UART serial console. If you can't verify it, don't enter credentials through the warning.

For two-way audio, select **Audio** to hear the camera and **Talk** to speak through it. Allow microphone access when prompted. If video slows down during a call, try 320 × 240 or 160 × 120.

## Pan and tilt

Tap an arrow for a short movement or hold it to keep moving. Release to stop. The centre button recentres the camera. The vertical and horizontal patrol buttons start a sweep. Use the square button below each one to stop it.

In HTTPS mode, choose a preset number from 1 to 15. **Save** stores the current position and **Go** recalls it. You can adjust the picture and move the camera while talking. Opening a settings group ends the call and switches to unencrypted HTTP after confirmation.

## Startup movement

Under **System → Pan and tilt**, select **Do not auto center on boot**, then **Save settings**. Look for **Settings confirmed**. This clears the startup preset selection while keeping saved positions. The installation reboot still uses the previous settings.

## Earlier Web UI only

The [older Web UI package](./web-settings.bin?raw=true) adds browser video and listening without changing the system firmware. Its editable components are [listen.js](./listen.js), [ptz.htm](./ptz.htm) and [english.tsv](./english.tsv). Its SHA-256 checksum is `b73a17c7d4b3e08db392e2394aa6279471d4189916128203fd16cd2bdd79b510`.
