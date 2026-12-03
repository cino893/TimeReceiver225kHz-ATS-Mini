#ifndef ECZAS_NET_PROTO_H
#define ECZAS_NET_PROTO_H

#include <stddef.h>
#include <stdint.h>

/* Pure-C networking primitives for the opt-in Core 0 Wi-Fi server:
 *   1. RFC 5905 NTPv4 Stratum-1 server reply builder
 *   2. Streaming 8 kHz 16-bit mono WAV header builder
 *   3. Lock-free SPSC PCM ring buffer (Core 1 DSP -> Core 0 HTTP /radio.wav)
 *   4. JSON-escaped /api/status formatter
 *   5. Case-preserving USB-Serial `WIFI ...` CLI command parser
 *
 * Zero ESP-IDF or FreeRTOS dependencies so the exact same code builds and
 * runs on ESP32-S3 and on Host CTest (GCC/Clang/ASan/UBSan/cppcheck).
 */

#define NET_PROTO_NTP_PACKET_LEN      48u
#define NET_PROTO_NTP_UNIX_OFFSET     2208988800ULL /* 1900-01-01 to 1970-01-01 */
#define NET_PROTO_NTP_BASE_DISP_Q16   328u          /* ~5.0 ms in 16.16 fixed-point s */
#define NET_PROTO_NTP_DRIFT_PPM       20u           /* 20 ppm quartz holdover drift */
#define NET_PROTO_NTP_MAX_HOLDOVER_S  3600u         /* Drop to Stratum 16 after 1 h */

#define NET_PROTO_WAV_HEADER_LEN    44u
#define NET_PROTO_WAV_DATA_SIZE     0x7FFFF000u   /* ~2.14 GB streaming WAV */
#define NET_PROTO_WAV_DEFAULT_RATE  8000u

#define PCM_RINGBUF_CAP             4096u         /* Power of two: 512 ms @ 8 kHz */
#define PCM_RINGBUF_MASK            (PCM_RINGBUF_CAP - 1u)

#define NET_WIFI_SSID_MAX           32u
#define NET_WIFI_PASS_MAX           63u
#define NET_HOSTNAME_MAX            32u

/* Default device names (DHCP option 12 hostname + SoftAP SSID). */
#define NET_PROTO_HOSTNAME_ATS_MINI "eczas-ats-mini-serwer"
#define NET_PROTO_HOSTNAME_XIAO     "eczas-225khz-serwer"
#define NET_PROTO_AP_SSID_XIAO      "eCzas-225kHz"

typedef struct net_ntp_clock {
    int64_t unix_sec;         /* UTC seconds since 1970-01-01 (<=0 if unset) */
    uint32_t unix_usec;       /* 0..999999 */
    int has_fix;              /* 1 = atomic lock (Stratum 1), 0 = unsync (Stratum 16) */
    uint8_t leap_ind;         /* 0=none, 1=+1s, 2=-1s (forced to 3 when !has_fix) */
    int64_t ref_unix_sec;     /* Last valid PCSK-225 frame unix_sec (<=0 uses unix_sec) */
    uint32_t holdover_age_s;  /* Seconds since last verified PCSK-225 fix (0=auto from ref) */
} net_ntp_clock_t;

typedef struct pcm_ringbuf {
    uint32_t head; /* Producer index (written only by Core 1 DSP) */
    uint32_t tail; /* Consumer index (written only by Core 0 HTTP) */
    uint32_t drops;
    int16_t samples[PCM_RINGBUF_CAP];
} pcm_ringbuf_t;

typedef struct net_status_snapshot {
    char time_utc[32];    /* ISO-8601 UTC string or "-" */
    int fix;
    int dcd;
    int frm;
    float cnr_db;
    float phase_rms_deg;
    float f_if_hz;
    int rx_mode_radio;    /* 0 = "time", 1 = "radio" */
    int audio_pin;
    int audio_usb;
    int dnr;
    char usb_mode[16];    /* TinyUSB mode token: "monitor" | "time" | "radio" | "radio_time" */
    int ntp_stratum;      /* 1 when synchronized, 16 when unsynchronized */
    int wifi_rssi;        /* dBm (e.g. -52) or 0 in AP/off */
    char ip[40];          /* IPv4 string e.g. "192.168.1.42" */
    char wifi_state[16];  /* "off", "ap", "connecting", "connected" */
    int wifi_tx_dbm;      /* TX power cap in dBm (default 11) */
    char ssid[NET_WIFI_SSID_MAX + 1u];
    char hostname[NET_HOSTNAME_MAX + 1u]; /* e.g. "eczas-ats-mini-serwer" */
    int auto_sync;        /* 1 = hourly xx:57 time-listen window (ATS-Mini V4) */
    int sync_window_min;  /* minute the listen window opens (57) */
    int sync_window_dur_s;/* max listen window length in seconds (180) */
} net_status_snapshot_t;

typedef enum net_wifi_cmd_kind {
    NET_WIFI_CMD_NONE = 0,
    NET_WIFI_CMD_ON = 1,
    NET_WIFI_CMD_OFF = 2,
    NET_WIFI_CMD_SET = 3,
    NET_WIFI_CMD_STATUS = 4
} net_wifi_cmd_kind_t;

typedef struct net_wifi_cmd {
    net_wifi_cmd_kind_t kind;
    char ssid[NET_WIFI_SSID_MAX + 1u];
    char pass[NET_WIFI_PASS_MAX + 1u];
} net_wifi_cmd_t;

/* Compute effective holdover age (seconds since last verified PCSK-225 fix). */
uint32_t net_proto_ntp_holdover_age(const net_ntp_clock_t *clk);

/* Returns 1 if NTP clock is synchronized (Stratum 1), 0 if unsync / expired holdover. */
int net_proto_ntp_is_synced(const net_ntp_clock_t *clk);

/* Build an RFC 5905 NTPv4 server reply (48 bytes) in big-endian byte order.
 * Returns NET_PROTO_NTP_PACKET_LEN (48) on success, or -1 if malformed. */
int net_proto_build_ntp_reply(const uint8_t *req_pkt, size_t req_len,
                              const net_ntp_clock_t *clk,
                              uint8_t out_pkt[NET_PROTO_NTP_PACKET_LEN]);

/* Build a 44-byte RIFF/WAVE 16-bit mono PCM streaming header (LE). */
void net_proto_build_wav_header(uint8_t out_hdr[NET_PROTO_WAV_HEADER_LEN],
                                uint32_t sample_rate);

/* Lock-free SPSC 16-bit PCM ring buffer operations. */
void pcm_ringbuf_init(pcm_ringbuf_t *rb);
void pcm_ringbuf_reset(pcm_ringbuf_t *rb);
int pcm_ringbuf_push(pcm_ringbuf_t *rb, int16_t sample);
size_t pcm_ringbuf_pop(pcm_ringbuf_t *rb, int16_t *dst, size_t max_n);
size_t pcm_ringbuf_available(const pcm_ringbuf_t *rb);
uint32_t pcm_ringbuf_drops(const pcm_ringbuf_t *rb);

/* Format JSON status response into dst[0..cap-1] with full string escaping.
 * Returns length (excluding NUL) on success, or -1 on error / truncation. */
int net_proto_format_status_json(const net_status_snapshot_t *st,
                                 char *dst, size_t cap);

/* Parse `WIFI ON`, `WIFI OFF`, `WIFI STATUS`, `WIFI SET <ssid> [pass]`.
 * Preserves exact case of SSID and password. */
net_wifi_cmd_kind_t net_proto_parse_wifi_cmd(const char *line,
                                             net_wifi_cmd_t *out);

/* Returns 1 if name is a valid RFC 1123 DHCP hostname label: 1..32 chars of
 * [A-Za-z0-9-], not starting or ending with '-'. */
int net_proto_hostname_valid(const char *name);

#endif
