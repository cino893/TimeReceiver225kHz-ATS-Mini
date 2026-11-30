#include "scenarios.h"

#include "truth.h"
#include "wavio.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void usage(FILE *fp)
{
    fputs(
        "usage: eczas-host synth [options] -o file.wav|file.raw|-\n"
        "  --fs HZ                 8000, 40000 or 48000 (default 8000)\n"
        "  --if HZ                 default 988.7\n"
        "  --start ISO-8601        2026-11-30T10:30:00Z\n"
        "  --duration SEC\n"
        "  --slots all|first|decoy|random|none\n"
        "                          default all (a time frame every 3 s)\n"
        "  --depth DEG             default 36\n"
        "  --ramp-ms MS            default 19\n"
        "  --cnr-db DB             enables AWGN; omitted means no noise\n"
        "  --am-rms X              omitted means no AM (plan value 0.2)\n"
        "  --dcc-db DB             omitted means no DCC (plan value 6.4)\n"
        "  --image-dbc DB          enables the DSB image (plan value -30)\n"
        "  --rx-model dsb|ssb      default dsb\n"
        "  --freq-offset-hz HZ\n"
        "  --freq-drift-hz-per-s HZ\n"
        "  --clock-ppm PPM         positive is a fast sample clock\n"
        "  --delay-us US\n"
        "  --bit-slip F:B          +10 ms from bit B of frame F\n"
        "  --bad-crc F\n"
        "  --flip F:bit[,bit...]\n"
        "  --rs-errors F:N\n"
        "  --invert-phase\n"
        "  --preamble-680c\n"
        "  --tx-off A..B           transmitter off, seconds from start\n"
        "  --leap                  LS=1, LSS=0\n"
        "  --seed N\n"
        "  --format wav|raw\n"
        "A sibling <output>.truth.jsonl is written next to -o.\n",
        fp);
}

static int ends_ci(const char *s, const char *suf)
{
    size_t n, m, i;

    n = strlen(s);
    m = strlen(suf);
    if (n < m)
        return 0;
    for (i = 0; i < m; i++) {
        char a = s[n - m + i];
        char b = suf[i];
        if (a >= 'A' && a <= 'Z')
            a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z')
            b = (char)(b - 'A' + 'a');
        if (a != b)
            return 0;
    }
    return 1;
}

static int write_stdout_s16le(const int16_t *x, size_t n)
{
    size_t i;

    for (i = 0; i < n; i++) {
        unsigned char b[2];
        uint16_t u = (uint16_t)x[i];

        b[0] = (unsigned char)(u & 0xFFu);
        b[1] = (unsigned char)((u >> 8) & 0xFFu);
        if (fwrite(b, 1, 2, stdout) != 2)
            return -1;
    }
    return 0;
}

int cmd_synth(int argc, char **argv)
{
    eczas_synth_config_t cfg;
    eczas_synth_err_t *errs = NULL;
    eczas_truth_t tr;
    int16_t *pcm = NULL;
    size_t n = 0;
    int nerr = 0;
    int i;
    int format = -1; /* -1 auto, 0 wav, 1 raw */
    const char *out = NULL;
    char err[160];
    char tpath[4096];
    int rc = 1;

    eczas_cli_synth_begin(&cfg);
    memset(&tr, 0, sizeof tr);

    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        int got;

        if (strcmp(a, "-h") == 0 || strcmp(a, "--help") == 0) {
            usage(stdout);
            rc = 0;
            goto done;
        }
        if (strcmp(a, "-o") == 0 || strcmp(a, "--output") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "missing value after %s\n", a);
                goto done;
            }
            out = argv[++i];
            continue;
        }
        if (strcmp(a, "--format") == 0) {
            const char *v;
            if (i + 1 >= argc) {
                fprintf(stderr, "missing value after --format\n");
                goto done;
            }
            v = argv[++i];
            if (strcmp(v, "wav") == 0)
                format = 0;
            else if (strcmp(v, "raw") == 0)
                format = 1;
            else {
                fprintf(stderr, "format must be wav or raw\n");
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

    if (!out) {
        fprintf(stderr, "synth needs -o\n");
        usage(stderr);
        goto done;
    }
    if (format < 0) {
        if (strcmp(out, "-") == 0 || ends_ci(out, ".raw") || ends_ci(out, ".s16le")
            || ends_ci(out, ".s16") || ends_ci(out, ".pcm"))
            format = 1;
        else
            format = 0;
    }

    eczas_truth_init(&tr);
    if (eczas_synth_render(&cfg, &pcm, &n, &tr) != 0) {
        fprintf(stderr, "synth render failed\n");
        goto done;
    }

    if (strcmp(out, "-") == 0) {
        if (format != 1) {
            fprintf(stderr, "stdout output is raw S16LE\n");
            goto done;
        }
        if (write_stdout_s16le(pcm, n) != 0) {
            fprintf(stderr, "write stdout failed\n");
            goto done;
        }
        snprintf(tpath, sizeof tpath, "truth.jsonl");
    } else if (format == 0) {
        if (eczas_wav_write(out, (int32_t)llround(cfg.fs), pcm, n) != 0) {
            fprintf(stderr, "write %s failed\n", out);
            goto done;
        }
        snprintf(tpath, sizeof tpath, "%s.truth.jsonl", out);
    } else {
        if (eczas_raw_write(out, pcm, n) != 0) {
            fprintf(stderr, "write %s failed\n", out);
            goto done;
        }
        snprintf(tpath, sizeof tpath, "%s.truth.jsonl", out);
    }

    if (eczas_truth_write(&tr, tpath) != 0) {
        fprintf(stderr, "write %s failed\n", tpath);
        goto done;
    }
    fprintf(stderr, "synth: %zu samples, %zu frames, truth %s\n",
            n, tr.n_frames, tpath);
    rc = 0;

done:
    free(pcm);
    free(errs);
    eczas_truth_free(&tr);
    return rc;
}
