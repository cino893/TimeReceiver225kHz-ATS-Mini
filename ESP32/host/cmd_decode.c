#include "scenarios.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void usage(FILE *fp)
{
    fputs(
        "usage: eczas-host decode -i file.wav|file.raw|- [options]\n"
        "  --fs HZ\n"
        "  --if HZ                         default 988.7\n"
        "  --mode coherent|differential|both\n"
        "  --json                          one JSON object per line\n"
        "Prints FRM lines and, for each validated time frame, a TIME line.\n",
        fp);
}

static int parse_mode(const char *s, int *mode)
{
    if (strcmp(s, "coherent") == 0)
        *mode = ECZAS_DEMOD_COHERENT;
    else if (strcmp(s, "differential") == 0)
        *mode = ECZAS_DEMOD_DIFFERENTIAL;
    else if (strcmp(s, "both") == 0)
        *mode = ECZAS_DEMOD_BOTH;
    else
        return -1;
    return 0;
}

static void print_text(const eczas_demod_frame_t *fr, double fs)
{
    uint8_t outb[12];
    eczas_time_fields_t fields;
    int rs_nerr = 0;
    eczas_frame_status_t st;
    int64_t t0_us;
    int64_t unix_sec = 0;
    char utc[40];
    const char *status;
    const char *utc_field = "-";
    int coherent = fr->detector != ECZAS_DET_DIFFERENTIAL;
    int time_ok = 0;

    t0_us = (int64_t)llround((double)fr->t0_q16 / 65536.0 * 1.0e6 / fs);
    if (fr->foreign || fr->bytes[2] == 0x1F) {
        status = "OTHER1F";
        rs_nerr = 0;
    } else {
        st = eczas_frame_decode(fr->bytes, outb, &fields, &rs_nerr);
        status = eczas_codec_status(st);
        if (st == ECZAS_FRAME_OK || st == ECZAS_FRAME_OK_RS || st == ECZAS_FRAME_OK_SK1) {
            unix_sec = eczas_fields_to_unix(&fields);
            eczas_cli_fmt_iso(unix_sec, utc, sizeof utc);
            utc_field = utc;
            time_ok = 1;
        }
    }
    printf("FRM,%lld,%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X,%s,%d,%.1f,%c,%s\n",
           (long long)t0_us,
           fr->bytes[0], fr->bytes[1], fr->bytes[2], fr->bytes[3],
           fr->bytes[4], fr->bytes[5], fr->bytes[6], fr->bytes[7],
           fr->bytes[8], fr->bytes[9], fr->bytes[10], fr->bytes[11],
           status, rs_nerr, (double)fr->D_deg, coherent ? 'C' : 'D', utc_field);
    if (time_ok)
        printf("TIME,%s\n", utc);
}

static void print_json(const eczas_demod_frame_t *fr, double fs)
{
    uint8_t outb[12];
    eczas_time_fields_t fields;
    int rs_nerr = 0;
    eczas_frame_status_t st;
    int64_t unix_sec = 0;
    char utc[40];
    const char *status;
    int coherent = fr->detector != ECZAS_DET_DIFFERENTIAL;
    int time_ok = 0;
    int i;

    utc[0] = 0;
    if (fr->foreign || fr->bytes[2] == 0x1F) {
        status = "OTHER1F";
    } else {
        st = eczas_frame_decode(fr->bytes, outb, &fields, &rs_nerr);
        status = eczas_codec_status(st);
        if (st == ECZAS_FRAME_OK || st == ECZAS_FRAME_OK_RS || st == ECZAS_FRAME_OK_SK1) {
            unix_sec = eczas_fields_to_unix(&fields);
            eczas_cli_fmt_iso(unix_sec, utc, sizeof utc);
            time_ok = 1;
        }
    }
    printf("{\"kind\":\"frm\",\"t0_q16\":%lld,\"bytes\":\"",
           (long long)fr->t0_q16);
    for (i = 0; i < 12; i++)
        printf("%02x", fr->bytes[i]);
    printf("\",\"status\":\"%s\",\"rs_nerr\":%d,\"d_deg\":%.1f,\"detector\":\"%c\"",
           status, rs_nerr, (double)fr->D_deg, coherent ? 'C' : 'D');
    if (time_ok)
        printf(",\"utc\":\"%s\",\"unix\":%lld", utc, (long long)unix_sec);
    printf("}\n");
    if (time_ok) {
        printf("{\"kind\":\"time\",\"utc\":\"%s\",\"unix\":%lld}\n",
               utc, (long long)unix_sec);
    }
    (void)fs;
}

int cmd_decode(int argc, char **argv)
{
    const char *in = NULL;
    int have_fs = 0;
    int fs_user = 0;
    int fs = 0;
    float f_if = 988.7f;
    int have_if = 0;
    int mode = ECZAS_DEMOD_BOTH;
    int json = 0;
    int i;
    int16_t *pcm = NULL;
    size_t n = 0;
    eczas_demod_frame_t *fr = NULL;
    int nfr = 0;
    char err[160];
    int rc = 1;
    double fsd;

    for (i = 1; i < argc; i++) {
        const char *a = argv[i];

        if (strcmp(a, "-h") == 0 || strcmp(a, "--help") == 0) {
            usage(stdout);
            return 0;
        }
        if (strcmp(a, "-i") == 0 || strcmp(a, "--input") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "missing value after %s\n", a);
                return 1;
            }
            in = argv[++i];
            continue;
        }
        if (strcmp(a, "--fs") == 0) {
            char *end = NULL;
            if (i + 1 >= argc) {
                fprintf(stderr, "missing value after --fs\n");
                return 1;
            }
            fs_user = (int)strtol(argv[++i], &end, 10);
            if (!end || *end || fs_user <= 0) {
                fprintf(stderr, "bad --fs\n");
                return 1;
            }
            have_fs = 1;
            continue;
        }
        if (strcmp(a, "--if") == 0) {
            char *end = NULL;
            double v;
            if (i + 1 >= argc) {
                fprintf(stderr, "missing value after --if\n");
                return 1;
            }
            v = strtod(argv[++i], &end);
            if (!end || *end || !(v > 0.0)) {
                fprintf(stderr, "bad --if\n");
                return 1;
            }
            f_if = (float)v;
            have_if = 1;
            continue;
        }
        if (strcmp(a, "--mode") == 0) {
            if (i + 1 >= argc || parse_mode(argv[++i], &mode) != 0) {
                fprintf(stderr, "mode is coherent, differential, or both\n");
                return 1;
            }
            continue;
        }
        if (strcmp(a, "--json") == 0) {
            json = 1;
            continue;
        }
        fprintf(stderr, "unknown option %s\n", a);
        usage(stderr);
        return 1;
    }
    (void)have_if;

    if (!in) {
        fprintf(stderr, "decode needs -i\n");
        usage(stderr);
        return 1;
    }
    if (eczas_load_pcm(in, fs_user, have_fs, &pcm, &n, &fs, err, sizeof err) != 0) {
        fprintf(stderr, "%s\n", err);
        return 1;
    }
    fsd = (double)fs;
    if (eczas_demod_collect(pcm, n, fs, f_if, mode, &fr, &nfr) != 0) {
        fprintf(stderr, "demodulator rejected fs %d\n", fs);
        free(pcm);
        return 1;
    }
    for (i = 0; i < nfr; i++) {
        if (json)
            print_json(&fr[i], fsd);
        else
            print_text(&fr[i], fsd);
    }
    rc = 0;
    free(fr);
    free(pcm);
    return rc;
}
