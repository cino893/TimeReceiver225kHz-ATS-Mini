#!/bin/sh
# Download the two pinned e-Czas on-air WAVs into ESP32/.samples (gitignored).
set -eu

ROOT=$(CDPATH='' cd -- "$(dirname "$0")/.." && pwd)
DEST="$ROOT/.samples"
BASE="https://raw.githubusercontent.com/sp5wwp/e-Czas/4f3d0564888c879e0e62872e7712ecbb9eea8502/samples"

mkdir -p "$DEST"

fetch() {
    name=$1
    sum=$2
    size=$3
    path="$DEST/$name"

    if [ -f "$path" ]; then
        got=$(sha256sum "$path" | awk '{print $1}')
        if [ "$got" = "$sum" ]; then
            echo "$name: present ($(wc -c < "$path" | tr -d ' ') bytes)"
            return 0
        fi
        echo "$name: checksum mismatch, downloading again" >&2
        rm -f "$path"
    fi

    tmp="$DEST/$name.part"
    echo "fetch $name"
    curl -fL --retry 3 --retry-delay 2 -o "$tmp" "$BASE/$name"
    got=$(sha256sum "$tmp" | awk '{print $1}')
    nbytes=$(wc -c < "$tmp" | tr -d ' ')
    if [ "$got" != "$sum" ]; then
        echo "ERROR: $name sha256 $got != $sum" >&2
        rm -f "$tmp"
        return 1
    fi
    if [ "$nbytes" != "$size" ]; then
        echo "ERROR: $name size $nbytes != $size" >&2
        rm -f "$tmp"
        return 1
    fi
    mv "$tmp" "$path"
    echo "$name: downloaded ($nbytes bytes)"
}

fetch "224k_1836.wav" \
    "a757b1208348005aec6ce11c9b1bb1b4d9e0af415db0b2b5f2ddcd84e21c2a16" \
    24836140
fetch "224k_2102.wav" \
    "7a7ca51415cf3a0e83008680b6d64ce0bf730eba81390e0608ba3643bb1e18cb" \
    19341868
