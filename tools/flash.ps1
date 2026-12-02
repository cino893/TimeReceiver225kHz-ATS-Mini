<#
.SYNOPSIS
    Wgrywa gotowy obraz firmware e-CzasPL 225 kHz na ATS-Mini V4 (domyślnie) lub Seeed Studio XIAO ESP32-S3.

.DESCRIPTION
    Alternatywa wiersza poleceń dla użytkowników bez przeglądarki Chrome/Edge.
    Jeśli nie podano parametru -Binary, skrypt automatycznie pobiera najnowszy
    scalony plik firmware z GitHub Releases (domyślnie eczas-ats-mini-v4-merged.bin
    dla ATS-Mini V4; użyj -Board xiao dla Seeed Studio XIAO ESP32-S3) i wgrywa go
    pod adres 0x0 za pomocą esptool.

.PARAMETER Board
    Docelowe urządzenie: 'ats-mini' (domyślnie — główna polecana metoda) lub 'xiao' (płytka Rev 2.2 DIY).

.PARAMETER Binary
    Opcjonalna ścieżka do lokalnego pliku .bin.

.PARAMETER Port
    Opcjonalny port COM (np. COM5). Gdy pominięty, esptool wykrywa port automatycznie.

.PARAMETER Baud
    Prędkość transmisji podczas wgrywania (domyślnie 460800).

.EXAMPLE
    .\tools\flash.ps1

.EXAMPLE
    .\tools\flash.ps1 -Board xiao -Port COM5

.EXAMPLE
    .\tools\flash.ps1 -Binary .\eczas-ats-mini-v4-merged.bin -Port COM5
#>

[CmdletBinding()]
param(
    [ValidateSet("ats-mini", "xiao")]
    [string]$Board = "ats-mini",
    [string]$Binary = "",
    [string]$Port = "",
    [int]$Baud = 460800
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

if ($Board -eq "xiao") {
    $BinName = "eczas-xiao-esp32s3-merged.bin"
    $BoardLabel = "Seeed Studio XIAO ESP32-S3 (PCB Rev 2.2)"
    $BootHint = "Przytrzymaj przycisk BOOT (B) na XIAO, wciśnij RESET (R), puść RESET, potem puść BOOT."
} else {
    $BinName = "eczas-ats-mini-v4-merged.bin"
    $BoardLabel = "ATS-Mini V4 (ESP32-S3 + SI4732)"
    $BootHint = "Przytrzymaj wciśnięte pokrętło enkodera (lub przycisk BOOT / GPIO0) przy włączaniu zasilania / podłączaniu USB-C."
}

$ReleaseUrl = "https://github.com/cino893/odbiornik-czasu-polskiego-225khz-ats-mini/releases/latest/download/$BinName"
$WebFlasherUrl = "https://cino893.github.io/odbiornik-czasu-polskiego-225khz-ats-mini/"

function Find-Esptool {
    $direct = Get-Command esptool, esptool.py -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($direct) {
        return ,@($direct.Source)
    }

    $pyCandidates = @()
    foreach ($name in @("python", "python3", "py")) {
        $cmd = Get-Command $name -ErrorAction SilentlyContinue
        if ($cmd) {
            $pyCandidates += $cmd.Source
        }
    }
    $pioPy = Join-Path $HOME ".platformio\penv\Scripts\python.exe"
    if (Test-Path $pioPy) {
        $pyCandidates += $pioPy
    }

    foreach ($py in $pyCandidates) {
        try {
            $null = & $py -m esptool version 2>$null
            if ($LASTEXITCODE -eq 0) {
                return ,@($py, "-m", "esptool")
            }
        } catch {
            # Próbuj kolejnego interpretera
        }
    }

    return $null
}

function Test-MergedBinary {
    param([string]$Path)

    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) {
        throw "Plik firmware nie istnieje: $Path"
    }
    $info = Get-Item -LiteralPath $Path
    if ($info.Length -le 65536) {
        throw "Plik firmware jest za mały ($($info.Length) B, oczekiwano > 65536 B)."
    }

    $fs = [System.IO.File]::OpenRead($info.FullName)
    try {
        $firstByte = $fs.ReadByte()
    } finally {
        $fs.Dispose()
    }
    if ($firstByte -ne 0xE9) {
        $hex = "0x{0:X2}" -f $firstByte
        throw "Nieprawidłowy nagłówek ESP32-S3 pod adresem 0x0 (otrzymano $hex, oczekiwano 0xE9)."
    }
    Write-Host "Zweryfikowano obraz: $($info.FullName) ($($info.Length) bajtów, nagłówek 0xE9 OK)." -ForegroundColor Green
}

Write-Host "=== e-CzasPL 225 kHz — wgrywanie firmware na $BoardLabel ===" -ForegroundColor Cyan

$esptoolCmd = Find-Esptool
if (-not $esptoolCmd) {
    Write-Error @"
Nie znaleziono narzędzia esptool.
Zainstaluj je poleceniem:
    pip install esptool
Lub wgraj firmware 1 kliknięciem w Chrome/Edge:
    $WebFlasherUrl
"@
    exit 1
}

Write-Host "Używam narzędzia: $($esptoolCmd -join ' ')"

$tempFile = ""
try {
    if ([string]::IsNullOrWhiteSpace($Binary)) {
        $tempFile = Join-Path ([System.IO.Path]::GetTempPath()) ("eczas-$Board-" + [System.Guid]::NewGuid().ToString("N") + ".bin")
        Write-Host "Pobieranie najnowszego firmware z GitHub Releases..."
        Write-Host "  URL: $ReleaseUrl"
        Invoke-WebRequest -Uri $ReleaseUrl -OutFile $tempFile -UseBasicParsing
        $Binary = $tempFile
    }

    Test-MergedBinary -Path $Binary

    $exe = $esptoolCmd[0]
    $prefixArgs = @()
    if ($esptoolCmd.Count -gt 1) {
        $prefixArgs = $esptoolCmd[1..($esptoolCmd.Count - 1)]
    }

    $writeSubcmd = "write_flash"
    try {
        $null = & $exe @prefixArgs write-flash --help 2>$null
        if ($LASTEXITCODE -eq 0) {
            $writeSubcmd = "write-flash"
        }
    } catch {
        $writeSubcmd = "write_flash"
    }

    $flashArgs = @($prefixArgs + @("--chip", "esp32s3"))
    if (-not [string]::IsNullOrWhiteSpace($Port)) {
        $flashArgs += @("--port", $Port)
    }
    $flashArgs += @("--baud", "$Baud", $writeSubcmd, "0x0", $Binary)

    Write-Host "Podłącz $BoardLabel kablem USB-C."
    Write-Host "Wgrywanie: $exe $($flashArgs -join ' ')" -ForegroundColor Yellow

    & $exe @flashArgs
    if ($LASTEXITCODE -ne 0) {
        Write-Host ""
        Write-Host "Wgrywanie nie powiodło się. Wskazówki:" -ForegroundColor Red
        Write-Host "  1. Upewnij się, że kabel USB-C obsługuje transmisję danych (nie tylko ładowanie)."
        Write-Host "  2. $BootHint"
        Write-Host "  3. Możesz wskazać port ręcznie, np.: .\tools\flash.ps1 -Board $Board -Port COM5"
        exit $LASTEXITCODE
    }

    Write-Host ""
    Write-Host "Gotowe! Firmware e-CzasPL 225 kHz został wgrany poprawnie." -ForegroundColor Green
    Write-Host "Podgląd zegara i jakości sygnału na żywo (115200 baud): $WebFlasherUrl" -ForegroundColor Cyan
} finally {
    if (-not [string]::IsNullOrWhiteSpace($tempFile) -and (Test-Path -LiteralPath $tempFile)) {
        Remove-Item -LiteralPath $tempFile -Force -ErrorAction SilentlyContinue
    }
}
