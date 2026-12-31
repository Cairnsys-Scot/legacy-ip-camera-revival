# Components and distribution review

This is an unofficial modification of two manufacturer firmware releases. The original camera firmware and Web UI contain third-party code and assets. The pages in `cameras/*/download.html` embed modified ROMFS and Web UI packages, including compiled manufacturer components. The files under `cameras/*/web/` include adaptations of the original interfaces. The reference versions and region hashes are recorded in the two `model.json` files.

The ARM build uses [Mbed TLS 3.6.8](https://github.com/Mbed-TLS/mbedtls/releases/tag/mbedtls-3.6.8) with the configuration in `src/call_tls.h`. The [upstream licence text](licenses/Mbed-TLS.txt) is included. The build uses GCC and links compiler support from libgcc. Neither the compiler nor the Mbed TLS source archive is bundled.

Before public distribution, review permissions and applicable notices and source requirements for the embedded firmware, original UI assets and linked components. Choose a licence for the project's original contributions separately. This package does not assign a new licence to manufacturer or third-party material.
