#ifndef ECZAS_WIFI_SERVER_H
#define ECZAS_WIFI_SERVER_H

#include "net_proto.h"

#include <stdint.h>

/* Opt-in Core 0 Wi-Fi server for Seeed Studio XIAO ESP32-S3:
 *   - OFF by default at boot for maximum 225 kHz long-wave RF silence
 *   - Low TX power (default 11 dBm) when enabled via `WIFI ON` / `WIFI SET`
 *   - Local Polish HTTP dashboard (`/`), JSON API (`/api/status`),
 *     continuous 8 kHz 16-bit mono WAV stream (`/radio.wav`)
 *   - Local RFC 5905 Stratum-1 NTP server (`UDP:123`)
 */

typedef struct wifi_time_update {
    int64_t posix_us;           /* UTC POSIX microseconds (0 if unset) */
    int64_t ref_unix_sec;       /* Last valid e-CzasPL frame unix_sec */
    int64_t local_us_at_update; /* eczas_hal_read_us() at capture */
    int has_fix;
    uint8_t leap_ind;           /* 0=none, 1=+1s, 2=-1s */
    int dcd;
    int frm_recent;
    float cnr_db;
    float phase_rms_deg;
    float f_if_hz;
    int rx_mode_radio;
    int audio_pin;
    int audio_usb;
    int dnr;
    int usb_mode;               /* eczas_usb_mode_t (TinyUSB Plug-and-Play mode) */
} wifi_time_update_t;

/* Initialize NVS and load saved Wi-Fi credentials.
 * Does NOT start the Wi-Fi radio unless CONFIG_ECZAS_WIFI_DEFAULT_ON=y. */
int wifi_server_init(void);

/* Start Wi-Fi (STA if SSID configured, else SoftAP fallback), clamp TX power,
 * and start HTTP (:80) + Stratum-1 NTP (:123) servers pinned to Core 0. */
int wifi_server_start(void);

/* Stop NTP task, HTTP server, and deinitialize Wi-Fi radio completely. */
void wifi_server_stop(void);

/* Save credentials to NVS and start/reconnect Wi-Fi immediately. */
int wifi_server_set_credentials(const char *ssid, const char *pass);

/* Returns 1 if Wi-Fi server is currently enabled, 0 if OFF. */
int wifi_server_is_on(void);

/* Device name used for DHCP option 12 (esp_netif_set_hostname on STA/AP netif),
 * /api/status and the NET status line: CONFIG_ECZAS_HOSTNAME if valid, else
 * "eczas-ats-mini-serwer" (ATS-Mini V4) or "eczas-225khz-serwer" (XIAO). */
const char *wifi_server_hostname(void);

/* Lock-free non-blocking push of one 8 kHz 16-bit PCM sample from Core 1. */
void wifi_server_push_audio_pcm(int16_t pcm);

/* Update shared clock & telemetry snapshot from Core 0 app_task. */
void wifi_server_update_time(const wifi_time_update_t *upd);

/* Emit one `NET state=... ip=... rssi=... tx_dbm=... ntp=... host=... ssid=...` line. */
void wifi_server_emit_status(void);

typedef struct wifi_ui_info {
    int state;            /* 0=off, 1=ap, 2=connecting, 3=connected */
    int ntp_active;
    uint32_t ntp_requests;
    char ip[20];
    char ssid[33];
} wifi_ui_info_t;

/* Thread-safe lightweight snapshot for on-device LCD UI (ATS-Mini V4). */
void wifi_server_get_ui_info(wifi_ui_info_t *out);

#endif
