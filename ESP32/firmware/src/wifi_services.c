#include "wifi_services.h"

#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif

#if defined(ESP_PLATFORM) && defined(CONFIG_ESP_WIFI_ENABLED) && CONFIG_ESP_WIFI_ENABLED

#include "wifi_dashboard_html.h"

#include "esp_err.h"
#include "esp_http_server.h"
#include "esp_log.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "lwip/sockets.h"

#include <string.h>
#include <sys/time.h>

static const char *TAG = "eczas_srv";

static httpd_handle_t s_httpd;
static int s_ntp_active;
static int s_wav_active;
static int s_wav_fd = -1;
static uint32_t s_ntp_requests;

static esp_err_t http_root_handler(httpd_req_t *req)
{
    (void)httpd_resp_set_type(req, "text/html; charset=utf-8");
    (void)httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, ECZAS_DASHBOARD_HTML, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t http_status_handler(httpd_req_t *req)
{
    net_status_snapshot_t snap;
    char json[640];
    int n;

    wifi_server_get_status_snapshot(&snap);
    n = net_proto_format_status_json(&snap, json, sizeof json);
    if (n <= 0)
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "JSON error");

    (void)httpd_resp_set_type(req, "application/json");
    (void)httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, json, n);
}

#ifndef BOARD_ATS_MINI_V4
static void wav_stream_task(void *arg)
{
    httpd_req_t *req = (httpd_req_t *)arg;
    pcm_ringbuf_t *rb = wifi_server_audio_ringbuf();
    uint8_t hdr[NET_PROTO_WAV_HEADER_LEN];
    int16_t pcm[256];
    int idle_ticks = 0;
    esp_err_t err;

    net_proto_build_wav_header(hdr, NET_PROTO_WAV_DEFAULT_RATE);
    pcm_ringbuf_reset(rb);

    (void)httpd_resp_set_type(req, "audio/wav");
    (void)httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    err = httpd_resp_send_chunk(req, (const char *)hdr, (ssize_t)sizeof hdr);

    while (err == ESP_OK && wifi_server_running_flag()) {
        size_t got = pcm_ringbuf_pop(rb, pcm, 256u);

        if (got > 0u) {
            idle_ticks = 0;
            err = httpd_resp_send_chunk(req, (const char *)pcm,
                                        (ssize_t)(got * sizeof(int16_t)));
        } else {
            vTaskDelay(pdMS_TO_TICKS(20));
            idle_ticks++;
            if (idle_ticks >= 2) {
                /* Keep browser/phone audio player alive with silence in TIME mode. */
                idle_ticks = 0;
                memset(pcm, 0, 160u * sizeof(int16_t));
                err = httpd_resp_send_chunk(req, (const char *)pcm,
                                            (ssize_t)(160u * sizeof(int16_t)));
            }
        }
    }

    if (err == ESP_OK)
        (void)httpd_resp_send_chunk(req, NULL, 0);

    (void)httpd_req_async_handler_complete(req);
    __atomic_store_n(&s_wav_fd, -1, __ATOMIC_RELEASE);
    __atomic_store_n(&s_wav_active, 0, __ATOMIC_RELEASE);
    vTaskDelete(NULL);
}
#endif

static esp_err_t http_radio_wav_handler(httpd_req_t *req)
{
#ifdef BOARD_ATS_MINI_V4
    /* H5: On ATS-Mini V4, ADC2 (IO11) is paused while Wi-Fi is active; return honest 503. */
    static const char k_unavail[] =
        "Strumień /radio.wav jest niedostępny na ATS-Mini V4 podczas pracy Wi-Fi "
        "(ESP32-S3 dzieli ADC2 z radiem Wi-Fi). Słuchaj radia z głośnika lub przez USB Audio po wyłączeniu Wi-Fi.\n";
    (void)httpd_resp_set_status(req, "503 Service Unavailable");
    (void)httpd_resp_set_type(req, "text/plain; charset=utf-8");
    (void)httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, k_unavail, HTTPD_RESP_USE_STRLEN);
#else
    httpd_req_t *async_req = NULL;

    if (__atomic_exchange_n(&s_wav_active, 1, __ATOMIC_ACQ_REL) != 0)
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Audio stream busy");

    if (httpd_req_async_handler_begin(req, &async_req) != ESP_OK || !async_req) {
        __atomic_store_n(&s_wav_active, 0, __ATOMIC_RELEASE);
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Async begin failed");
    }

    __atomic_store_n(&s_wav_fd, httpd_req_to_sockfd(async_req), __ATOMIC_RELEASE);

    if (xTaskCreatePinnedToCore(wav_stream_task, "wav_srv", 4096,
                                async_req, 4, NULL, 0) != pdPASS) {
        __atomic_store_n(&s_wav_fd, -1, __ATOMIC_RELEASE);
        (void)httpd_req_async_handler_complete(async_req);
        __atomic_store_n(&s_wav_active, 0, __ATOMIC_RELEASE);
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Task create failed");
    }
    return ESP_OK;
#endif
}

static void ntp_server_task(void *arg)
{
    int sock;
    struct sockaddr_in bind_addr;
    struct timeval tv;
    int reuse = 1;

    (void)arg;
    sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock < 0) {
        ESP_LOGE(TAG, "NTP socket create failed");
        __atomic_store_n(&s_ntp_active, 0, __ATOMIC_RELEASE);
        vTaskDelete(NULL);
        return;
    }

    (void)setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof reuse);
    tv.tv_sec = 0;
    tv.tv_usec = 250000;
    (void)setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);

    memset(&bind_addr, 0, sizeof bind_addr);
    bind_addr.sin_family = AF_INET;
    bind_addr.sin_port = htons(123);
    bind_addr.sin_addr.s_addr = htonl(INADDR_ANY);

    if (bind(sock, (struct sockaddr *)&bind_addr, sizeof bind_addr) < 0) {
        ESP_LOGE(TAG, "NTP bind UDP:123 failed");
        close(sock);
        __atomic_store_n(&s_ntp_active, 0, __ATOMIC_RELEASE);
        vTaskDelete(NULL);
        return;
    }

    while (wifi_server_running_flag()) {
        uint8_t req[64];
        uint8_t resp[NET_PROTO_NTP_PACKET_LEN];
        struct sockaddr_in peer;
        socklen_t peer_len = sizeof peer;
        int n = recvfrom(sock, req, sizeof req, 0,
                         (struct sockaddr *)&peer, &peer_len);

        if (n >= (int)NET_PROTO_NTP_PACKET_LEN) {
            net_ntp_clock_t clk;
            int out_len;

            wifi_server_get_ntp_clock(&clk);
            out_len = net_proto_build_ntp_reply(req, (size_t)n, &clk, resp);
            if (out_len == (int)NET_PROTO_NTP_PACKET_LEN) {
                (void)sendto(sock, resp, (size_t)out_len, 0,
                             (struct sockaddr *)&peer, peer_len);
                __atomic_fetch_add(&s_ntp_requests, 1u, __ATOMIC_RELAXED);
            }
        }
    }

    close(sock);
    __atomic_store_n(&s_ntp_active, 0, __ATOMIC_RELEASE);
    vTaskDelete(NULL);
}

void wifi_services_start(void)
{
    static const httpd_uri_t uri_root = {
        .uri = "/", .method = HTTP_GET, .handler = http_root_handler, .user_ctx = NULL
    };
    static const httpd_uri_t uri_status = {
        .uri = "/api/status", .method = HTTP_GET, .handler = http_status_handler, .user_ctx = NULL
    };
    static const httpd_uri_t uri_wav = {
        .uri = "/radio.wav", .method = HTTP_GET, .handler = http_radio_wav_handler, .user_ctx = NULL
    };

    if (!s_httpd) {
        httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
        cfg.core_id = 0;
        cfg.task_priority = 5;
        cfg.stack_size = 6144;
        cfg.max_open_sockets = 4;
        cfg.lru_purge_enable = true;

        if (httpd_start(&s_httpd, &cfg) == ESP_OK) {
            (void)httpd_register_uri_handler(s_httpd, &uri_root);
            (void)httpd_register_uri_handler(s_httpd, &uri_status);
            (void)httpd_register_uri_handler(s_httpd, &uri_wav);
        } else {
            ESP_LOGE(TAG, "httpd_start failed");
            s_httpd = NULL;
        }
    }

    if (__atomic_exchange_n(&s_ntp_active, 1, __ATOMIC_ACQ_REL) == 0) {
        if (xTaskCreatePinnedToCore(ntp_server_task, "ntp_srv", 4096,
                                    NULL, 6, NULL, 0) != pdPASS) {
            __atomic_store_n(&s_ntp_active, 0, __ATOMIC_RELEASE);
            ESP_LOGE(TAG, "NTP task create failed");
        }
    }
}

void wifi_services_stop(void)
{
    int wait_ms;
    int fd = __atomic_load_n(&s_wav_fd, __ATOMIC_ACQUIRE);

    /* M8: Force-unblock any active /radio.wav client socket BEFORE waiting and httpd_stop() */
    if (fd >= 0) {
        if (s_httpd)
            (void)httpd_sess_trigger_close(s_httpd, fd);
        (void)shutdown(fd, SHUT_RDWR);
    }

    for (wait_ms = 0; wait_ms < 1000; wait_ms += 20) {
        if (!__atomic_load_n(&s_wav_active, __ATOMIC_ACQUIRE) &&
            !__atomic_load_n(&s_ntp_active, __ATOMIC_ACQUIRE))
            break;
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    if (s_httpd) {
        (void)httpd_stop(s_httpd);
        s_httpd = NULL;
    }
}

int wifi_services_ntp_active(void)
{
    return __atomic_load_n(&s_ntp_active, __ATOMIC_ACQUIRE) ? 1 : 0;
}

uint32_t wifi_services_ntp_requests(void)
{
    return __atomic_load_n(&s_ntp_requests, __ATOMIC_RELAXED);
}

#else

void wifi_services_start(void) {}
void wifi_services_stop(void) {}
int wifi_services_ntp_active(void) { return 0; }
uint32_t wifi_services_ntp_requests(void) { return 0u; }

#endif
