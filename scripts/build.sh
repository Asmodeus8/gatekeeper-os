#!/bin/sh
set -eu
BOARD="${1:?usage: scripts/build.sh qemu|rpi4}"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BR="${BUILDROOT:-${ROOT}/buildroot}"
BR_VERSION=2026.11

if [ ! -d "${BR}" ]; then
    git clone -q --depth 1 -b "${BR_VERSION}" https://github.com/buildroot/buildroot "${BR}"
fi
[ -f "${ROOT}/keys/dev.key.pem" ] || "${ROOT}/scripts/gen-dev-keys.sh" "${ROOT}/keys"

make -C "${BR}" O="${ROOT}/output/${BOARD}" BR2_EXTERNAL="${ROOT}" "gatekeeper_${BOARD}_defconfig"
make -C "${ROOT}/output/${BOARD}"
