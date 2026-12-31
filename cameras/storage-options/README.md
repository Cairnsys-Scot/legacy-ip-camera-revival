# Storage Options PTZ hardware check

> **Do not install the System or Web UI file unless your camera's PCB matches this photograph.** Stop if the board marking, revision, component layout or firmware versions differ, or you cannot confirm a match.

## Identify the board

Disconnect power before inspection. Orient the board with the Ethernet socket at the bottom. Look for **APM-MJPEG-PT-V1.2** on the top edge next to the row of six holes. The photographed board also reads `2011.1.17`. Look for the audio chip to the left of U1 and the MCLK pad between U1 and U2.

[![Tested Storage Options PTZ main PCB marked APM-MJPEG-PT-V1.2](./storage%20options%20newer%20chipset.jpg)](./storage%20options%20newer%20chipset.jpg)

Select the photo to enlarge it. The older Storage Options chipset is unsupported. The case can look similar. This update removes PPPoE.

## Confirm the camera and firmware

| Check | Tested Storage Options PTZ |
| --- | --- |
| PCB | `APM-MJPEG-PT-V1.2` |
| Processor at U1 | Nuvoton W90N745 |
| Flash | S29GL032N, 4 MiB (32 Mbit) |
| Original System (`sys_ver`) | `17.22.2.41` |
| Original Web UI (`app_ver`) | `20.8.1.92` |

1. Compare the flash part number with its capacity marking or part specification. U2 in the photograph is working memory. Its marking does not identify the flash. A 2 MiB board is unsupported.
2. With the camera reassembled, sign in and read the versions in Device Info or Device Status. Alternatively, open `/get_status.cgi` at the camera's address and compare both fields above. Do not post the full response.
3. If you have the original factory flash backup, open [download.html](./download.html) locally from the extracted project. Expand **Optional check of an original flash backup**. Select the complete 4,194,304-byte read. A settings export or update BIN will not work.
4. The page checks the kernel, System (ROMFS) and Web UI against the tested factory versions. It does not send the file anywhere or compare device settings. A modified camera may fail even if the version numbers match. If any region differs, stop and check the original pre-upgrade backup. A firmware match alone cannot verify the board.

Keep two matching flash reads and a tested recovery method. Follow the [installation instructions](../../README.md#before-installing) only after confirming compatibility.
