#include "wifi_server.h"

#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif

#if defined(ESP_PLATFORM) && defined(CONFIG_ESP_WIFI_ENABLED) && CONFIG_ESP_WIFI_ENABLED

#include "hal_esp32.h"
#include "wifi_services.h"
#include "usb_mode_proto.h"
#include "eczas_app/nmea.h"

#include "esp_err.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include <stdio.h>
#include <string.h>

static const char *TAG = "eczas_wifi";

#ifndef CONFIG_ECZAS_WIFI_TX_POWER_DBM
#define CONFIG_ECZAS_WIFI_TX_POWER_DBM 11
#endif

#ifndef CONFIG_ECZAS_WIFI_SSID
#define CONFIG_ECZAS_WIFI_SSID ""
#endif

#ifndef CONFIG_ECZAS_WIFI_PASS
#define CONFIG_ECZAS_WIFI_PASS ""
#endif

#ifndef CONFIG_ECZAS_WIFI_AP_SSID
#define CONFIG_ECZAS_WIFI_AP_SSID ""
#endif

#ifndef CONFIG_ECZAS_HOSTNAME
#define CONFIG_ECZAS_HOSTNAME ""
#endif

/* Board defaults: ATS-Mini V4 advertises "eczas-ats-mini-serwer" both as DHCP
 * hostname and SoftAP SSID; the XIAO keeps its historic "eCzas-225kHz" AP. */
#ifdef BOARD_ATS_MINI_V4
#include "ats_mini_ui.h"
#define ECZAS_BOARD_HOSTNAME NET_PROTO_HOSTNAME_ATS_MINI
#define ECZAS_BOARD_AP_SSID  NET_PROTO_HOSTNAME_ATS_MINI
#else
#define ECZAS_BOARD_HOSTNAME NET_PROTO_HOSTNAME_XIAO
#define ECZAS_BOARD_AP_SSID  NET_PROTO_AP_SSID_XIAO
#endif

#define ECZAS_WIFI_AP_SSID ((sizeof(CONFIG_ECZAS_WIFI_AP_SSID) > 1u) ? CONFIG_ECZAS_WIFI_AP_SSID \
                                                                     : ECZAS_BOARD_AP_SSID)

#define NVS_NAMESPACE       "eczas_wifi"
#define WIFI_STA_MAX_RETRY  5

enum {
    WIFI_ST_OFF = 0,
    WIFI_ST_AP = 1,
    WIFI_ST_CONNECTING = 2,
    WIFI_ST_CONNECTED = 3
};

static SemaphoreHandle_t s_lock;
static pcm_ringbuf_t s_audio_rb;
static wifi_time_update_t s_time;

static int s_inited;
static int s_netif_stack_ready;
static int s_running;
static int s_state = WIFI_ST_OFF;
static int s_rssi;
static int s_sta_retries;
static char s_ssid[NET_WIFI_SSID_MAX + 1u];
static char s_pass[NET_WIFI_PASS_MAX + 1u];
static char s_active_ssid[NET_WIFI_SSID_MAX + 1u];
static char s_ip[40] = "0.0.0.0";

static esp_netif_t *s_netif;
static esp_event_handler_instance_t s_wifi_ev_inst;
static esp_event_handler_instance_t s_ip_ev_inst;

static int clamp_tx_dbm(void)
{
    int dbm = CONFIG_ECZAS_WIFI_TX_POWER_DBM;

    if (dbm < 2)
        dbm = 2;
    if (dbm > 20)
        dbm = 20;
    return dbm;
}

static const char *state_name(int st)
{
    switch (st) {
    case WIFI_ST_AP:
        return "ap";
    case WIFI_ST_CONNECTING:
        return "connecting";
    case WIFI_ST_CONNECTED:
        return "connected";
    default:
        return "off";
    }
}

static void safe_copy_str(char *dst, size_t cap, const char *src)
{
    size_t i = 0u;

    if (!dst || cap == 0u)
        return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    while (i + 1u < cap && src[i] != '\0') {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

const char *wifi_server_hostname(void)
{
    static const char cfg[] = CONFIG_ECZAS_HOSTNAME;

    return net_proto_hostname_valid(cfg) ? cfg : ECZAS_BOARD_HOSTNAME;
}

/* DHCP option 12 must carry the name before the DHCP client starts, so this
 * runs right after the netif is created and before esp_wifi_start(). */
static void apply_netif_hostname(esp_netif_t *netif, const char *which)
{
    const char *host = wifi_server_hostname();
    esp_err_t err = esp_netif_set_hostname(netif, host);

    if (err != ESP_OK)
        ESP_LOGW(TAG, "esp_netif_set_hostname(%s, %s) failed (%d)", which, host, (int)err);
    else
        ESP_LOGI(TAG, "%s hostname: %s", which, host);
}

static void format_utc_iso(int64_t unix_sec, char *dst, size_t cap)
{
    int y = 0;
    int mo = 0;
    int d = 0;
    int h = 0;
    int mi = 0;
    int s = 0;

    if (unix_sec <= 0) {
        snprintf(dst, cap, "-");
        return;
    }
    eczas_civil_from_unix(unix_sec, &y, &mo, &d, &h, &mi, &s);
    snprintf(dst, cap, "%04d-%02d-%02dT%02d:%02d:%02dZ", y, mo, d, h, mi, s);
}

void wifi_server_get_ntp_clock(net_ntp_clock_t *clk)
{
    wifi_time_update_t snap;
    int64_t now_local;
    int64_t delta_us;
    int64_t cur_posix_us;

    memset(clk, 0, sizeof *clk);
    if (s_lock && xSemaphoreTake(s_lock, pdMS_TO_TICKS(50)) == pdTRUE) {
        snap = s_time;
        xSemaphoreGive(s_lock);
    } else {
        memset(&snap, 0, sizeof snap);
    }

    clk->has_fix = snap.has_fix ? 1 : 0;
    clk->leap_ind = snap.leap_ind;
    clk->ref_unix_sec = snap.ref_unix_sec;

    if (snap.posix_us <= 0)
        return;

    now_local = eczas_hal_read_us();
    delta_us = now_local - snap.local_us_at_update;
    if (delta_us < 0 || delta_us > 10000000LL)
        delta_us = 0;
    cur_posix_us = snap.posix_us + delta_us;
    clk->unix_sec = cur_posix_us / 1000000LL;
    clk->unix_usec = (uint32_t)(cur_posix_us % 1000000LL);
    if (clk->ref_unix_sec > 0 && clk->unix_sec > clk->ref_unix_sec) {
        int64_t age = clk->unix_sec - clk->ref_unix_sec;
        clk->holdover_age_s = (age > 0xFFFFFFFFLL) ? 0xFFFFFFFFu : (uint32_t)age;
    } else {
        clk->holdover_age_s = 0u;
    }
}

static void refresh_sta_rssi(void)
{
    wifi_ap_record_t ap;

    if (__atomic_load_n(&s_state, __ATOMIC_ACQUIRE) != WIFI_ST_CONNECTED)
        return;
    memset(&ap, 0, sizeof ap);
    if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK)
        __atomic_store_n(&s_rssi, (int)ap.rssi, __ATOMIC_RELEASE);
}

static void load_nvs_credentials(void)
{
    nvs_handle_t h;
    size_t len;

    safe_copy_str(s_ssid, sizeof s_ssid, CONFIG_ECZAS_WIFI_SSID);
    safe_copy_str(s_pass, sizeof s_pass, CONFIG_ECZAS_WIFI_PASS);

    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) != ESP_OK)
        return;

    len = sizeof s_ssid;
    if (nvs_get_str(h, "ssid", s_ssid, &len) != ESP_OK)
        safe_copy_str(s_ssid, sizeof s_ssid, CONFIG_ECZAS_WIFI_SSID);

    len = sizeof s_pass;
    if (nvs_get_str(h, "pass", s_pass, &len) != ESP_OK)
        safe_copy_str(s_pass, sizeof s_pass, CONFIG_ECZAS_WIFI_PASS);

    nvs_close(h);
}

static int save_nvs_credentials(const char *ssid, const char *pass)
{
    nvs_handle_t h;
    esp_err_t err;

    err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h);
    if (err != ESP_OK)
        return -1;

    err = nvs_set_str(h, "ssid", ssid);
    if (err == ESP_OK)
        err = nvs_set_str(h, "pass", pass);
    if (err == ESP_OK)
        err = nvs_commit(h);
    nvs_close(h);
    return (err == ESP_OK) ? 0 : -1;
}

void wifi_server_emit_status(void)
{
    char line[200];
    char ip_copy[40];
    char ssid_copy[NET_WIFI_SSID_MAX + 1u];
    int st;
    int rssi;
    int ntp_on;

    refresh_sta_rssi();
    st = __atomic_load_n(&s_state, __ATOMIC_ACQUIRE);
    rssi = __atomic_load_n(&s_rssi, __ATOMIC_ACQUIRE);
    ntp_on = wifi_services_ntp_active();

    if (s_lock && xSemaphoreTake(s_lock, pdMS_TO_TICKS(50)) == pdTRUE) {
        safe_copy_str(ip_copy, sizeof ip_copy, s_ip);
        safe_copy_str(ssid_copy, sizeof ssid_copy, s_active_ssid);
        xSemaphoreGive(s_lock);
    } else {
        safe_copy_str(ip_copy, sizeof ip_copy, "0.0.0.0");
        ssid_copy[0] = '\0';
    }

    snprintf(line, sizeof line,
             "NET state=%s ip=%s rssi=%d tx_dbm=%d ntp=%d host=%s ssid=%s\n",
             state_name(st),
             ip_copy[0] ? ip_copy : "0.0.0.0",
             rssi,
             clamp_tx_dbm(),
             ntp_on,
             wifi_server_hostname(),
             ssid_copy[0] ? ssid_copy : "-");
    (void)eczas_hal_diag_write_line(line);
}

void wifi_server_get_status_snapshot(net_status_snapshot_t *snap)
{
    net_ntp_clock_t clk;
    wifi_time_update_t tu;

    refresh_sta_rssi();
    wifi_server_get_ntp_clock(&clk);

    memset(snap, 0, sizeof *snap);
    memset(&tu, 0, sizeof tu);

    if (s_lock && xSemaphoreTake(s_lock, pdMS_TO_TICKS(50)) == pdTRUE) {
        tu = s_time;
        safe_copy_str(snap->ip, sizeof snap->ip, s_ip);
        safe_copy_str(snap->ssid, sizeof snap->ssid, s_active_ssid);
        xSemaphoreGive(s_lock);
    }

    format_utc_iso(clk.unix_sec, snap->time_utc, sizeof snap->time_utc);
    snap->fix = tu.has_fix ? 1 : 0;
    snap->dcd = tu.dcd ? 1 : 0;
    snap->frm = tu.frm_recent ? 1 : 0;
    snap->cnr_db = tu.cnr_db;
    snap->phase_rms_deg = tu.phase_rms_deg;
    snap->f_if_hz = tu.f_if_hz;
    snap->rx_mode_radio = tu.rx_mode_radio ? 1 : 0;
    snap->audio_pin = tu.audio_pin ? 1 : 0;
    snap->audio_usb = tu.audio_usb ? 1 : 0;
    snap->dnr = tu.dnr ? 1 : 0;
    snprintf(snap->usb_mode, sizeof snap->usb_mode, "%s", usb_mode_token((eczas_usb_mode_t)tu.usb_mode));
    snap->ntp_stratum = net_proto_ntp_is_synced(&clk) ? 1 : 16;
    snap->wifi_rssi = __atomic_load_n(&s_rssi, __ATOMIC_ACQUIRE);
    safe_copy_str(snap->wifi_state, sizeof snap->wifi_state,
                  state_name(__atomic_load_n(&s_state, __ATOMIC_ACQUIRE)));
    snap->wifi_tx_dbm = clamp_tx_dbm();
    safe_copy_str(snap->hostname, sizeof snap->hostname, wifi_server_hostname());
#ifdef BOARD_ATS_MINI_V4
    snap->auto_sync = 1;
    snap->sync_window_min = (int)ATS_SYNC_WIN_START_MIN;
    snap->sync_window_dur_s = (int)ATS_SYNC_WIN_DUR_S;
#endif
}

pcm_ringbuf_t *wifi_server_audio_ringbuf(void)
{
    return &s_audio_rb;
}

int wifi_server_running_flag(void)
{
    return __atomic_load_n(&s_running, __ATOMIC_ACQUIRE) ? 1 : 0;
}

static void wifi_event_handler(void *arg, esp_event_base_t base,
                               int32_t id, void *data)
{
    (void)arg;
    if (!__atomic_load_n(&s_running, __ATOMIC_ACQUIRE))
        return;

    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        __atomic_store_n(&s_state, WIFI_ST_CONNECTING, __ATOMIC_RELEASE);
        __atomic_store_n(&s_rssi, 0, __ATOMIC_RELEASE);
        if (s_lock && xSemaphoreTake(s_lock, pdMS_TO_TICKS(50)) == pdTRUE) {
            safe_copy_str(s_ip, sizeof s_ip, "0.0.0.0");
            xSemaphoreGive(s_lock);
        }
        if (s_sta_retries < WIFI_STA_MAX_RETRY) {
            s_sta_retries++;
            (void)esp_wifi_connect();
        }
        wifi_server_emit_status();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *ev = (const ip_event_got_ip_t *)data;
        char ipbuf[40];

        s_sta_retries = 0;
        snprintf(ipbuf, sizeof ipbuf, IPSTR, IP2STR(&ev->ip_info.ip));
        if (s_lock && xSemaphoreTake(s_lock, pdMS_TO_TICKS(50)) == pdTRUE) {
            safe_copy_str(s_ip, sizeof s_ip, ipbuf);
            xSemaphoreGive(s_lock);
        }
        __atomic_store_n(&s_state, WIFI_ST_CONNECTED, __ATOMIC_RELEASE);
        refresh_sta_rssi();
        wifi_server_emit_status();
    }
}

int wifi_server_init(void)
{
    esp_err_t err;

    if (s_inited)
        return 0;

    err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        (void)nvs_flash_erase();
        err = nvs_flash_init();
    }
    if (err != ESP_OK)
        ESP_LOGW(TAG, "nvs_flash_init failed (%d)", (int)err);

    s_lock = xSemaphoreCreateMutex();
    pcm_ringbuf_init(&s_audio_rb);
    memset(&s_time, 0, sizeof s_time);
    load_nvs_credentials();
    s_inited = 1;

#if defined(CONFIG_ECZAS_WIFI_DEFAULT_ON) && CONFIG_ECZAS_WIFI_DEFAULT_ON
    (void)wifi_server_start();
#endif
    return 0;
}

int wifi_server_start(void)
{
    wifi_init_config_t icfg = WIFI_INIT_CONFIG_DEFAULT();
    wifi_config_t wcfg;
    char ssid_local[NET_WIFI_SSID_MAX + 1u];
    char pass_local[NET_WIFI_PASS_MAX + 1u];
    int use_sta;
    esp_err_t err;

    if (!s_inited)
        (void)wifi_server_init();
    if (__atomic_load_n(&s_running, __ATOMIC_ACQUIRE))
        return 0;

    if (!s_netif_stack_ready) {
        err = esp_netif_init();
        if (err != ESP_OK && err != ESP_ERR_INVALID_STATE)
            return -1;
        err = esp_event_loop_create_default();
        if (err != ESP_OK && err != ESP_ERR_INVALID_STATE)
            return -1;
        s_netif_stack_ready = 1;
    }

    if (s_lock && xSemaphoreTake(s_lock, pdMS_TO_TICKS(50)) == pdTRUE) {
        safe_copy_str(ssid_local, sizeof ssid_local, s_ssid);
        safe_copy_str(pass_local, sizeof pass_local, s_pass);
        xSemaphoreGive(s_lock);
    } else {
        ssid_local[0] = '\0';
        pass_local[0] = '\0';
    }

    use_sta = (ssid_local[0] != '\0');
    s_netif = use_sta ? esp_netif_create_default_wifi_sta()
                      : esp_netif_create_default_wifi_ap();
    if (!s_netif)
        return -1;
    apply_netif_hostname(s_netif, use_sta ? "STA" : "AP");

    err = esp_wifi_init(&icfg);
    if (err != ESP_OK) {
        esp_netif_destroy_default_wifi(s_netif);
        s_netif = NULL;
        return -1;
    }

    (void)esp_wifi_set_storage(WIFI_STORAGE_RAM);
    __atomic_store_n(&s_running, 1, __ATOMIC_RELEASE);
    s_sta_retries = 0;

    (void)esp_event_handler_instance_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event_handler, NULL, &s_wifi_ev_inst);
    (void)esp_event_handler_instance_register(
        IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event_handler, NULL, &s_ip_ev_inst);

    memset(&wcfg, 0, sizeof wcfg);
    if (use_sta) {
        size_t slen = strlen(ssid_local);
        size_t plen = strlen(pass_local);

        if (slen > sizeof wcfg.sta.ssid)
            slen = sizeof wcfg.sta.ssid;
        if (plen > sizeof wcfg.sta.password)
            plen = sizeof wcfg.sta.password;
        memcpy(wcfg.sta.ssid, ssid_local, slen);
        memcpy(wcfg.sta.password, pass_local, plen);
        wcfg.sta.threshold.authmode = (plen == 0u) ? WIFI_AUTH_OPEN
                                                   : WIFI_AUTH_WPA_WPA2_PSK;
        err = esp_wifi_set_mode(WIFI_MODE_STA);
        if (err == ESP_OK)
            err = esp_wifi_set_config(WIFI_IF_STA, &wcfg);
    } else {
        const char *ap_ssid = ECZAS_WIFI_AP_SSID;
        size_t slen = strlen(ap_ssid);

        if (slen > sizeof wcfg.ap.ssid)
            slen = sizeof wcfg.ap.ssid;
        memcpy(wcfg.ap.ssid, ap_ssid, slen);
        wcfg.ap.ssid_len = (uint8_t)slen;
        wcfg.ap.channel = 6;
        wcfg.ap.max_connection = 3;
        wcfg.ap.authmode = WIFI_AUTH_OPEN;
        safe_copy_str(ssid_local, sizeof ssid_local, ap_ssid);
        err = esp_wifi_set_mode(WIFI_MODE_AP);
        if (err == ESP_OK)
            err = esp_wifi_set_config(WIFI_IF_AP, &wcfg);
    }

    if (err == ESP_OK)
        err = esp_wifi_start();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_wifi_start failed (%d)", (int)err);
        wifi_server_stop();
        return -1;
    }

    /* Immediately cap TX power (default 11 dBm = 44 quarter-dBm) to limit EMI. */
    (void)esp_wifi_set_max_tx_power((int8_t)(clamp_tx_dbm() * 4));
    (void)esp_wifi_set_ps(WIFI_PS_NONE);

    if (s_lock && xSemaphoreTake(s_lock, pdMS_TO_TICKS(50)) == pdTRUE) {
        safe_copy_str(s_active_ssid, sizeof s_active_ssid, ssid_local);
        if (!use_sta) {
            esp_netif_ip_info_t info;
            memset(&info, 0, sizeof info);
            if (esp_netif_get_ip_info(s_netif, &info) == ESP_OK)
                snprintf(s_ip, sizeof s_ip, IPSTR, IP2STR(&info.ip));
            else
                safe_copy_str(s_ip, sizeof s_ip, "192.168.4.1");
        } else {
            safe_copy_str(s_ip, sizeof s_ip, "0.0.0.0");
        }
        xSemaphoreGive(s_lock);
    }

    __atomic_store_n(&s_rssi, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&s_state, use_sta ? WIFI_ST_CONNECTING : WIFI_ST_AP,
                     __ATOMIC_RELEASE);

    wifi_services_start();

    if (use_sta)
        (void)esp_wifi_connect();

    ESP_LOGI(TAG, "Wi-Fi started (%s, tx=%d dBm)", state_name(s_state), clamp_tx_dbm());
    return 0;
}

void wifi_server_stop(void)
{
    if (!__atomic_exchange_n(&s_running, 0, __ATOMIC_ACQ_REL))
        return;

    wifi_services_stop();

    if (s_wifi_ev_inst) {
        (void)esp_event_handler_instance_unregister(
            WIFI_EVENT, ESP_EVENT_ANY_ID, s_wifi_ev_inst);
        s_wifi_ev_inst = NULL;
    }
    if (s_ip_ev_inst) {
        (void)esp_event_handler_instance_unregister(
            IP_EVENT, IP_EVENT_STA_GOT_IP, s_ip_ev_inst);
        s_ip_ev_inst = NULL;
    }

    (void)esp_wifi_stop();
    (void)esp_wifi_deinit();

    if (s_netif) {
        esp_netif_destroy_default_wifi(s_netif);
        s_netif = NULL;
    }

    if (s_lock && xSemaphoreTake(s_lock, pdMS_TO_TICKS(50)) == pdTRUE) {
        safe_copy_str(s_ip, sizeof s_ip, "0.0.0.0");
        s_active_ssid[0] = '\0';
        xSemaphoreGive(s_lock);
    }
    __atomic_store_n(&s_rssi, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&s_state, WIFI_ST_OFF, __ATOMIC_RELEASE);
    ESP_LOGI(TAG, "Wi-Fi stopped (RF silent)");
}

int wifi_server_set_credentials(const char *ssid, const char *pass)
{
    if (!ssid || ssid[0] == '\0')
        return -1;
    if (!s_inited)
        (void)wifi_server_init();

    if (s_lock && xSemaphoreTake(s_lock, pdMS_TO_TICKS(50)) == pdTRUE) {
        safe_copy_str(s_ssid, sizeof s_ssid, ssid);
        safe_copy_str(s_pass, sizeof s_pass, pass ? pass : "");
        xSemaphoreGive(s_lock);
    }
    (void)save_nvs_credentials(ssid, pass ? pass : "");

    if (wifi_server_is_on())
        wifi_server_stop();
    return wifi_server_start();
}

int wifi_server_is_on(void)
{
    return __atomic_load_n(&s_running, __ATOMIC_ACQUIRE) ? 1 : 0;
}

void wifi_server_push_audio_pcm(int16_t pcm)
{
    if (!__atomic_load_n(&s_running, __ATOMIC_ACQUIRE))
        return;
    (void)pcm_ringbuf_push(&s_audio_rb, pcm);
}

void wifi_server_update_time(const wifi_time_update_t *upd)
{
    if (!upd || !s_lock)
        return;
    if (xSemaphoreTake(s_lock, 0) == pdTRUE) {
        s_time = *upd;
        xSemaphoreGive(s_lock);
    }
}

void wifi_server_get_ui_info(wifi_ui_info_t *out)
{
    if (!out)
        return;
    memset(out, 0, sizeof *out);
    out->state = __atomic_load_n(&s_state, __ATOMIC_ACQUIRE);
    out->ntp_active = wifi_services_ntp_active();
    out->ntp_requests = wifi_services_ntp_requests();
    if (s_lock && xSemaphoreTake(s_lock, pdMS_TO_TICKS(20)) == pdTRUE) {
        safe_copy_str(out->ip, sizeof out->ip, s_ip);
        safe_copy_str(out->ssid, sizeof out->ssid, s_active_ssid);
        xSemaphoreGive(s_lock);
    }
}

#else /* Host or CONFIG_ESP_WIFI_ENABLED=n */

int wifi_server_init(void) { return 0; }
const char *wifi_server_hostname(void) { return NET_PROTO_HOSTNAME_XIAO; }
int wifi_server_start(void) { return -1; }
void wifi_server_stop(void) {}
int wifi_server_set_credentials(const char *ssid, const char *pass)
{
    (void)ssid;
    (void)pass;
    return -1;
}
int wifi_server_is_on(void) { return 0; }
void wifi_server_push_audio_pcm(int16_t pcm) { (void)pcm; }
void wifi_server_update_time(const wifi_time_update_t *upd) { (void)upd; }
void wifi_server_emit_status(void) {}
void wifi_server_get_ui_info(wifi_ui_info_t *out)
{
    if (out)
        memset(out, 0, sizeof *out);
}

#endif
