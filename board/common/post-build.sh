#!/bin/sh
set -eu

BOARD="$2"
COMMON="$(dirname "$0")"
EXT="$(realpath "${COMMON}/../..")"
KEYS="${EXT}/keys"
VERSION="${GATEKEEPER_VERSION:-$(git -C "${EXT}" describe --always --dirty 2>/dev/null || echo dev)}"

if [ ! -f "${KEYS}/dev.key.pem" ]; then
    "${EXT}/scripts/gen-dev-keys.sh" "${KEYS}"
fi

install -D -m 0644 "${KEYS}/dev.cert.pem" "${TARGET_DIR}/etc/rauc/keyring.pem"
install -D -m 0644 "${EXT}/board/${BOARD}/system.conf" "${TARGET_DIR}/etc/rauc/system.conf"
install -D -m 0644 "${EXT}/board/${BOARD}/accessd.conf" "${TARGET_DIR}/etc/gatekeeper/accessd.conf"
mkdir -p "${TARGET_DIR}/uboot" "${TARGET_DIR}/data" "${TARGET_DIR}/boot/overlays"

for dts in "${EXT}"/dts/*-"${BOARD}".dts; do
    [ -e "${dts}" ] || continue
    name="$(basename "${dts}" .dts)"
    "${HOST_DIR}/bin/dtc" -@ -I dts -O dtb -o "${TARGET_DIR}/boot/overlays/${name%-"${BOARD}"}.dtbo" "${dts}"
done

sed -i '/^GATEKEEPER_VERSION=/d' "${TARGET_DIR}/usr/lib/os-release"
echo "GATEKEEPER_VERSION=${VERSION}" >> "${TARGET_DIR}/usr/lib/os-release"
echo "${VERSION}" > "${TARGET_DIR}/etc/gatekeeper/version"

chmod 0755 "${TARGET_DIR}/usr/libexec/gatekeeper/health"
mkdir -p "${TARGET_DIR}/etc/systemd/system/multi-user.target.wants"
for unit in accessd.service gatekeeper-health.service; do
    ln -sf "../${unit}" "${TARGET_DIR}/etc/systemd/system/multi-user.target.wants/${unit}"
done
