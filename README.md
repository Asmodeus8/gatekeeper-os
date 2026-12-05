# Gatekeeper OS

[![ci](https://github.com/Asmodeus8/gatekeeper-os/actions/workflows/ci.yml/badge.svg)](https://github.com/Asmodeus8/gatekeeper-os/actions/workflows/ci.yml)

A Buildroot Linux image that turns a Raspberry Pi 4 or Compute Module 4 into a door access controller. It reads access cards from a standard Wiegand reader, checks them against an allowlist, drives the door strike, and watches the door contact. It updates itself over the air from signed bundles, and rolls back on its own if a new version doesn't come up healthy.

Everything below the application is built from source: the kernel with its own Wiegand driver, a device-tree overlay, U-Boot with an A/B boot script, a read-only root filesystem and RAUC for updates. The same tree builds a QEMU image, and CI boots that image and runs the whole system: card swipes, door events, a signed update and a forced rollback.

## What's in the image

| | |
|---|---|
| **Wiegand driver** | `wiegand-rx`, an out-of-tree platform driver bound from the device tree (`gatekeeper,wiegand-reader`). It takes falling-edge interrupts on the D0 and D1 lines, assembles bits until the line has been quiet for the frame timeout, and checks the length and both parity bits. It decodes H10301 26-bit, H10306 34-bit and H10302 37-bit cards. Good frames come out of `/dev/wiegand0` as text lines (`26 44 31008`) with blocking, non-blocking and `poll()` reads. Bad parity, unknown lengths, edges closer than 20 µs (noise) and FIFO overruns are counted in `/sys/class/misc/wiegand0/stats`. |
| **Device tree** | A Pi 4 overlay puts the reader on GPIO5/GPIO6 with pull-ups and sets the frame timeout. It is compiled at build time and loaded by the firmware through `config.txt`. |
| **accessd** | The door daemon, in C on libgpiod 2. A granted card energises the strike relay for 5 s. Five denied swipes within a minute lock the reader out for 30 s, even for valid cards. Opening the door without a grant raises *door forced*, and leaving it open for more than 30 s raises *door held*. Cards live in `/data/access/cards.conf` and are reloaded on `SIGHUP`, and every event goes to the journal and to `/data/access/events.csv`. It runs under a systemd watchdog and restarts if it ever dies or hangs. |
| **A/B updates** | Two root-filesystem slots plus a persistent `/data` partition. RAUC installs signed verity bundles into the inactive slot. The U-Boot script gives each slot 3 boot attempts. After boot, a health check confirms that `/data` is mounted, the reader is present and `accessd` is running, and only then marks the slot good. A slot that never becomes healthy runs out of attempts and the board falls back to the previous one. |
| **System** | systemd, read-only root with `/var` on tmpfs, U-Boot environment on the boot partition, and the hardware watchdog on the Pi. |

![Wiring](docs/wiring.svg)

## Layout

```
src/wiegand-rx      kernel driver + wiegand_decode.h (shared with the host tests)
src/accessd         door daemon: access_core.c (logic) + main.c (GPIO, files, systemd)
dts/                Pi 4 reader overlay, QEMU overlay with a simulated GPIO bank
board/common        U-Boot A/B script, rootfs overlay, systemd units, health check, post-build/post-image
board/rpi4          firmware config, partition layout, RAUC slots, Pi pinout for accessd
board/qemu          the same for the QEMU virt machine, plus a Wiegand reader simulator
configs/            gatekeeper_rpi4_defconfig, gatekeeper_qemu_defconfig
package/            Buildroot packages for the driver and the daemon
test/unit           host unit tests (Unity, ASan + UBSan)
test/qemu           system tests that boot the image in QEMU
```

## Tests

**15 unit tests** (`make -C test/unit test`) for the card decoder and the door logic:

- Decoding: a hand-checked 26-bit vector, the extremes of each field, every single-bit flip of a 26-bit card caught, 34-bit and 37-bit cards, unsupported lengths
- Door logic: allowlist parsing, a broken allowlist keeping the previous one, grant and relock timing, denial, lockout after rapid denials but not slow ones, forced door, held door and close, 32-bit timer wraparound

CI also builds the kernel driver with `W=1` against the runner's kernel, and builds `accessd` against libgpiod 2.

**15 system tests** (`pytest test/qemu`) boot the QEMU image through U-Boot exactly as the Pi boots, from a disk with the same four partitions. In QEMU the reader is a [gpio-sim](https://docs.kernel.org/admin-guide/gpio/gpio-sim.html) bank declared in a device-tree overlay that U-Boot applies at boot. A helper toggles its D0 and D1 lines to send real Wiegand pulse trains, so the actual driver handles real interrupts.

| Test | Checks |
|---|---|
| First boot | U-Boot picks slot A, the health check marks it good, the root filesystem is read-only, `/data` is mounted |
| Driver | binds from the device tree, the frame timeout comes from the DT property |
| Card formats | 26-, 34- and 37-bit frames arrive on `/dev/wiegand0` with the right facility and number |
| Bad frames | a flipped parity bit and a short frame are counted and never delivered |
| Access | an allowed card unlocks for exactly the configured time, an unknown card is denied, a card added at runtime works after `SIGHUP` |
| Lockout | five quick denials lock the reader, a valid card is refused until the lockout ends |
| Door | forced door and held door are logged, closing is logged |
| Watchdog | `accessd` killed with `SIGKILL` comes back on its own |
| Update | a signed bundle downloaded over the network installs to slot B, the board boots B, B is marked good and `/data` is untouched |
| Tampering | a bundle with one modified byte is rejected and the boot order stays the same |
| Rollback | an update whose health check fails is tried 3 times, then the board boots the previous slot and slot A is left with 0 attempts |

## Build

On Linux with the usual Buildroot host packages:

```sh
scripts/build.sh rpi4     # output/rpi4/images/sdcard.img and gatekeeper-rpi4.raucb
scripts/build.sh qemu     # output/qemu/images/disk.img, u-boot.bin, gatekeeper-qemu.raucb
python3 -m pytest -v test/qemu
```

The build fetches Buildroot 2026.11, generates a development signing key in `keys/` if there isn't one, and signs the update bundle with it. For production, replace `keys/dev.*.pem` with your own certificate before building, since the image only accepts bundles signed by the key it was built with.

Flash `sdcard.img` to an SD card or CM4 eMMC. Then add cards and update in the field:

```sh
echo '44:31008 Ada Obi' >> /data/access/cards.conf && systemctl kill -s HUP accessd
rauc install gatekeeper-rpi4.raucb && reboot
```

## License

MIT for the daemon, scripts and configuration. GPL-2.0 for the kernel driver.
