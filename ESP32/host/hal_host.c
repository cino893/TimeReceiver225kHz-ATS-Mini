#include "hal_host.h"

#include "eczas_app/app.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void eczas_hal_host_init(eczas_hal_host_t *h, double fs_hz)
{
    memset(h, 0, sizeof *h);
    h->fs = fs_hz > 0.0 ? fs_hz : 8000.0;
    h->sample = -1;
    h->now_us = -1;
}

void eczas_hal_host_free(eczas_hal_host_t *h)
{
    size_t i;

    if (!h)
        return;
    for (i = 0; i < h->n; i++)
        free(h->evt[i].text);
    free(h->evt);
    h->evt = NULL;
    h->n = 0;
    h->cap = 0;
}

static int64_t sample_of_us(const eczas_hal_host_t *h, int64_t us)
{
    return (int64_t)llround((double)us * h->fs / 1.0e6);
}

static int64_t us_of_sample(const eczas_hal_host_t *h, int64_t sample)
{
    return (int64_t)llround((double)sample * 1.0e6 / h->fs);
}

static void forget_stamp(eczas_hal_host_t *h)
{
    h->stamp_valid = 0;
}

static int log_evt(eczas_hal_host_t *h, int kind, int64_t sample, int64_t aux,
                   int id, int on, const char *text, size_t ntext)
{
    eczas_host_evt_t *e;

    if (h->n == h->cap) {
        size_t cap = h->cap ? h->cap * 2 : 256;
        eczas_host_evt_t *grown = realloc(h->evt, cap * sizeof *grown);
        if (!grown)
            return -1;
        h->evt = grown;
        h->cap = cap;
    }
    e = &h->evt[h->n];
    memset(e, 0, sizeof *e);
    e->kind = kind;
    e->sample = sample;
    e->aux = aux;
    e->id = id;
    e->on = on;
    if (text && ntext) {
        e->text = malloc(ntext + 1);
        if (!e->text)
            return -1;
        memcpy(e->text, text, ntext);
        e->text[ntext] = 0;
    }
    h->n++;
    return 0;
}

static int64_t host_now(void *ctx)
{
    return ((eczas_hal_host_t *)ctx)->now_us;
}

static int64_t host_sample_us(void *ctx, int64_t sample_q16)
{
    eczas_hal_host_t *h = ctx;
    double sample = (double)sample_q16 / 65536.0;

    h->stamp_sample = (int64_t)llround(sample);
    h->stamp_valid = 1;
    return (int64_t)llround(sample * 1.0e6 / h->fs);
}

static void host_pps(void *ctx, int64_t local_us, int64_t width_us)
{
    eczas_hal_host_t *h = ctx;
    int64_t sample = sample_of_us(h, local_us);
    int64_t utc = -1;
    char line[64];
    int n;

    (void)width_us;
    forget_stamp(h);
    if (h->app)
        utc = eczas_app_emit_unix(h->app);
    n = snprintf(line, sizeof line, "PPS,%lld,%lld\n",
                 (long long)sample, (long long)utc);
    if (n < 0)
        n = 0;
    log_evt(h, ECZAS_HOST_EVT_PPS, sample, utc, 0, 1, line, (size_t)n);
}

static void host_led(void *ctx, int id, int on)
{
    eczas_hal_host_t *h = ctx;
    int64_t sample;
    char line[64];
    int n;

    if (h->stamp_valid)
        sample = h->stamp_sample;
    else
        sample = h->sample < 0 ? 0 : h->sample;
    forget_stamp(h);
    n = snprintf(line, sizeof line, "LED,%d,%d,%lld\n",
                 id, on ? 1 : 0, (long long)sample);
    if (n < 0)
        n = 0;
    log_evt(h, ECZAS_HOST_EVT_LED, sample, 0, id, on ? 1 : 0, line, (size_t)n);
}

static void host_uart(eczas_hal_host_t *h, int kind, const uint8_t *buf, size_t n)
{
    forget_stamp(h);
    log_evt(h, kind, h->sample < 0 ? 0 : h->sample, 0, 0, 0,
            buf ? (const char *)buf : "", n);
}

static void host_nmea(void *ctx, const uint8_t *buf, size_t n)
{
    host_uart(ctx, ECZAS_HOST_EVT_NMEA, buf, n);
}

static void host_diag(void *ctx, const uint8_t *buf, size_t n)
{
    host_uart(ctx, ECZAS_HOST_EVT_DIAG, buf, n);
}

void eczas_hal_host_bind(eczas_hal_host_t *h, eczas_hal_t *hal)
{
    memset(hal, 0, sizeof *hal);
    hal->now_us = host_now;
    hal->sample_to_local_us = host_sample_us;
    hal->pps_schedule = host_pps;
    hal->led_set = host_led;
    hal->uart_nmea_write = host_nmea;
    hal->uart_diag_write = host_diag;
    hal->ctx = h;
}

void eczas_hal_host_attach(eczas_hal_host_t *h, struct eczas_app *app)
{
    h->app = app;
}

void eczas_hal_host_advance(eczas_hal_host_t *h, int64_t sample_index)
{
    int64_t target_us;
    int guard = 0;

    if (!h)
        return;
    if (sample_index < h->sample) {
        h->sample = sample_index;
        h->now_us = us_of_sample(h, sample_index);
        return;
    }
    target_us = us_of_sample(h, sample_index);
    while (h->app && guard++ < 500000) {
        int64_t ev = eczas_app_next_event_us(h->app);
        int64_t ev2;

        if (ev > target_us)
            break;
        h->now_us = ev;
        h->sample = sample_of_us(h, ev);
        eczas_app_poll(h->app);
        ev2 = eczas_app_next_event_us(h->app);
        if (ev2 <= ev) {
            fprintf(stderr, "hal_host: event clock did not advance at %lld\n",
                    (long long)ev);
            break;
        }
    }
    h->now_us = target_us;
    h->sample = sample_index;
    if (h->app)
        eczas_app_poll(h->app);
}

size_t eczas_hal_host_nevents(const eczas_hal_host_t *h)
{
    return h ? h->n : 0;
}

const eczas_host_evt_t *eczas_hal_host_event(const eczas_hal_host_t *h, size_t i)
{
    if (!h || i >= h->n)
        return NULL;
    return &h->evt[i];
}
