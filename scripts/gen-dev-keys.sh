#!/bin/sh
set -eu
DIR="${1:-keys}"
mkdir -p "${DIR}"
openssl req -x509 -newkey ec -pkeyopt ec_paramgen_curve:prime256v1 -nodes \
    -keyout "${DIR}/dev.key.pem" -out "${DIR}/dev.cert.pem" \
    -days 3650 -subj "/O=Gatekeeper OS/CN=Gatekeeper development signing key" 2>/dev/null
echo "development signing key written to ${DIR}"
