#define _GNU_SOURCE

#include "scenarios.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <pty.h>
#include <termios.h>

typedef struct board_out {
    FILE *nmea;
    FILE *diag;
    int pty_fd;
    int nmea_stdout;
    int diag_stdout;
} board_out_t;

static void usage(FILE *fp)
{
    fputs(
        "usage: eczas-host board --source synth[:k=v,...]|wav:PATH|stdin [options]\n"
        "  --realtime     pace on the system clock; synth start is now\n"
        "  --pty          NMEA on a pseudo-terminal; the slave path is printed\n"
        "  --nmea-out F   also write NMEA bytes to F\n"
        "  --diag-out F   write STS/FRM/EVT lines to F\n"
        "  synth flags    same as `eczas-host synth` (see --help there)\n"
        "PPS,<sample>,<utc> and LED,<n>,<0|1>,<sample> go to stdout.\n",
        fp);
}

static void on_evt(void *user, const eczas_host_evt_t *e)
{
    board_out_t *o = user;
    size_t n;
    const char *p;

    if (!e || !e->text)
        return;
    n = strlen(e->text);
    p = e->text;
    if (e->kind == ECZAS_HOST_EVT_NMEA) {
        if (o->nmea)
            fwrite(p, 1, n, o->nmea);
        if (o->pty_fd >= 0) {
            const char *q = p;
            size_t left = n;
            while (left > 0) {
                ssize_t w = write(o->pty_fd, q, left);
                if (w < 0) {
                    if (errno == EINTR)
                        continue;
                    break;
                }
                q += w;
                left -= (size_t)w;
            }
        }
        if (o->nmea_stdout)
            fputs(p, stdout);
        if (o->nmea)
            fflush(o->nmea);
        fflush(stdout);
        return;
    }
    if (e->kind == ECZAS_HOST_EVT_DIAG) {
        if (o->diag)
            fwrite(p, 1, n, o->diag);
        if (o->diag_stdout)
            fputs(p, stdout);
        if (o->diag)
            fflush(o->diag);
        return;
    }
    if (e->kind == ECZAS_HOST_EVT_PPS || e->kind == ECZAS_HOST_EVT_LED) {
        fputs(p, stdout);
        fflush(stdout);
    }
}

static int apply_kv_list(eczas_synth_config_t *cfg, eczas_synth_err_t **errs, int *nerr,
                         const char *list, char *err, size_t err_n)
{
    char buf[1024];
    char *cursor;
    char *comma;

    if (!list || !list[0])
        return 0;
    if (strlen(list) >= sizeof buf) {
        snprintf(err, err_n, "synth source list is too long");
        return -1;
    }
    memcpy(buf, list, strlen(list) + 1);
    cursor = buf;
    while (cursor && *cursor) {
        char *eq;
        char flag[64];
        char *av[3];
        int idx = 0;
        int got;

        comma = strchr(cursor, ',');
        if (comma)
            *comma = 0;
        eq = strchr(cursor, '=');
        if (!eq || eq == cursor || !eq[1]) {
            snprintf(err, err_n, "bad synth field");
            return -1;
        }
        *eq = 0;
        if (strlen(cursor) + 3 > sizeof flag) {
            snprintf(err, err_n, "synth field name is too long");
            return -1;
        }
        memcpy(flag, "--", 2);
        memcpy(flag + 2, cursor, strlen(cursor) + 1);
        av[0] = flag;
        av[1] = eq + 1;
        av[2] = NULL;
        got = eczas_cli_synth_flag(cfg, errs, nerr, 2, av, &idx, err, err_n);
        if (got < 0)
            return -1;
        if (got == 0) {
            snprintf(err, err_n, "unknown synth field '%s'", cursor);
            return -1;
        }
        if (!comma)
            break;
        cursor = comma + 1;
    }
    return 0;
}

int cmd_board(int argc, char **argv)
{
    eczas_synth_config_t cfg;
    eczas_synth_err_t *errs = NULL;
    eczas_truth_t tr;
    eczas_app_config_t acfg;
    eczas_hal_host_t host;
    eczas_app_t *app = NULL;
    board_out_t out;
    int16_t *pcm = NULL;
    size_t n = 0;
    int nerr = 0;
    int i;
    int realtime = 0;
    int want_pty = 0;
    int have_source = 0;
    int from_synth = 0;
    const char *wav_path = NULL;
    int from_stdin = 0;
    const char *nmea_path = NULL;
    const char *diag_path = NULL;
    char err[200];
    char pty_name[64];
    int master = -1;
    int slave = -1;
    int fs = 0;
    int have_fs = 0;
    int fs_user = 0;
    float f_if = 988.7f;
    int rc = 1;

    memset(&out, 0, sizeof out);
    out.pty_fd = -1;
    memset(&tr, 0, sizeof tr);
    memset(&host, 0, sizeof host);
    eczas_cli_synth_begin(&cfg);
    eczas_app_config_init(&acfg);
    pty_name[0] = 0;

    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        int got;

        if (strcmp(a, "-h") == 0 || strcmp(a, "--help") == 0) {
            usage(stdout);
            rc = 0;
            goto done;
        }
        if (strcmp(a, "--realtime") == 0) {
            realtime = 1;
            continue;
        }
        if (strcmp(a, "--pty") == 0) {
            want_pty = 1;
            continue;
        }
        if (strcmp(a, "--nmea-out") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "missing value after --nmea-out\n");
                goto done;
            }
            nmea_path = argv[++i];
            continue;
        }
        if (strcmp(a, "--diag-out") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "missing value after --diag-out\n");
                goto done;
            }
            diag_path = argv[++i];
            continue;
        }
        if (strcmp(a, "--fs") == 0) {
            char *end = NULL;
            if (i + 1 >= argc) {
                fprintf(stderr, "missing value after --fs\n");
                goto done;
            }
            fs_user = (int)strtol(argv[++i], &end, 10);
            if (!end || *end || fs_user <= 0) {
                fprintf(stderr, "bad --fs\n");
                goto done;
            }
            have_fs = 1;
            cfg.fs = (double)fs_user;
            continue;
        }
        if (strcmp(a, "--source") == 0) {
            const char *v;
            if (i + 1 >= argc) {
                fprintf(stderr, "missing value after --source\n");
                goto done;
            }
            v = argv[++i];
            have_source = 1;
            if (strcmp(v, "stdin") == 0) {
                from_stdin = 1;
            } else if (strncmp(v, "wav:", 4) == 0) {
                wav_path = v + 4;
                if (!wav_path[0]) {
                    fprintf(stderr, "wav source needs a path\n");
                    goto done;
                }
            } else if (strcmp(v, "synth") == 0 || strncmp(v, "synth:", 6) == 0) {
                from_synth = 1;
                if (v[5] == ':' && v[6]) {
                    if (apply_kv_list(&cfg, &errs, &nerr, v + 6, err, sizeof err) != 0) {
                        fprintf(stderr, "%s\n", err);
                        goto done;
                    }
                }
            } else {
                fprintf(stderr, "source must be synth, wav:PATH, or stdin\n");
                goto done;
            }
            continue;
        }
        got = eczas_cli_synth_flag(&cfg, &errs, &nerr, argc, argv, &i, err, sizeof err);
        if (got < 0) {
            fprintf(stderr, "%s\n", err);
            goto done;
        }
        if (got == 0) {
            fprintf(stderr, "unknown option %s\n", a);
            usage(stderr);
            goto done;
        }
    }

    if (!have_source) {
        fprintf(stderr, "board needs --source\n");
        usage(stderr);
        goto done;
    }
    if ((from_synth + (wav_path != NULL) + from_stdin) != 1) {
        fprintf(stderr, "give one source\n");
        goto done;
    }

    if (nmea_path) {
        out.nmea = fopen(nmea_path, "wb");
        if (!out.nmea) {
            fprintf(stderr, "open %s failed\n", nmea_path);
            goto done;
        }
    }
    if (diag_path) {
        out.diag = fopen(diag_path, "wb");
        if (!out.diag) {
            fprintf(stderr, "open %s failed\n", diag_path);
            goto done;
        }
    } else {
        out.diag_stdout = 1;
    }
    if (!nmea_path && !want_pty)
        out.nmea_stdout = 1;

    if (want_pty) {
        struct termios tio;
        const char *pn;

        if (openpty(&master, &slave, NULL, NULL, NULL) != 0) {
            fprintf(stderr, "openpty failed\n");
            goto done;
        }
        if (tcgetattr(slave, &tio) == 0) {
            cfmakeraw(&tio);
            tcsetattr(slave, TCSANOW, &tio);
        }
        pn = ptsname(master);
        if (!pn) {
            fprintf(stderr, "ptsname failed\n");
            goto done;
        }
        snprintf(pty_name, sizeof pty_name, "%s", pn);
        printf("%s\n", pty_name);
        fflush(stdout);
        out.pty_fd = master;
    }

    if (realtime && from_synth)
        cfg.start_unix = (int64_t)time(NULL);

    if (from_synth) {
        eczas_truth_init(&tr);
        if (eczas_synth_render(&cfg, &pcm, &n, &tr) != 0) {
            fprintf(stderr, "synth render failed\n");
            goto done;
        }
        fs = (int)llround(cfg.fs);
        f_if = (float)cfg.f_if;
    } else if (wav_path) {
        if (eczas_load_pcm(wav_path, fs_user, have_fs, &pcm, &n, &fs, err, sizeof err) != 0) {
            fprintf(stderr, "%s\n", err);
            goto done;
        }
        if (cfg.f_if > 0.0)
            f_if = (float)cfg.f_if;
    } else {
        if (!have_fs) {
            fprintf(stderr, "stdin source needs --fs\n");
            goto done;
        }
        if (eczas_load_pcm("-", fs_user, 1, &pcm, &n, &fs, err, sizeof err) != 0) {
            fprintf(stderr, "%s\n", err);
            goto done;
        }
        f_if = (float)cfg.f_if;
    }

    if (eczas_play_pcm(pcm, n, (double)fs, f_if, &acfg, realtime,
                       on_evt, &out, &host, &app) != 0) {
        fprintf(stderr, "board playback failed (fs %d)\n", fs);
        goto done;
    }
    rc = 0;

done:
    if (out.nmea)
        fclose(out.nmea);
    if (out.diag)
        fclose(out.diag);
    if (slave >= 0)
        close(slave);
    if (master >= 0)
        close(master);
    eczas_hal_host_free(&host);
    free(app);
    free(pcm);
    free(errs);
    eczas_truth_free(&tr);
    return rc;
}
