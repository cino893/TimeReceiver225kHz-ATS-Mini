#include "net_proto.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static void put_be32(uint8_t *dst, uint32_t v)
{
    dst[0] = (uint8_t)((v >> 24) & 0xFFu);
    dst[1] = (uint8_t)((v >> 16) & 0xFFu);
    dst[2] = (uint8_t)((v >> 8) & 0xFFu);
    dst[3] = (uint8_t)(v & 0xFFu);
}

static void put_le16(uint8_t *dst, uint16_t v)
{
    dst[0] = (uint8_t)(v & 0xFFu);
    dst[1] = (uint8_t)((v >> 8) & 0xFFu);
}

static void put_le32(uint8_t *dst, uint32_t v)
{
    dst[0] = (uint8_t)(v & 0xFFu);
    dst[1] = (uint8_t)((v >> 8) & 0xFFu);
    dst[2] = (uint8_t)((v >> 16) & 0xFFu);
    dst[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static void put_ntp_ts(uint8_t *dst, int64_t unix_sec, uint32_t unix_usec)
{
    uint32_t sec_ntp;
    uint32_t frac_ntp;

    if (unix_sec <= 0) {
        memset(dst, 0, 8u);
        return;
    }
    if (unix_usec >= 1000000u)
        unix_usec %= 1000000u;

    sec_ntp = (uint32_t)((uint64_t)unix_sec + NET_PROTO_NTP_UNIX_OFFSET);
    frac_ntp = (uint32_t)(((uint64_t)unix_usec << 32) / 1000000ULL);
    put_be32(dst, sec_ntp);
    put_be32(dst + 4u, frac_ntp);
}

uint32_t net_proto_ntp_holdover_age(const net_ntp_clock_t *clk)
{
    if (!clk)
        return 0u;
    if (clk->holdover_age_s > 0u)
        return clk->holdover_age_s;
    if (clk->ref_unix_sec > 0 && clk->unix_sec > clk->ref_unix_sec) {
        int64_t diff = clk->unix_sec - clk->ref_unix_sec;
        return (diff > 0xFFFFFFFFLL) ? 0xFFFFFFFFu : (uint32_t)diff;
    }
    return 0u;
}

int net_proto_ntp_is_synced(const net_ntp_clock_t *clk)
{
    if (!clk || !clk->has_fix || clk->unix_sec <= 0)
        return 0;
    return (net_proto_ntp_holdover_age(clk) <= NET_PROTO_NTP_MAX_HOLDOVER_S) ? 1 : 0;
}

int net_proto_build_ntp_reply(const uint8_t *req_pkt, size_t req_len,
                              const net_ntp_clock_t *clk,
                              uint8_t out_pkt[NET_PROTO_NTP_PACKET_LEN])
{
    uint8_t req_vn;
    uint8_t req_mode;
    uint8_t li;
    uint8_t stratum;
    uint8_t poll;
    uint32_t root_disp;
    uint32_t age_s;
    int64_t ref_sec;

    if (!req_pkt || !clk || !out_pkt || req_len < NET_PROTO_NTP_PACKET_LEN)
        return -1;

    req_vn = (uint8_t)((req_pkt[0] >> 3) & 0x07u);
    req_mode = (uint8_t)(req_pkt[0] & 0x07u);
    if (req_vn == 0u || req_vn > 4u)
        return -1;
    if (req_mode != 3u && req_mode != 1u)
        return -1;

    memset(out_pkt, 0, NET_PROTO_NTP_PACKET_LEN);
    age_s = net_proto_ntp_holdover_age(clk);

    if (net_proto_ntp_is_synced(clk)) {
        /* H5: Honest RFC 5905 Root Dispersion = 5 ms + 20 ppm * holdover_age_s (16.16 s) */
        uint64_t drift_q16 = ((uint64_t)age_s * (uint64_t)NET_PROTO_NTP_DRIFT_PPM * 65536ULL +
                              500000ULL) / 1000000ULL;
        li = (clk->leap_ind <= 2u) ? clk->leap_ind : 0u;
        stratum = 1u;
        root_disp = NET_PROTO_NTP_BASE_DISP_Q16 + (uint32_t)drift_q16;
        out_pkt[12] = (uint8_t)'E';
        out_pkt[13] = (uint8_t)'C';
        out_pkt[14] = (uint8_t)'Z';
        out_pkt[15] = 0u;
        ref_sec = (clk->ref_unix_sec > 0) ? clk->ref_unix_sec : clk->unix_sec;
        put_ntp_ts(out_pkt + 16u, ref_sec, 0u);
    } else {
        li = 3u; /* Unsynchronized (alarm) */
        stratum = 16u;
        root_disp = 0x00010000u; /* 1.0 s */
        out_pkt[12] = (uint8_t)'I';
        out_pkt[13] = (uint8_t)'N';
        out_pkt[14] = (uint8_t)'I';
        out_pkt[15] = (uint8_t)'T';
    }

    poll = req_pkt[2];
    if (poll == 0u)
        poll = 4u;

    out_pkt[0] = (uint8_t)((li << 6) | (4u << 3) | 4u); /* VN=4, Mode=4 (Server) */
    out_pkt[1] = stratum;
    out_pkt[2] = poll;
    out_pkt[3] = (uint8_t)(int8_t)(-10); /* Precision: 2^-10 s (~0.98 ms) */
    put_be32(out_pkt + 4u, 0u);          /* Root Delay: 0 */
    put_be32(out_pkt + 8u, root_disp);

    /* Originate Timestamp = exact copy of client's Transmit Timestamp. */
    memcpy(out_pkt + 24u, req_pkt + 40u, 8u);

    /* Receive and Transmit Timestamps. */
    if (clk->unix_sec > 0) {
        put_ntp_ts(out_pkt + 32u, clk->unix_sec, clk->unix_usec);
        put_ntp_ts(out_pkt + 40u, clk->unix_sec, clk->unix_usec);
    }
    return (int)NET_PROTO_NTP_PACKET_LEN;
}

void net_proto_build_wav_header(uint8_t out_hdr[NET_PROTO_WAV_HEADER_LEN],
                                uint32_t sample_rate)
{
    uint32_t sr;
    uint32_t byte_rate;
    uint32_t chunk_size;

    if (!out_hdr)
        return;

    sr = (sample_rate > 0u) ? sample_rate : NET_PROTO_WAV_DEFAULT_RATE;
    byte_rate = sr * 2u; /* 1 channel * 16-bit (2 bytes) */
    chunk_size = 36u + NET_PROTO_WAV_DATA_SIZE;

    memcpy(out_hdr + 0u, "RIFF", 4u);
    put_le32(out_hdr + 4u, chunk_size);
    memcpy(out_hdr + 8u, "WAVE", 4u);
    memcpy(out_hdr + 12u, "fmt ", 4u);
    put_le32(out_hdr + 16u, 16u);       /* PCM fmt subchunk size */
    put_le16(out_hdr + 20u, 1u);        /* AudioFormat = 1 (PCM) */
    put_le16(out_hdr + 22u, 1u);        /* NumChannels = 1 (mono) */
    put_le32(out_hdr + 24u, sr);        /* SampleRate */
    put_le32(out_hdr + 28u, byte_rate); /* ByteRate */
    put_le16(out_hdr + 32u, 2u);        /* BlockAlign */
    put_le16(out_hdr + 34u, 16u);       /* BitsPerSample */
    memcpy(out_hdr + 36u, "data", 4u);
    put_le32(out_hdr + 40u, NET_PROTO_WAV_DATA_SIZE);
}

void pcm_ringbuf_init(pcm_ringbuf_t *rb)
{
    if (!rb)
        return;
    memset(rb, 0, sizeof *rb);
}

void pcm_ringbuf_reset(pcm_ringbuf_t *rb)
{
    uint32_t h;

    if (!rb)
        return;
    h = __atomic_load_n(&rb->head, __ATOMIC_ACQUIRE);
    __atomic_store_n(&rb->tail, h, __ATOMIC_RELEASE);
}

int pcm_ringbuf_push(pcm_ringbuf_t *rb, int16_t sample)
{
    uint32_t h;
    uint32_t t;

    if (!rb)
        return 0;
    h = __atomic_load_n(&rb->head, __ATOMIC_RELAXED);
    t = __atomic_load_n(&rb->tail, __ATOMIC_ACQUIRE);
    if ((uint32_t)(h - t) >= PCM_RINGBUF_CAP) {
        __atomic_fetch_add(&rb->drops, 1u, __ATOMIC_RELAXED);
        return 0;
    }
    rb->samples[h & PCM_RINGBUF_MASK] = sample;
    __atomic_store_n(&rb->head, h + 1u, __ATOMIC_RELEASE);
    return 1;
}

size_t pcm_ringbuf_pop(pcm_ringbuf_t *rb, int16_t *dst, size_t max_n)
{
    uint32_t t;
    uint32_t h;
    uint32_t avail;
    uint32_t start;
    uint32_t first;

    if (!rb || !dst || max_n == 0u)
        return 0u;
    t = __atomic_load_n(&rb->tail, __ATOMIC_RELAXED);
    h = __atomic_load_n(&rb->head, __ATOMIC_ACQUIRE);
    avail = (uint32_t)(h - t);
    if (avail == 0u)
        return 0u;
    if ((size_t)avail > max_n)
        avail = (uint32_t)max_n;

    start = t & PCM_RINGBUF_MASK;
    first = PCM_RINGBUF_CAP - start;
    if (first > avail)
        first = avail;

    memcpy(dst, &rb->samples[start], (size_t)first * sizeof(int16_t));
    if (avail > first) {
        memcpy(dst + first, &rb->samples[0],
               (size_t)(avail - first) * sizeof(int16_t));
    }
    __atomic_store_n(&rb->tail, t + avail, __ATOMIC_RELEASE);
    return (size_t)avail;
}

size_t pcm_ringbuf_available(const pcm_ringbuf_t *rb)
{
    uint32_t h;
    uint32_t t;

    if (!rb)
        return 0u;
    h = __atomic_load_n(&rb->head, __ATOMIC_ACQUIRE);
    t = __atomic_load_n(&rb->tail, __ATOMIC_ACQUIRE);
    return (size_t)(uint32_t)(h - t);
}

uint32_t pcm_ringbuf_drops(const pcm_ringbuf_t *rb)
{
    if (!rb)
        return 0u;
    return __atomic_load_n(&rb->drops, __ATOMIC_RELAXED);
}

static size_t json_escape_str(const char *src, char *dst, size_t cap)
{
    size_t o = 0u;
    const char *p = src ? src : "";

    if (!dst || cap == 0u)
        return 0u;

    while (*p != '\0') {
        unsigned char c = (unsigned char)*p++;
        if (c == '"' || c == '\\') {
            if (o + 2u >= cap)
                break;
            dst[o++] = '\\';
            dst[o++] = (char)c;
        } else if (c >= 0x20u && c < 0x7Fu) {
            if (o + 1u >= cap)
                break;
            dst[o++] = (char)c;
        } else {
            /* Strip control characters / non-ASCII bytes cleanly. */
        }
    }
    dst[o] = '\0';
    return o;
}

static double safe_finite(float v)
{
    return isfinite(v) ? (double)v : 0.0;
}

int net_proto_format_status_json(const net_status_snapshot_t *st,
                                 char *dst, size_t cap)
{
    char esc_time[64];
    char esc_ip[80];
    char esc_state[32];
    char esc_ssid[NET_WIFI_SSID_MAX * 2u + 2u];
    char esc_host[NET_HOSTNAME_MAX * 2u + 2u];
    char esc_usb[40];
    char win_min[12];
    const char *time_in;
    const char *ip_in;
    const char *state_in;
    int n;

    if (!st || !dst || cap < 32u)
        return -1;

    time_in = (st->time_utc[0] != '\0') ? st->time_utc : "-";
    ip_in = (st->ip[0] != '\0') ? st->ip : "0.0.0.0";
    state_in = (st->wifi_state[0] != '\0') ? st->wifi_state : "off";

    (void)json_escape_str(time_in, esc_time, sizeof esc_time);
    (void)json_escape_str(ip_in, esc_ip, sizeof esc_ip);
    (void)json_escape_str(state_in, esc_state, sizeof esc_state);
    (void)json_escape_str(st->ssid, esc_ssid, sizeof esc_ssid);
    (void)json_escape_str(st->hostname, esc_host, sizeof esc_host);
    (void)json_escape_str(st->usb_mode[0] != '\0' ? st->usb_mode : "monitor", esc_usb, sizeof esc_usb);
    if (st->auto_sync)
        snprintf(win_min, sizeof win_min, "%d", st->sync_window_min);
    else
        snprintf(win_min, sizeof win_min, "null");

    n = snprintf(
        dst, cap,
        "{\"time_utc\":\"%s\",\"fix\":%s,\"dcd\":%s,\"frm\":%s,"
        "\"cnr_db\":%.1f,\"phase_rms_deg\":%.1f,\"f_if_hz\":%.2f,"
        "\"mode\":\"%s\",\"audio_pin\":%s,\"audio_usb\":%s,\"dnr\":%s,\"usb_mode\":\"%s\","
        "\"ntp_stratum\":%d,\"wifi_rssi\":%d,\"ip\":\"%s\","
        "\"wifi_state\":\"%s\",\"tx_dbm\":%d,\"ssid\":\"%s\","
        "\"hostname\":\"%s\",\"auto_sync\":%s,"
        "\"sync_window_min\":%s,\"sync_window_dur_s\":%d}",
        esc_time,
        st->fix ? "true" : "false",
        st->dcd ? "true" : "false",
        st->frm ? "true" : "false",
        safe_finite(st->cnr_db),
        safe_finite(st->phase_rms_deg),
        safe_finite(st->f_if_hz),
        st->rx_mode_radio ? "radio" : "time",
        st->audio_pin ? "true" : "false",
        st->audio_usb ? "true" : "false",
        st->dnr ? "true" : "false",
        esc_usb,
        st->ntp_stratum,
        st->wifi_rssi,
        esc_ip,
        esc_state,
        st->wifi_tx_dbm,
        esc_ssid,
        esc_host,
        st->auto_sync ? "true" : "false",
        win_min,
        st->auto_sync ? st->sync_window_dur_s : 0);

    if (n < 0 || (size_t)n >= cap) {
        dst[0] = '\0';
        return -1;
    }
    return n;
}

static const char *skip_ws(const char *p)
{
    while (*p == ' ' || *p == '\t')
        p++;
    return p;
}

static int ieq_tok(const char *start, size_t len, const char *upper_ref)
{
    size_t i;

    if (strlen(upper_ref) != len)
        return 0;
    for (i = 0u; i < len; i++) {
        if ((char)toupper((unsigned char)start[i]) != upper_ref[i])
            return 0;
    }
    return 1;
}

static int parse_arg_token(const char **pp, char *dst, size_t max_len, int allow_rest)
{
    const char *p = skip_ws(*pp);
    size_t len = 0u;

    if (*p == '\0' || *p == '\r' || *p == '\n')
        return 0;

    if (*p == '"') {
        p++;
        while (*p != '\0' && *p != '"' && *p != '\r' && *p != '\n') {
            unsigned char c = (unsigned char)*p++;
            if (c < 0x20u || c == 0x7Fu || len >= max_len)
                return -1;
            dst[len++] = (char)c;
        }
        if (*p != '"')
            return -1;
        p++;
        if (*p != '\0' && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n')
            return -1;
    } else if (allow_rest) {
        const char *end = p;
        while (*end != '\0' && *end != '\r' && *end != '\n')
            end++;
        while (end > p && (end[-1] == ' ' || end[-1] == '\t'))
            end--;
        while (p < end) {
            unsigned char c = (unsigned char)*p++;
            if (c < 0x20u || c == 0x7Fu || len >= max_len)
                return -1;
            dst[len++] = (char)c;
        }
    } else {
        while (*p != '\0' && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') {
            unsigned char c = (unsigned char)*p++;
            if (c < 0x20u || c == 0x7Fu || len >= max_len)
                return -1;
            dst[len++] = (char)c;
        }
    }

    dst[len] = '\0';
    *pp = p;
    return (int)len;
}

net_wifi_cmd_kind_t net_proto_parse_wifi_cmd(const char *line,
                                             net_wifi_cmd_t *out)
{
    const char *p;
    const char *t1;
    const char *t2;
    size_t l1 = 0u;
    size_t l2 = 0u;
    net_wifi_cmd_t local;
    net_wifi_cmd_t *dst = out ? out : &local;

    memset(dst, 0, sizeof *dst);
    if (!line)
        return NET_WIFI_CMD_NONE;

    p = skip_ws(line);
    t1 = p;
    while (*p != '\0' && !isspace((unsigned char)*p)) {
        p++;
        l1++;
    }
    if (!ieq_tok(t1, l1, "WIFI"))
        return NET_WIFI_CMD_NONE;

    p = skip_ws(p);
    t2 = p;
    while (*p != '\0' && !isspace((unsigned char)*p)) {
        p++;
        l2++;
    }
    if (l2 == 0u)
        return NET_WIFI_CMD_NONE;

    if (ieq_tok(t2, l2, "ON") || ieq_tok(t2, l2, "OFF") || ieq_tok(t2, l2, "STATUS")) {
        p = skip_ws(p);
        if (*p != '\0' && *p != '\r' && *p != '\n')
            return NET_WIFI_CMD_NONE;
        if (ieq_tok(t2, l2, "ON"))
            dst->kind = NET_WIFI_CMD_ON;
        else if (ieq_tok(t2, l2, "OFF"))
            dst->kind = NET_WIFI_CMD_OFF;
        else
            dst->kind = NET_WIFI_CMD_STATUS;
        return dst->kind;
    }

    if (ieq_tok(t2, l2, "SET")) {
        int ssid_len = parse_arg_token(&p, dst->ssid, NET_WIFI_SSID_MAX, 0);
        int pass_len;

        if (ssid_len <= 0) {
            memset(dst, 0, sizeof *dst);
            return NET_WIFI_CMD_NONE;
        }
        p = skip_ws(p);
        if (*p != '\0' && *p != '\r' && *p != '\n') {
            pass_len = parse_arg_token(&p, dst->pass, NET_WIFI_PASS_MAX, 1);
            if (pass_len < 0) {
                memset(dst, 0, sizeof *dst);
                return NET_WIFI_CMD_NONE;
            }
            p = skip_ws(p);
            if (*p != '\0' && *p != '\r' && *p != '\n') {
                memset(dst, 0, sizeof *dst);
                return NET_WIFI_CMD_NONE;
            }
        }
        dst->kind = NET_WIFI_CMD_SET;
        return dst->kind;
    }

    return NET_WIFI_CMD_NONE;
}

int net_proto_hostname_valid(const char *name)
{
    size_t len;
    size_t i;

    if (!name)
        return 0;
    len = strlen(name);
    if (len == 0u || len > NET_HOSTNAME_MAX || name[0] == '-' || name[len - 1u] == '-')
        return 0;
    for (i = 0u; i < len; i++) {
        unsigned char c = (unsigned char)name[i];
        if (!(isalnum(c) || c == '-') || c >= 0x80u)
            return 0;
    }
    return 1;
}
