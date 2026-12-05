# Miniloong Pocket 1 target

Specifications retrieved 2026-10-21; these are published specifications, not measurements.

| Component | Published specification |
| --- | --- |
| SoC | Rockchip RK3566, quad-core ARM Cortex-A55 (64-bit capable) |
| GPU | Mali-G52, advertised at 800 MHz |
| RAM | 1 GB LPDDR4 (retailer specification; some reviews say DDR3) |
| Display | 4-inch IPS, 960×720, 4:3; advertised 450 nits |
| Internal storage | 8 GB eMMC |
| Battery | 4,000 mAh |
| Wireless | Wi-Fi, Bluetooth 4.2 |
| Connections | USB-C, HDMI |
| Controls | Physical D-pad, ABXY, shoulders, Start/Select, Hall-effect stick |
| Stock firmware | Linux-based LOONGOS |
| Weight / size | 258 g; 165×79×17.8 mm |

Sources:
- [KeepRetro specifications and LOONGOS description](https://www.keepretro.com/products/miniloong-pocket1-console)
- [KiboTEK specifications, Cortex-A55 and brightness](https://www.kibotek.com/en/kibonews/miniloong-pocket-1-available-at-kibotek/)
- [ROCKNIX report](https://retrohandhelds.gg/rocknix-on-the-miniloong-pocket-1-transformative/)

## Firmware and porting

**Supported setup: Leaf on stock LoongOS.** See the [handheld install guide](hardware-test.md)
or [build a Leaf PAK](leaf.md). Leaf’s toolchain documents an aarch64/glibc 2.38 baseline.

A 64-bit CPU does **not** establish the installed userspace ABI. Before choosing a
toolchain, run `uname -m`, `getconf LONG_BIT`, `ldd --version`, and inspect the
installed SDL2 on the actual device. Record firmware/version and controller GUID.
The generic `packaging/launch.sh` is firmware-neutral; `packaging/leaf/` contains
the Leaf-specific launcher and manifest. Other firmware such as ROCKNIX may need
a different package.

For a port, build against that firmware's sysroot/SDK, including its SDL2.
Pass a CMake toolchain file with `-DCMAKE_TOOLCHAIN_FILE=...`. Do not link against macOS SDL or assume generic aarch64 glibc matches the
handheld. Cross-compilation requires a Linux-targeting toolchain, not just an
architecture flag. Android is deliberately not targeted.

SDL2 provides the display/input abstraction; the app does not require a desktop
server, GPU-specific APIs, audio device, Python, or network access at runtime.
Whether SDL's KMSDRM, Wayland, X11, or another backend is usable depends on the
firmware's SDL build and launcher environment. Rendering falls back to software.

For the Anbernic port, see the [RG35XX 2024 stock firmware guide](rg35xx.md).
