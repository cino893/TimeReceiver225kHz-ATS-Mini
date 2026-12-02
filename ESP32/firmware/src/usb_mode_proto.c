#include "usb_mode_proto.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static const eczas_usb_mode_info_t USB_MODES[USB_MODE_COUNT] = {
    { USB_MODE_MONITOR,    "monitor",    "MONITOR",    "Monitor",       "e-CzasPL 225kHz Monitor",
      "CDC-ACM",           ECZAS_USB_PID_MONITOR,    true,  false, false },
    { USB_MODE_TIME_NMEA,  "time",       "TIME",       "Czas (NMEA)",   "e-CzasPL 225kHz Czas NMEA",
      "CDC-ACM-NMEA",      ECZAS_USB_PID_TIME,       true,  false, true  },
    { USB_MODE_RADIO_UAC,  "radio",      "RADIO",      "Radio (Audio)", "e-CzasPL 225kHz Radio",
      "UAC1",              ECZAS_USB_PID_RADIO,      false, true,  false },
    { USB_MODE_RADIO_TIME, "radio_time", "RADIO_TIME", "Radio+Czas",    "e-CzasPL 225kHz Radio+Czas",
      "UAC1+CDC-IAD",    ECZAS_USB_PID_RADIO_TIME, true,  true,  true  },
};

bool usb_mode_is_valid(int mode)
{
    return mode >= 0 && mode < (int)USB_MODE_COUNT;
}

eczas_usb_mode_t usb_mode_sanitize(int mode)
{
    return usb_mode_is_valid(mode) ? (eczas_usb_mode_t)mode : USB_MODE_DEFAULT;
}

const eczas_usb_mode_info_t *usb_mode_info(eczas_usb_mode_t mode)
{
    return &USB_MODES[usb_mode_sanitize((int)mode)];
}

const char *usb_mode_token(eczas_usb_mode_t mode)
{
    return usb_mode_info(mode)->token;
}

const char *usb_mode_label_pl(eczas_usb_mode_t mode)
{
    return usb_mode_info(mode)->label_pl;
}

uint16_t usb_mode_pid(eczas_usb_mode_t mode)
{
    return usb_mode_info(mode)->pid;
}

eczas_usb_mode_t usb_mode_next(eczas_usb_mode_t mode, int delta)
{
    int m = (int)usb_mode_sanitize((int)mode);
    int n = (int)USB_MODE_COUNT;

    m = ((m + delta) % n + n) % n;
    return (eczas_usb_mode_t)m;
}

eczas_usb_mode_t usb_mode_after_patch(eczas_usb_mode_t current, bool patch_ok)
{
    eczas_usb_mode_t cur = usb_mode_sanitize((int)current);

    if (patch_ok && cur == USB_MODE_MONITOR)
        return USB_MODE_TIME_NMEA;
    return cur;
}

/* Upper-case, collapse whitespace, trim. Returns false when it does not fit. */
static bool normalize(const char *line, char *out, size_t cap)
{
    size_t len = 0u;
    bool in_space = true;

    if (line == NULL || cap == 0u)
        return false;
    for (; *line != '\0'; ++line) {
        unsigned char c = (unsigned char)*line;

        if (c == '\r' || c == '\n')
            break;
        if (isspace(c)) {
            if (!in_space) {
                if (len + 1u >= cap)
                    return false;
                out[len++] = ' ';
                in_space = true;
            }
            continue;
        }
        if (len + 1u >= cap)
            return false;
        out[len++] = (char)toupper(c);
        in_space = false;
    }
    while (len > 0u && out[len - 1u] == ' ')
        len--;
    out[len] = '\0';
    return true;
}

static bool parse_mode_word(const char *w, eczas_usb_mode_t *out)
{
    static const struct {
        const char *word;
        eczas_usb_mode_t mode;
    } words[] = {
        { "MONITOR", USB_MODE_MONITOR },       { "0", USB_MODE_MONITOR },
        { "CLI", USB_MODE_MONITOR },
        { "TIME", USB_MODE_TIME_NMEA },        { "1", USB_MODE_TIME_NMEA },
        { "NMEA", USB_MODE_TIME_NMEA },        { "CZAS", USB_MODE_TIME_NMEA },
        { "TIME_NMEA", USB_MODE_TIME_NMEA },
        { "RADIO", USB_MODE_RADIO_UAC },       { "2", USB_MODE_RADIO_UAC },
        { "AUDIO", USB_MODE_RADIO_UAC },       { "UAC", USB_MODE_RADIO_UAC },
        { "UAC1", USB_MODE_RADIO_UAC },        { "RADIO_UAC", USB_MODE_RADIO_UAC },
        { "RADIO_TIME", USB_MODE_RADIO_TIME }, { "3", USB_MODE_RADIO_TIME },
        { "RADIO+TIME", USB_MODE_RADIO_TIME }, { "RADIOTIME", USB_MODE_RADIO_TIME },
        { "RADIO+CZAS", USB_MODE_RADIO_TIME }, { "COMPOSITE", USB_MODE_RADIO_TIME },
        { "RADIO TIME", USB_MODE_RADIO_TIME },
    };

    for (size_t i = 0u; i < sizeof words / sizeof words[0]; ++i) {
        if (strcmp(w, words[i].word) == 0) {
            *out = words[i].mode;
            return true;
        }
    }
    return false;
}

usb_cmd_kind_t usb_mode_parse_cmd(const char *line, eczas_usb_mode_t *mode_out)
{
    char norm[48];
    eczas_usb_mode_t m = USB_MODE_DEFAULT;

    if (!normalize(line, norm, sizeof norm))
        return USB_CMD_NONE;
    if (strcmp(norm, "BOOTLOADER") == 0 || strcmp(norm, "USB BOOT") == 0 ||
        strcmp(norm, "USB BOOTLOADER") == 0)
        return USB_CMD_BOOTLOADER;
    if (strcmp(norm, "USB STATUS") == 0 || strcmp(norm, "USB MODE") == 0 ||
        strcmp(norm, "USB") == 0)
        return USB_CMD_STATUS;
    if (strncmp(norm, "USB MODE ", 9) != 0)
        return USB_CMD_NONE;
    if (!parse_mode_word(norm + 9, &m))
        return USB_CMD_BAD_MODE;
    if (mode_out != NULL)
        *mode_out = m;
    return USB_CMD_SET_MODE;
}

size_t usb_mode_format_status(char *out, size_t cap, eczas_usb_mode_t mode)
{
    const eczas_usb_mode_info_t *mi = usb_mode_info(mode);
    int n;

    if (out == NULL || cap == 0u)
        return 0u;
    n = snprintf(out, cap, "USB mode=%s pid=0x%04X vid=0x%04X profile=%s cdc=%d uac=%d product=\"%s\"",
                 mi->token, (unsigned)mi->pid, (unsigned)ECZAS_USB_VID, mi->profile,
                 mi->has_cdc ? 1 : 0, mi->has_uac ? 1 : 0, mi->product);
    if (n < 0) {
        out[0] = '\0';
        return 0u;
    }
    return (size_t)n < cap ? (size_t)n : cap - 1u;
}

void usb_line_init(usb_line_tracker_t *t, bool esptool_reset)
{
    if (t == NULL)
        return;
    memset(t, 0, sizeof *t);
    t->esptool_reset = esptool_reset;
    t->baud = 115200u;
}

usb_line_action_t usb_line_on_coding(usb_line_tracker_t *t, uint32_t baud, uint32_t now_ms)
{
    (void)now_ms;
    if (t != NULL)
        t->baud = baud;
    return USB_LINE_ACT_NONE;
}

usb_line_action_t usb_line_on_state(usb_line_tracker_t *t, bool dtr, bool rts, uint32_t now_ms)
{
    usb_line_action_t act = USB_LINE_ACT_NONE;

    if (t == NULL)
        return act;
    if (t->dtr && !dtr && t->baud == USB_LINE_TOUCH_BAUD)
        act = USB_LINE_ACT_BOOTLOADER;
    if (t->esptool_reset && act == USB_LINE_ACT_NONE) {
        if (!dtr && rts) {
            t->armed = true;
            t->arm_ms = now_ms;
        } else if (dtr && !rts && t->armed) {
            if ((uint32_t)(now_ms - t->arm_ms) <= USB_LINE_ESPTOOL_WIN_MS)
                act = USB_LINE_ACT_BOOTLOADER;
            t->armed = false;
        } else if (!dtr && !rts) {
            t->armed = false;
        }
    }
    t->dtr = dtr;
    t->rts = rts;
    return act;
}

static const char *nmea_field(const char *s, const char *end, unsigned idx, size_t *len)
{
    unsigned f = 0u;
    const char *start = s;

    for (const char *p = s; p < end; ++p) {
        if (*p == ',' || *p == '*' || *p == '\r' || *p == '\n') {
            if (f == idx) {
                *len = (size_t)(p - start);
                return start;
            }
            if (*p != ',')
                return NULL;
            f++;
            start = p + 1;
        }
    }
    if (f == idx) {
        *len = (size_t)(end - start);
        return start;
    }
    return NULL;
}

static bool all_digits(const char *s, size_t n)
{
    for (size_t i = 0u; i < n; ++i) {
        if (s[i] < '0' || s[i] > '9')
            return false;
    }
    return true;
}

size_t usb_nmea_zda_from_rmc(const char *rmc, size_t rmc_len, char *out, size_t cap)
{
    const char *end;
    const char *tm;
    const char *st;
    const char *dt;
    size_t tm_n = 0u;
    size_t st_n = 0u;
    size_t dt_n = 0u;
    char body[48];
    uint8_t cs = 0u;
    int n;

    if (rmc == NULL || out == NULL || cap == 0u || rmc_len < 7u)
        return 0u;
    if (strncmp(rmc, "$GPRMC,", 7) != 0)
        return 0u;
    end = rmc + rmc_len;
    tm = nmea_field(rmc + 7, end, 0u, &tm_n);
    st = nmea_field(rmc + 7, end, 1u, &st_n);
    dt = nmea_field(rmc + 7, end, 8u, &dt_n);
    if (tm == NULL || st == NULL || dt == NULL)
        return 0u;
    if (st_n != 1u || st[0] != 'A' || tm_n < 6u || dt_n != 6u)
        return 0u;
    if (!all_digits(tm, 6u) || !all_digits(dt, 6u))
        return 0u;
    n = snprintf(body, sizeof body, "GPZDA,%.6s.00,%.2s,%.2s,20%.2s,00,00", tm, dt, dt + 2, dt + 4);
    if (n < 0 || (size_t)n >= sizeof body)
        return 0u;
    for (const char *p = body; *p != '\0'; ++p)
        cs = (uint8_t)(cs ^ (uint8_t)*p);
    n = snprintf(out, cap, "$%s*%02X\r\n", body, (unsigned)cs);
    if (n < 0 || (size_t)n >= cap) {
        out[0] = '\0';
        return 0u;
    }
    return (size_t)n;
}

void usb_up2_init(usb_up2_t *st)
{
    if (st != NULL)
        st->prev = 0;
}

void usb_up2_process(usb_up2_t *st, int16_t in, int16_t out[2])
{
    int32_t mid = ((int32_t)st->prev + (int32_t)in) / 2;

    out[0] = (int16_t)mid;
    out[1] = in;
    st->prev = in;
}

void usb_notch_init(usb_notch_t *st, float fs_hz, float f0_hz, float q)
{
    const float pi = 3.14159265358979f;
    float w0;
    float alpha;
    float c;
    float a0;

    if (st == NULL)
        return;
    memset(st, 0, sizeof *st);
    if (fs_hz <= 0.0f || f0_hz <= 0.0f || f0_hz >= fs_hz * 0.5f || q <= 0.0f) {
        st->b0 = 1.0f;
        return;
    }
    w0 = 2.0f * pi * f0_hz / fs_hz;
    alpha = sinf(w0) / (2.0f * q);
    c = cosf(w0);
    a0 = 1.0f + alpha;
    st->b0 = 1.0f / a0;
    st->b1 = -2.0f * c / a0;
    st->b2 = 1.0f / a0;
    st->a1 = -2.0f * c / a0;
    st->a2 = (1.0f - alpha) / a0;
}

void usb_notch_reset(usb_notch_t *st)
{
    if (st == NULL)
        return;
    st->x1 = st->x2 = st->y1 = st->y2 = 0.0f;
}

int16_t usb_notch_process(usb_notch_t *st, int16_t in)
{
    float x = (float)in;
    float y = st->b0 * x + st->b1 * st->x1 + st->b2 * st->x2 - st->a1 * st->y1 - st->a2 * st->y2;

    st->x2 = st->x1;
    st->x1 = x;
    st->y2 = st->y1;
    st->y1 = y;
    if (y > 32767.0f)
        return 32767;
    if (y < -32768.0f)
        return -32768;
    return (int16_t)lrintf(y);
}

void usb_pcm_ring_init(usb_pcm_ring_t *r)
{
    if (r != NULL)
        memset(r, 0, sizeof *r);
}

uint32_t usb_pcm_ring_count(const usb_pcm_ring_t *r)
{
    uint32_t h = __atomic_load_n(&r->head, __ATOMIC_ACQUIRE);
    uint32_t t = __atomic_load_n(&r->tail, __ATOMIC_ACQUIRE);

    return h - t;
}

bool usb_pcm_ring_push2(usb_pcm_ring_t *r, const int16_t s[2])
{
    uint32_t h = __atomic_load_n(&r->head, __ATOMIC_RELAXED);
    uint32_t t = __atomic_load_n(&r->tail, __ATOMIC_ACQUIRE);

    if (USB_PCM_RING_LEN - (h - t) < 2u) {
        r->dropped++;
        return false;
    }
    r->buf[h & (USB_PCM_RING_LEN - 1u)] = s[0];
    r->buf[(h + 1u) & (USB_PCM_RING_LEN - 1u)] = s[1];
    __atomic_store_n(&r->head, h + 2u, __ATOMIC_RELEASE);
    return true;
}

uint32_t usb_pcm_ring_pop(usb_pcm_ring_t *r, int16_t *dst, uint32_t max)
{
    uint32_t t = __atomic_load_n(&r->tail, __ATOMIC_RELAXED);
    uint32_t h = __atomic_load_n(&r->head, __ATOMIC_ACQUIRE);
    uint32_t n = h - t;

    if (n > max)
        n = max;
    for (uint32_t i = 0u; i < n; ++i)
        dst[i] = r->buf[(t + i) & (USB_PCM_RING_LEN - 1u)];
    __atomic_store_n(&r->tail, t + n, __ATOMIC_RELEASE);
    return n;
}

void usb_pcm_ring_flush(usb_pcm_ring_t *r)
{
    uint32_t h = __atomic_load_n(&r->head, __ATOMIC_ACQUIRE);

    __atomic_store_n(&r->tail, h, __ATOMIC_RELEASE);
}
