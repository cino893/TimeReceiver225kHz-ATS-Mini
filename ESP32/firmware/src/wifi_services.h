#ifndef ECZAS_WIFI_SERVICES_H
#define ECZAS_WIFI_SERVICES_H

#include "net_proto.h"

/* Internal Core 0 HTTP (:80) + WAV audio + Stratum-1 NTP (:123) services,
 * owned and started/stopped by wifi_server.c. */

/* Callbacks provided by wifi_server.c to read shared state safely. */
void wifi_server_get_ntp_clock(net_ntp_clock_t *out);
void wifi_server_get_status_snapshot(net_status_snapshot_t *out);
pcm_ringbuf_t *wifi_server_audio_ringbuf(void);
int wifi_server_running_flag(void);

/* Start HTTP (:80) and NTP (:123) servers pinned to Core 0. */
void wifi_services_start(void);

/* Stop WAV stream, NTP task, and HTTP server cleanly. */
void wifi_services_stop(void);

/* Returns 1 if UDP:123 NTP server task is currently active. */
int wifi_services_ntp_active(void);

/* Returns count of NTPv4 replies served since boot. */
uint32_t wifi_services_ntp_requests(void);

#endif
