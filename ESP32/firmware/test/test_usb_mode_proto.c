#include "usb_mode_proto.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static int fail(const char *msg)
{
    fprintf(stderr, "FAIL: %s\n", msg);
    return 1;
}

static int test_mode_table_and_sanitize(void)
{
    uint16_t pids[USB_MODE_COUNT];

    if (USB_MODE_DEFAULT != USB_MODE_MONITOR)
        return fail("fresh-flash default must be Monitor");
    if (usb_mode_sanitize(-1) != USB_MODE_MONITOR || usb_mode_sanitize(4) != USB_MODE_MONITOR ||
        usb_mode_sanitize(255) != USB_MODE_MONITOR)
        return fail("corrupt NVS values fall back to Monitor");
    for (int m = 0; m < (int)USB_MODE_COUNT; ++m) {
        const eczas_usb_mode_info_t *mi = usb_mode_info((eczas_usb_mode_t)m);
        if (usb_mode_sanitize(m) != (eczas_usb_mode_t)m || mi->mode != (eczas_usb_mode_t)m)
            return fail("mode table order");
        pids[m] = mi->pid;
        if (strlen(mi->product) > 31u)
            return fail("iProduct must fit the 32-char string descriptor buffer");
        for (const char *p = mi->product; *p; ++p) {
            if ((unsigned char)*p < 0x20u || (unsigned char)*p > 0x7Eu)
                return fail("iProduct is ASCII only");
        }
        if (!mi->has_cdc && !mi->has_uac)
            return fail("every mode exposes at least one interface");
    }
    for (int a = 0; a < (int)USB_MODE_COUNT; ++a) {
        for (int b = a + 1; b < (int)USB_MODE_COUNT; ++b) {
            if (pids[a] == pids[b])
                return fail("each interface layout needs its own PID (Windows driver cache)");
        }
    }
    if (pids[0] != 0x4001u || pids[1] != 0x4002u || pids[2] != 0x4003u || pids[3] != 0x4004u)
        return fail("PID table");
    if (usb_mode_info(USB_MODE_RADIO_UAC)->has_cdc || !usb_mode_info(USB_MODE_RADIO_TIME)->has_cdc ||
        !usb_mode_info(USB_MODE_RADIO_TIME)->has_uac || usb_mode_info(USB_MODE_MONITOR)->cdc_is_nmea ||
        !usb_mode_info(USB_MODE_TIME_NMEA)->cdc_is_nmea)
        return fail("interface flags");
    if (strcmp(usb_mode_token(USB_MODE_RADIO_TIME), "radio_time") != 0 ||
        strcmp(usb_mode_label_pl(USB_MODE_TIME_NMEA), "Czas (NMEA)") != 0)
        return fail("token / Polish label");
    if (usb_mode_next(USB_MODE_RADIO_TIME, 1) != USB_MODE_MONITOR ||
        usb_mode_next(USB_MODE_MONITOR, -1) != USB_MODE_RADIO_TIME ||
        usb_mode_next(USB_MODE_TIME_NMEA, 5) != USB_MODE_RADIO_UAC)
        return fail("usb_mode_next wraps both ways");
    return 0;
}

static int test_after_patch(void)
{
    if (usb_mode_after_patch(USB_MODE_MONITOR, true) != USB_MODE_TIME_NMEA)
        return fail("patch OK in Monitor -> Czas (NMEA)");
    if (usb_mode_after_patch(USB_MODE_MONITOR, false) != USB_MODE_MONITOR)
        return fail("failed patch keeps Monitor");
    if (usb_mode_after_patch(USB_MODE_RADIO_UAC, true) != USB_MODE_RADIO_UAC ||
        usb_mode_after_patch(USB_MODE_RADIO_TIME, true) != USB_MODE_RADIO_TIME ||
        usb_mode_after_patch(USB_MODE_TIME_NMEA, true) != USB_MODE_TIME_NMEA)
        return fail("other modes stay unchanged after a patch");
    return 0;
}

static int test_cmd_parse(void)
{
    static const struct {
        const char *line;
        usb_cmd_kind_t kind;
        eczas_usb_mode_t mode;
    } cases[] = {
        { "USB MODE MONITOR", USB_CMD_SET_MODE, USB_MODE_MONITOR },
        { "  usb   mode   time \r\n", USB_CMD_SET_MODE, USB_MODE_TIME_NMEA },
        { "USB MODE NMEA", USB_CMD_SET_MODE, USB_MODE_TIME_NMEA },
        { "USB MODE CZAS", USB_CMD_SET_MODE, USB_MODE_TIME_NMEA },
        { "USB MODE RADIO", USB_CMD_SET_MODE, USB_MODE_RADIO_UAC },
        { "usb mode audio", USB_CMD_SET_MODE, USB_MODE_RADIO_UAC },
        { "USB MODE RADIO_TIME", USB_CMD_SET_MODE, USB_MODE_RADIO_TIME },
        { "USB MODE radio time", USB_CMD_SET_MODE, USB_MODE_RADIO_TIME },
        { "USB MODE RADIO+CZAS", USB_CMD_SET_MODE, USB_MODE_RADIO_TIME },
        { "USB MODE 3", USB_CMD_SET_MODE, USB_MODE_RADIO_TIME },
        { "USB MODE 0", USB_CMD_SET_MODE, USB_MODE_MONITOR },
        { "USB MODE RADIOX", USB_CMD_BAD_MODE, USB_MODE_MONITOR },
        { "USB MODE 4", USB_CMD_BAD_MODE, USB_MODE_MONITOR },
        { "USB STATUS", USB_CMD_STATUS, USB_MODE_MONITOR },
        { "usb mode", USB_CMD_STATUS, USB_MODE_MONITOR },
        { "BOOTLOADER", USB_CMD_BOOTLOADER, USB_MODE_MONITOR },
        { "bootloader\n", USB_CMD_BOOTLOADER, USB_MODE_MONITOR },
        { "USB BOOT", USB_CMD_BOOTLOADER, USB_MODE_MONITOR },
        { "MODE RADIO", USB_CMD_NONE, USB_MODE_MONITOR },
        { "AUDIO USB ON", USB_CMD_NONE, USB_MODE_MONITOR },
        { "STATUS", USB_CMD_NONE, USB_MODE_MONITOR },
        { "BOOTLOADERX", USB_CMD_NONE, USB_MODE_MONITOR },
        { "", USB_CMD_NONE, USB_MODE_MONITOR },
    };
    char longline[96];

    for (size_t i = 0u; i < sizeof cases / sizeof cases[0]; ++i) {
        eczas_usb_mode_t m = USB_MODE_MONITOR;
        usb_cmd_kind_t k = usb_mode_parse_cmd(cases[i].line, &m);
        if (k != cases[i].kind) {
            fprintf(stderr, "line '%s': kind %d want %d\n", cases[i].line, (int)k, (int)cases[i].kind);
            return fail("usb_mode_parse_cmd kind");
        }
        if (k == USB_CMD_SET_MODE && m != cases[i].mode)
            return fail("usb_mode_parse_cmd mode");
    }
    if (usb_mode_parse_cmd(NULL, NULL) != USB_CMD_NONE)
        return fail("NULL line");
    memset(longline, 'A', sizeof longline - 1u);
    longline[sizeof longline - 1u] = '\0';
    memcpy(longline, "USB MODE ", 9);
    if (usb_mode_parse_cmd(longline, NULL) != USB_CMD_NONE)
        return fail("over-long line is ignored");
    return 0;
}

static int test_status_line(void)
{
    char buf[160];
    char tiny[8];
    size_t n = usb_mode_format_status(buf, sizeof buf, USB_MODE_RADIO_TIME);

    if (n == 0u || strcmp(buf, "USB mode=radio_time pid=0x4004 vid=0x303A profile=UAC1+CDC-IAD "
                               "cdc=1 uac=1 product=\"e-CzasPL 225kHz Radio+Czas\"") != 0) {
        fprintf(stderr, "%s\n", buf);
        return fail("status line");
    }
    n = usb_mode_format_status(tiny, sizeof tiny, USB_MODE_MONITOR);
    if (n != sizeof tiny - 1u || tiny[sizeof tiny - 1u] != '\0')
        return fail("status truncation");
    return 0;
}

static int test_line_tracker(void)
{
    usb_line_tracker_t t;

    /* 1200-baud touch: open (DTR=1), set 1200, close (DTR=0). */
    usb_line_init(&t, false);
    if (usb_line_on_state(&t, true, true, 0u) != USB_LINE_ACT_NONE)
        return fail("plain open");
    (void)usb_line_on_coding(&t, 1200u, 5u);
    if (usb_line_on_state(&t, false, false, 10u) != USB_LINE_ACT_BOOTLOADER)
        return fail("1200-baud DTR drop must enter the bootloader");

    /* Normal close at 115200 never triggers. */
    usb_line_init(&t, true);
    (void)usb_line_on_state(&t, true, true, 0u);
    if (usb_line_on_state(&t, false, false, 100u) != USB_LINE_ACT_NONE)
        return fail("115200 close is harmless");

    /* esptool-js ClassicReset: (0,1) -> (1,1) -> (1,0). */
    usb_line_init(&t, true);
    (void)usb_line_on_state(&t, false, true, 1000u);
    (void)usb_line_on_state(&t, true, true, 1001u);
    if (usb_line_on_state(&t, true, false, 1100u) != USB_LINE_ACT_BOOTLOADER)
        return fail("esptool classic reset in Monitor mode");

    /* Same sequence with esptool reset disabled (NMEA modes) is ignored. */
    usb_line_init(&t, false);
    (void)usb_line_on_state(&t, false, true, 1000u);
    if (usb_line_on_state(&t, true, false, 1100u) != USB_LINE_ACT_NONE)
        return fail("NMEA modes ignore the esptool sequence");

    /* Too slow or interrupted by (0,0): ignored; uint32 ms wrap-safe. */
    usb_line_init(&t, true);
    (void)usb_line_on_state(&t, false, true, 0u);
    if (usb_line_on_state(&t, true, false, 1500u) != USB_LINE_ACT_NONE)
        return fail("esptool window is 1 s");
    usb_line_init(&t, true);
    (void)usb_line_on_state(&t, false, true, 0u);
    (void)usb_line_on_state(&t, false, false, 10u);
    if (usb_line_on_state(&t, true, false, 20u) != USB_LINE_ACT_NONE)
        return fail("(0,0) disarms");
    usb_line_init(&t, true);
    (void)usb_line_on_state(&t, false, true, 0xFFFFFF00u);
    if (usb_line_on_state(&t, true, false, 0x00000010u) != USB_LINE_ACT_BOOTLOADER)
        return fail("ms wrap");
    /* Typical terminal open order DTR then RTS: never a trigger. */
    usb_line_init(&t, true);
    if (usb_line_on_state(&t, true, false, 0u) != USB_LINE_ACT_NONE ||
        usb_line_on_state(&t, true, true, 1u) != USB_LINE_ACT_NONE ||
        usb_line_on_state(&t, false, true, 2u) != USB_LINE_ACT_NONE ||
        usb_line_on_state(&t, false, false, 3u) != USB_LINE_ACT_NONE)
        return fail("terminal open/close");
    return 0;
}

static int test_zda(void)
{
    char out[64];
    const char *rmc = "$GPRMC,225446,A,5214.5098,N,02100.0504,E,0.00,000.0,011226,,E,A*7C\r\n";
    size_t n = usb_nmea_zda_from_rmc(rmc, strlen(rmc), out, sizeof out);
    uint8_t cs = 0u;
    unsigned want = 0u;

    if (n == 0u || strncmp(out, "$GPZDA,225446.00,01,12,2026,00,00*", 34) != 0 ||
        strcmp(out + n - 2u, "\r\n") != 0) {
        fprintf(stderr, "%s\n", out);
        return fail("ZDA from active RMC");
    }
    for (const char *p = out + 1; *p != '*'; ++p)
        cs = (uint8_t)(cs ^ (uint8_t)*p);
    if (sscanf(out + 34, "%2X", &want) != 1 || want != cs)
        return fail("ZDA checksum");
    if (usb_nmea_zda_from_rmc("$GPRMC,225446,V,5214.5098,N,02100.0504,E,0.00,000.0,011226,,E,N*6B\r\n",
                              70u, out, sizeof out) != 0u)
        return fail("holdover (V) RMC yields no ZDA");
    if (usb_nmea_zda_from_rmc("$GPRMC,,V,,,,,,,,,,N*53\r\n", 25u, out, sizeof out) != 0u)
        return fail("empty RMC yields no ZDA");
    if (usb_nmea_zda_from_rmc("$GPGGA,1,2,3", 12u, out, sizeof out) != 0u)
        return fail("non-RMC");
    if (usb_nmea_zda_from_rmc(rmc, strlen(rmc), out, 20u) != 0u)
        return fail("small output buffer");
    /* 23:59:60 leap second keeps its 60. */
    n = usb_nmea_zda_from_rmc("$GPRMC,235960,A,5214.5098,N,02100.0504,E,0.00,000.0,311226,,E,A*00",
                              67u, out, sizeof out);
    if (n == 0u || strncmp(out, "$GPZDA,235960.00,31,12,2026,", 28) != 0)
        return fail("leap second ZDA");
    return 0;
}

static double tone_gain_db(float f_hz)
{
    usb_notch_t n;
    double in_e = 0.0;
    double out_e = 0.0;
    const double two_pi = 6.283185307179586;

    usb_notch_init(&n, 8000.0f, ECZAS_NOTCH_HZ, ECZAS_NOTCH_Q);
    for (int i = 0; i < 16000; ++i) {
        int16_t x = (int16_t)lrint(12000.0 * sin(two_pi * (double)f_hz * (double)i / 8000.0));
        int16_t y = usb_notch_process(&n, x);
        if (i >= 8000) {
            in_e += (double)x * (double)x;
            out_e += (double)y * (double)y;
        }
    }
    return 10.0 * log10((out_e + 1e-9) / in_e);
}

static int test_notch(void)
{
    double g_c = tone_gain_db(ECZAS_NOTCH_HZ);
    double g_lo = tone_gain_db(300.0f);
    double g_hi = tone_gain_db(2500.0f);
    double g_near = tone_gain_db(1300.0f);
    usb_notch_t n;

    printf("notch 988.7 Hz %.1f dB | 300 Hz %.2f dB | 1300 Hz %.2f dB | 2500 Hz %.2f dB\n",
           g_c, g_lo, g_near, g_hi);
    if (g_c > -30.0)
        return fail("988.7 Hz carrier whistle must drop by > 30 dB");
    if (fabs(g_lo) > 1.0 || fabs(g_hi) > 1.0)
        return fail("speech band (300 / 2500 Hz) within +-1 dB");
    if (g_near < -6.0)
        return fail("notch must stay narrow (1300 Hz > -6 dB)");
    usb_notch_init(&n, 8000.0f, 5000.0f, 4.0f);
    if (usb_notch_process(&n, 1234) != 1234)
        return fail("invalid notch parameters fall back to pass-through");
    usb_notch_init(&n, 8000.0f, ECZAS_NOTCH_HZ, ECZAS_NOTCH_Q);
    for (int i = 0; i < 200; ++i) {
        int16_t y = usb_notch_process(&n, (i & 1) ? 32767 : -32768);
        (void)y;
    }
    usb_notch_reset(&n);
    if (usb_notch_process(&n, 0) != 0)
        return fail("reset clears state");
    return 0;
}

static int test_upsampler(void)
{
    usb_up2_t up;
    int16_t o[2];
    static const int16_t in[5] = { 1000, 3000, -32768, 32767, 32767 };
    static const int16_t want[10] = { 500, 1000, 2000, 3000, -14884, -32768, 0, 32767, 32767, 32767 };

    usb_up2_init(&up);
    for (int i = 0; i < 5; ++i) {
        usb_up2_process(&up, in[i], o);
        if (o[0] != want[2 * i] || o[1] != want[2 * i + 1]) {
            fprintf(stderr, "i=%d got %d %d\n", i, o[0], o[1]);
            return fail("2x linear interpolation");
        }
    }
    return 0;
}

static int test_ring(void)
{
    static usb_pcm_ring_t r;
    int16_t pair[2];
    int16_t out[64];
    uint32_t got;

    usb_pcm_ring_init(&r);
    if (usb_pcm_ring_count(&r) != 0u || usb_pcm_ring_pop(&r, out, 64u) != 0u)
        return fail("empty ring");
    for (uint32_t i = 0u; i < USB_PCM_RING_LEN / 2u; ++i) {
        pair[0] = (int16_t)(2u * i);
        pair[1] = (int16_t)(2u * i + 1u);
        if (!usb_pcm_ring_push2(&r, pair))
            return fail("push into free ring");
    }
    if (usb_pcm_ring_count(&r) != USB_PCM_RING_LEN || usb_pcm_ring_push2(&r, pair) || r.dropped != 1u)
        return fail("full ring drops (never overwrites)");
    got = usb_pcm_ring_pop(&r, out, 16u);
    if (got != 16u || out[0] != 0 || out[15] != 15)
        return fail("FIFO order");
    usb_pcm_ring_flush(&r);
    if (usb_pcm_ring_count(&r) != 0u)
        return fail("flush");
    /* Index wrap-around past UINT32_MAX. */
    r.head = r.tail = 0xFFFFFFFEu;
    pair[0] = 7;
    pair[1] = 8;
    if (!usb_pcm_ring_push2(&r, pair) || usb_pcm_ring_count(&r) != 2u)
        return fail("wrap push");
    got = usb_pcm_ring_pop(&r, out, 8u);
    if (got != 2u || out[0] != 7 || out[1] != 8 || r.tail != 0u)
        return fail("wrap pop");
    return 0;
}

int main(void)
{
    if (test_mode_table_and_sanitize() != 0)
        return 1;
    if (test_after_patch() != 0)
        return 1;
    if (test_cmd_parse() != 0)
        return 1;
    if (test_status_line() != 0)
        return 1;
    if (test_line_tracker() != 0)
        return 1;
    if (test_zda() != 0)
        return 1;
    if (test_notch() != 0)
        return 1;
    if (test_upsampler() != 0)
        return 1;
    if (test_ring() != 0)
        return 1;
    printf("usb_mode_proto: OK\n");
    return 0;
}
