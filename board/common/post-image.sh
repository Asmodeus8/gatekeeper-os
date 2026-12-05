#!/bin/bash
set -euo pipefail

BOARD="$2"
COMMON="$(dirname "$0")"
EXT="$(realpath "${COMMON}/../..")"
KEYS="${EXT}/keys"
VERSION="$(cat "${TARGET_DIR}/etc/gatekeeper/version")"

"${HOST_DIR}/bin/mkimage" -A arm64 -T script -C none -n gatekeeper -d "${COMMON}/boot.cmd" "${BINARIES_DIR}/boot.scr"

if [ -x "${EXT}/board/${BOARD}/pre-genimage.sh" ]; then
    "${EXT}/board/${BOARD}/pre-genimage.sh"
fi

GENIMAGE_CFG="${EXT}/board/${BOARD}/genimage.cfg"
[ -e "${BINARIES_DIR}/genimage.cfg" ] && GENIMAGE_CFG="${BINARIES_DIR}/genimage.cfg"
GENIMAGE_TMP="${BUILD_DIR}/genimage.tmp"
ROOTPATH_TMP="$(mktemp -d)"
trap 'rm -rf "${ROOTPATH_TMP}"' EXIT
rm -rf "${GENIMAGE_TMP}"
genimage \
    --rootpath "${ROOTPATH_TMP}" \
    --tmppath "${GENIMAGE_TMP}" \
    --inputpath "${BINARIES_DIR}" \
    --outputpath "${BINARIES_DIR}" \
    --config "${GENIMAGE_CFG}"

BUNDLE_DIR="${BUILD_DIR}/rauc-bundle"
rm -rf "${BUNDLE_DIR}"
mkdir -p "${BUNDLE_DIR}"
cp "${BINARIES_DIR}/rootfs.ext4" "${BUNDLE_DIR}/rootfs.ext4"
cat > "${BUNDLE_DIR}/manifest.raucm" <<MANIFEST
[update]
compatible=gatekeeper-${BOARD}
version=${VERSION}

[bundle]
format=verity

[image.rootfs]
filename=rootfs.ext4
MANIFEST
rm -f "${BINARIES_DIR}/gatekeeper-${BOARD}.raucb"
"${HOST_DIR}/bin/rauc" bundle \
    --cert="${KEYS}/dev.cert.pem" \
    --key="${KEYS}/dev.key.pem" \
    "${BUNDLE_DIR}" "${BINARIES_DIR}/gatekeeper-${BOARD}.raucb"
echo "gatekeeper: image and update bundle ${VERSION} in ${BINARIES_DIR}"
