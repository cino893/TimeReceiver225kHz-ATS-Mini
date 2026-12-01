#include "eczas_app/timekeeper.h"

#include <math.h>
#include <string.h>

#define TK_WINDOW_US (2LL * 3600LL * 1000000LL)
#define TK_SANITY_US 50000.0
#define TK_SNAP_US 50.0
#define TK_SLEW_US_PER_S 10000.0
#define TK_PPM 200e-6

void eczas_tk_init(eczas_tk_t *tk)
{
    memset(tk, 0, sizeof *tk);
    tk->model_slope = 1.0;
    tk->out_slope = 1.0;
}

void eczas_tk_clear_points(eczas_tk_t *tk)
{
    tk->n = 0;
}

void eczas_tk_add_point(eczas_tk_t *tk, int64_t local_us, int64_t posix_us)
{
    if (tk->n >= ECZAS_TK_MAX_POINTS) {
        memmove(&tk->pt[0], &tk->pt[1],
                (size_t)(ECZAS_TK_MAX_POINTS - 1) * sizeof tk->pt[0]);
        tk->n = ECZAS_TK_MAX_POINTS - 1;
    }
    tk->pt[tk->n].local_us = local_us;
    tk->pt[tk->n].posix_us = posix_us;
    tk->n++;
}

static double model_at(const eczas_tk_t *tk, int64_t local)
{
    return tk->model_posix_at_ref
        + tk->model_slope * (double)(local - tk->model_ref_local);
}

static double out_base(const eczas_tk_t *tk, int64_t local)
{
    return tk->out_posix_at_ref
        + tk->out_slope * (double)(local - tk->out_ref_local);
}

static double slew_add(const eczas_tk_t *tk, int64_t local)
{
    double dt;
    double add;

    if (!tk->slew || local <= tk->slew_from)
        return 0.0;
    if (local >= tk->slew_end)
        return tk->slew_full;
    dt = (double)(local - tk->slew_from);
    add = dt / 1.0e6 * TK_SLEW_US_PER_S;
    if (tk->slew_full >= 0.0) {
        if (add > tk->slew_full)
            add = tk->slew_full;
    } else {
        add = -add;
        if (add < tk->slew_full)
            add = tk->slew_full;
    }
    return add;
}

static double applied_at(const eczas_tk_t *tk, int64_t local)
{
    if (tk->slew && local >= tk->slew_end) {
        double y = out_base(tk, tk->slew_end) + tk->slew_full;
        return y + tk->out_slope * (double)(local - tk->slew_end);
    }
    return out_base(tk, local) + slew_add(tk, local);
}

void eczas_tk_service(eczas_tk_t *tk, int64_t now_local)
{
    double y;

    if (!tk->slew || now_local < tk->slew_end)
        return;
    y = out_base(tk, tk->slew_end) + tk->slew_full;
    tk->out_ref_local = tk->slew_end;
    tk->out_posix_at_ref = y;
    tk->slew = 0;
    tk->slew_full = 0.0;
}

static void copy_model_to_out(eczas_tk_t *tk)
{
    tk->out_have = 1;
    tk->out_slope = tk->model_slope;
    tk->out_posix_at_ref = tk->model_posix_at_ref;
    tk->out_ref_local = tk->model_ref_local;
    tk->slew = 0;
    tk->slew_full = 0.0;
}

/* Caller guarantees n > 0. */
static int64_t newest_local(const eczas_tk_t *tk)
{
    int64_t newest = tk->pt[0].local_us;
    int i;

    for (i = 1; i < tk->n; i++) {
        if (tk->pt[i].local_us > newest)
            newest = tk->pt[i].local_us;
    }
    return newest;
}

static int fit(eczas_tk_t *tk)
{
    int i;
    int64_t newest;
    int64_t oldest_ok;
    double sw = 0.0, sx = 0.0, sy = 0.0;
    double mx, my, sxx = 0.0, sxy = 0.0;
    double slope;
    const double lo = 1.0 - TK_PPM;
    const double hi = 1.0 + TK_PPM;

    if (tk->n <= 0)
        return -1;

    newest = newest_local(tk);
    oldest_ok = newest - TK_WINDOW_US;
    sw = 0.0;
    for (i = 0; i < tk->n; i++) {
        double x, y;
        if (tk->pt[i].local_us < oldest_ok)
            continue;
        x = (double)tk->pt[i].local_us;
        y = (double)tk->pt[i].posix_us;
        sw += 1.0;
        sx += x;
        sy += y;
    }
    if (sw < 1.0)
        return -1;
    mx = sx / sw;
    my = sy / sw;
    for (i = 0; i < tk->n; i++) {
        double dx, dy;
        if (tk->pt[i].local_us < oldest_ok)
            continue;
        dx = (double)tk->pt[i].local_us - mx;
        dy = (double)tk->pt[i].posix_us - my;
        sxx += dx * dx;
        sxy += dx * dy;
    }
    if (sxx < 1.0e6) {
        /* Points sit on top of each other: keep the previous rate. */
        slope = tk->model_have ? tk->model_slope : 1.0;
    } else {
        slope = sxy / sxx;
    }
    if (slope < lo)
        slope = lo;
    if (slope > hi)
        slope = hi;

    tk->model_have = 1;
    tk->model_slope = slope;
    tk->model_ref_local = newest;
    tk->model_posix_at_ref = my + slope * ((double)newest - mx);
    return 0;
}

int eczas_tk_apply(eczas_tk_t *tk, int64_t now_local, int force_step, int64_t *err_us)
{
    double out_now, model_now, err;

    if (fit(tk) != 0)
        return -1;

    eczas_tk_service(tk, now_local);

    if (!tk->out_have || force_step) {
        copy_model_to_out(tk);
        if (err_us)
            *err_us = 0;
        return 1;
    }

    out_now = applied_at(tk, now_local);
    model_now = model_at(tk, now_local);
    err = model_now - out_now;
    if (err_us)
        *err_us = (int64_t)llround(err);

    if (err > TK_SANITY_US || err < -TK_SANITY_US) {
        copy_model_to_out(tk);
        return 1;
    }
    if (err < TK_SNAP_US && err > -TK_SNAP_US) {
        copy_model_to_out(tk);
        return 0;
    }

    /* Same slope as the model, continuous at `now`, then eat `err`. */
    tk->out_slope = tk->model_slope;
    tk->out_ref_local = now_local;
    tk->out_posix_at_ref = out_now;
    tk->slew = 1;
    tk->slew_from = now_local;
    tk->slew_full = err;
    {
        double dur = fabs(err) / TK_SLEW_US_PER_S * 1.0e6;
        tk->slew_end = now_local + (int64_t)llround(dur);
        if (tk->slew_end <= now_local)
            tk->slew_end = now_local + 1;
    }
    return 0;
}

int eczas_tk_have(const eczas_tk_t *tk)
{
    return tk->out_have;
}

int64_t eczas_tk_window_oldest_posix_us(const eczas_tk_t *tk)
{
    int64_t oldest_ok;
    int64_t best = INT64_MAX;
    int i;

    if (tk->n <= 0)
        return INT64_MIN;
    oldest_ok = newest_local(tk) - TK_WINDOW_US;
    for (i = 0; i < tk->n; i++) {
        if (tk->pt[i].local_us >= oldest_ok && tk->pt[i].posix_us < best)
            best = tk->pt[i].posix_us;
    }
    return best;
}

void eczas_tk_shift_local(eczas_tk_t *tk, int64_t delta_us)
{
    int i;

    /* Every local reference moves; every double (slopes, POSIX at the
     * references, slew size) stays. applied_at, model_at and slew_add only
     * ever see differences of these locals, so they are bit-identical at
     * L + delta_us after the move to what they were at L before it. */
    for (i = 0; i < tk->n; i++)
        tk->pt[i].local_us += delta_us;
    tk->model_ref_local += delta_us;
    tk->out_ref_local += delta_us;
    tk->slew_from += delta_us;
    tk->slew_end += delta_us;
}

int64_t eczas_tk_model_posix_us(const eczas_tk_t *tk, int64_t local_us)
{
    if (!tk->model_have)
        return 0;
    return (int64_t)llround(model_at(tk, local_us));
}

int64_t eczas_tk_applied_posix_us(const eczas_tk_t *tk, int64_t local_us)
{
    if (!tk->out_have)
        return 0;
    return (int64_t)llround(applied_at(tk, local_us));
}

int64_t eczas_tk_local_for_posix_us(const eczas_tk_t *tk, int64_t posix_us)
{
    double local;

    if (!tk->out_have || tk->out_slope == 0.0)
        return 0;

    if (!tk->slew) {
        local = (double)tk->out_ref_local
            + ((double)posix_us - tk->out_posix_at_ref) / tk->out_slope;
        return (int64_t)llround(local);
    }

    /* Slew bends the line. Search a wide bracket around the linear guess. */
    local = (double)tk->out_ref_local
        + ((double)posix_us - tk->out_posix_at_ref) / tk->out_slope;
    {
        int64_t lo = (int64_t)llround(local) - 2000000LL;
        int64_t hi = (int64_t)llround(local) + 2000000LL;
        int guard = 0;

        while (applied_at(tk, lo) > (double)posix_us && guard++ < 40)
            lo -= 1000000LL;
        guard = 0;
        while (applied_at(tk, hi) < (double)posix_us && guard++ < 40)
            hi += 1000000LL;
        while (hi - lo > 1) {
            int64_t mid = lo + (hi - lo) / 2;
            if (applied_at(tk, mid) < (double)posix_us)
                lo = mid;
            else
                hi = mid;
        }
        return hi;
    }
}
