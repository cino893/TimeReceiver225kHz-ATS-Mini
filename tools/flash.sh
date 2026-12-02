#!/usr/bin/env bash
# Jednokomendowy skrypt wgrywania firmware e-CzasPL 225 kHz na ATS-Mini V4 (domyślnie)
# lub Seeed Studio XIAO ESP32-S3 (alternatywa dla przeglądarek bez Web Serial).

set -euo pipefail

BOARD="ats-mini"
WEB_FLASHER_URL="https://cino893.github.io/odbiornik-czasu-polskiego-225khz-ats-mini/"
BAUD="460800"
PORT=""
BINARY=""
TMP_BIN=""

cleanup() {
    if [[ -n "${TMP_BIN}" && -f "${TMP_BIN}" ]]; then
        rm -f "${TMP_BIN}"
    fi
}
trap cleanup EXIT

usage() {
    cat <<'EOF'
Użycie: ./tools/flash.sh [opcje]

Wgrywa gotowy pojedynczy obraz firmware e-CzasPL 225 kHz (offset 0x0)
na ATS-Mini V4 (domyślnie — główna polecana metoda) lub Seeed Studio XIAO ESP32-S3.

Opcje:
      --board <typ>       Docelowa płytka: ats-mini (domyślnie) lub xiao
  -b, --binary <ścieżka>  Lokalny plik .bin (domyślnie pobiera najnowsze wydanie z GitHub Releases)
  -p, --port <urządzenie> Port szeregowy (np. /dev/ttyACM0 lub /dev/cu.usbmodem1101; domyślnie auto)
      --baud <prędkość>   Prędkość wgrywania (domyślnie: 460800)
  -h, --help              Wyświetla tę pomoc
EOF
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --board)
            [[ $# -ge 2 ]] || { echo "Błąd: brak argumentu dla $1" >&2; exit 2; }
            BOARD="$2"
            shift 2
            ;;
        -b|--binary)
            [[ $# -ge 2 ]] || { echo "Błąd: brak argumentu dla $1" >&2; exit 2; }
            BINARY="$2"
            shift 2
            ;;
        -p|--port)
            [[ $# -ge 2 ]] || { echo "Błąd: brak argumentu dla $1" >&2; exit 2; }
            PORT="$2"
            shift 2
            ;;
        --baud)
            [[ $# -ge 2 ]] || { echo "Błąd: brak argumentu dla $1" >&2; exit 2; }
            BAUD="$2"
            shift 2
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        *)
            echo "Błąd: nieznana opcja '$1'" >&2
            usage >&2
            exit 2
            ;;
    esac
done

case "${BOARD}" in
    ats-mini)
        BIN_NAME="eczas-ats-mini-v4-merged.bin"
        BOARD_LABEL="ATS-Mini V4 (ESP32-S3 + SI4732)"
        BOOT_HINT="Przytrzymaj wciśnięte pokrętło enkodera (lub przycisk BOOT / GPIO0) przy włączaniu zasilania / podłączaniu USB-C."
        ;;
    xiao)
        BIN_NAME="eczas-xiao-esp32s3-merged.bin"
        BOARD_LABEL="Seeed Studio XIAO ESP32-S3 (PCB Rev 2.2)"
        BOOT_HINT="Przytrzymaj przycisk BOOT (B) na XIAO, wciśnij RESET (R), puść RESET, potem puść BOOT."
        ;;
    *)
        echo "Błąd: nieznana płytka '${BOARD}'. Użyj: --board ats-mini lub --board xiao." >&2
        exit 2
        ;;
esac

RELEASE_URL="https://github.com/cino893/odbiornik-czasu-polskiego-225khz-ats-mini/releases/latest/download/${BIN_NAME}"

find_esptool() {
    if command -v esptool >/dev/null 2>&1; then
        ESPTOOL_CMD=(esptool)
        return 0
    fi
    if command -v esptool.py >/dev/null 2>&1; then
        ESPTOOL_CMD=(esptool.py)
        return 0
    fi
    if command -v python3 >/dev/null 2>&1 && python3 -m esptool version >/dev/null 2>&1; then
        ESPTOOL_CMD=(python3 -m esptool)
        return 0
    fi
    if command -v python >/dev/null 2>&1 && python -m esptool version >/dev/null 2>&1; then
        ESPTOOL_CMD=(python -m esptool)
        return 0
    fi
    if [[ -x "${HOME}/.platformio/penv/bin/python" ]] && "${HOME}/.platformio/penv/bin/python" -m esptool version >/dev/null 2>&1; then
        ESPTOOL_CMD=("${HOME}/.platformio/penv/bin/python" -m esptool)
        return 0
    fi
    return 1
}

validate_bin() {
    local file="$1"
    local size
    local magic

    if [[ ! -f "${file}" ]]; then
        echo "Błąd: plik firmware nie istnieje: ${file}" >&2
        exit 1
    fi

    size=$(wc -c < "${file}" | tr -d '[:space:]')
    if [[ "${size}" -le 65536 ]]; then
        echo "Błąd: plik firmware jest za mały (${size} B, oczekiwano > 65536 B)." >&2
        exit 1
    fi

    magic=$(od -An -tx1 -N1 "${file}" | tr -d '[:space:]')
    if [[ "${magic}" != "e9" ]]; then
        echo "Błąd: nieprawidłowy nagłówek ESP32-S3 pod adresem 0x0 (otrzymano 0x${magic}, oczekiwano 0xe9)." >&2
        exit 1
    fi
    echo "Zweryfikowano obraz: ${file} (${size} bajtów, nagłówek 0xE9 OK)."
}

echo "=== e-CzasPL 225 kHz — wgrywanie firmware na ${BOARD_LABEL} ==="

ESPTOOL_CMD=()
if ! find_esptool; then
    echo "Błąd: nie znaleziono narzędzia esptool." >&2
    echo "Zainstaluj je poleceniem:  pip install --user esptool" >&2
    echo "Lub wgraj 1 kliknięciem w Chrome/Edge:  ${WEB_FLASHER_URL}" >&2
    exit 1
fi
echo "Używam narzędzia: ${ESPTOOL_CMD[*]}"

if [[ -z "${BINARY}" ]]; then
    TMP_BIN=$(mktemp "${TMPDIR:-/tmp}/eczas-${BOARD}-XXXXXX.bin")
    echo "Pobieranie najnowszego firmware z GitHub Releases..."
    echo "  URL: ${RELEASE_URL}"
    if command -v curl >/dev/null 2>&1; then
        curl -fSL --progress-bar "${RELEASE_URL}" -o "${TMP_BIN}"
    elif command -v wget >/dev/null 2>&1; then
        wget -q --show-progress -O "${TMP_BIN}" "${RELEASE_URL}"
    else
        echo "Błąd: zainstaluj curl lub wget, albo przekaż lokalny plik przez --binary." >&2
        exit 1
    fi
    BINARY="${TMP_BIN}"
fi

validate_bin "${BINARY}"

WRITE_SUBCMD="write_flash"
if "${ESPTOOL_CMD[@]}" write-flash --help >/dev/null 2>&1; then
    WRITE_SUBCMD="write-flash"
fi

FLASH_ARGS=(--chip esp32s3)
if [[ -n "${PORT}" ]]; then
    FLASH_ARGS+=(--port "${PORT}")
fi
FLASH_ARGS+=(--baud "${BAUD}" "${WRITE_SUBCMD}" 0x0 "${BINARY}")

echo "Podłącz ${BOARD_LABEL} kablem USB-C."
echo "Wgrywanie: ${ESPTOOL_CMD[*]} ${FLASH_ARGS[*]}"
if ! "${ESPTOOL_CMD[@]}" "${FLASH_ARGS[@]}"; then
    echo "" >&2
    echo "Wgrywanie nie powiodło się. Wskazówki:" >&2
    echo "  1. Sprawdź, czy używasz kabla USB-C z transmisją danych (nie tylko do ładowania)." >&2
    echo "  2. ${BOOT_HINT}" >&2
    echo "  3. W razie potrzeby wskaż port ręcznie: ./tools/flash.sh --board ${BOARD} --port /dev/ttyACM0" >&2
    exit 1
fi

echo ""
echo "Gotowe! Firmware e-CzasPL 225 kHz został wgrany poprawnie."
echo "Podgląd zegara i jakości sygnału na żywo (115200 baud): ${WEB_FLASHER_URL}"
