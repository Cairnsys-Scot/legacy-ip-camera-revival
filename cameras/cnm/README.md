# CNM hardware check

> **Do not install the System or Web UI file unless your camera's PCB matches this photograph.** Stop if the board marking, revision, component layout or firmware versions differ, or you cannot confirm a match.

## Identify the board

Disconnect power before inspection. Orient the board with the Ethernet socket at the bottom. Look for **55-54101G** at the upper right, above R81 and R82. The photographed board also reads `2012-04-16/CM`. Check the positions of the metal crystal Y1 above and left of U1 and switch SW1 to the right of U2.

[![Tested CNM main PCB marked 55-54101G](./CNM%20PCB.jpg)](./CNM%20PCB.jpg)

Select the photo to enlarge it. This is the only CNM layout verified for this project. The shared processor does not make the Storage Options firmware interchangeable.

## Confirm the camera and firmware

| Check | Tested CNM |
| --- | --- |
| PCB | `55-54101G` |
| Processor at U1 | Nuvoton W90N745 |
| Flash | 4 MiB (32 Mbit) |
| Original System (`sys_ver`) | `21.37.2.47` |
| Original Web UI (`app_ver`) | `10.0.4.19` |

1. Compare the flash part number with its capacity marking or part specification. U2 in the photograph is working memory. Its marking does not identify the flash. A 2 MiB board is unsupported.
2. With the camera reassembled, sign in and read the versions in Device Info or Device Status. Alternatively, open `/get_status.cgi` at the camera's address and compare both fields above. Do not post the full response.
3. If you have the original factory flash backup, open [download.html](./download.html) locally from the extracted project. Expand **Optional check of an original flash backup**. Select the complete 4,194,304-byte read. A settings export or update BIN will not work.
4. The page checks the kernel, System (ROMFS) and Web UI against the tested factory versions. It does not send the file anywhere or compare device settings. A modified camera may fail even if the version numbers match. If any region differs, stop and check the original pre-upgrade backup. A firmware match alone cannot verify the board.

Keep two matching flash reads and a tested recovery method. Follow the [installation instructions](../../README.md#before-installing) only after confirming compatibility.
