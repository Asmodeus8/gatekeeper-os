#!/bin/bash
set -euo pipefail

EXT="$(realpath "$(dirname "$0")/../..")"
mkdir -p "${BINARIES_DIR}/rpi-firmware/overlays"
cp "${TARGET_DIR}"/boot/overlays/*.dtbo "${BINARIES_DIR}/rpi-firmware/overlays/"

FILES=()
for i in "${BINARIES_DIR}"/*.dtb "${BINARIES_DIR}"/rpi-firmware/* "${BINARIES_DIR}/u-boot.bin" "${BINARIES_DIR}/boot.scr"; do
	[ -e "${i}" ] || continue
	FILES+=( "${i#"${BINARIES_DIR}"/}" )
done
BOOT_FILES=$(printf '\t\t\t"%s",\n' "${FILES[@]}")
CFG="$(cat "${EXT}/board/rpi4/genimage.cfg.in")"
printf '%s\n' "${CFG/\#BOOT_FILES\#/${BOOT_FILES%,}}" > "${BINARIES_DIR}/genimage.cfg"
