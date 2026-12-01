#include "wavio.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int wr_u16(FILE *f, unsigned v)
{
    unsigned char b[2];

    b[0] = (unsigned char)(v & 0xFFu);
    b[1] = (unsigned char)((v >> 8) & 0xFFu);
    return fwrite(b, 1, 2, f) == 2 ? 0 : -1;
}

static int wr_u32(FILE *f, unsigned long v)
{
    unsigned char b[4];

    b[0] = (unsigned char)(v & 0xFFu);
    b[1] = (unsigned char)((v >> 8) & 0xFFu);
    b[2] = (unsigned char)((v >> 16) & 0xFFu);
    b[3] = (unsigned char)((v >> 24) & 0xFFu);
    return fwrite(b, 1, 4, f) == 4 ? 0 : -1;
}

static int wr_tag(FILE *f, const char *tag)
{
    return fwrite(tag, 1, 4, f) == 4 ? 0 : -1;
}

static int rd_full(FILE *f, unsigned char *b, size_t n)
{
    return fread(b, 1, n, f) == n ? 0 : -1;
}

static int rd_u16(FILE *f, unsigned *v)
{
    unsigned char b[2];

    if (rd_full(f, b, 2) != 0)
        return -1;
    *v = (unsigned)b[0] | ((unsigned)b[1] << 8);
    return 0;
}

static int rd_u32(FILE *f, unsigned long *v)
{
    unsigned char b[4];

    if (rd_full(f, b, 4) != 0)
        return -1;
    *v = (unsigned long)b[0]
        | ((unsigned long)b[1] << 8)
        | ((unsigned long)b[2] << 16)
        | ((unsigned long)b[3] << 24);
    return 0;
}

static int wr_s16_le(FILE *f, const int16_t *x, size_t n)
{
    size_t i;

    for (i = 0; i < n; i++) {
        unsigned char b[2];
        uint16_t u = (uint16_t)x[i];

        b[0] = (unsigned char)(u & 0xFFu);
        b[1] = (unsigned char)((u >> 8) & 0xFFu);
        if (fwrite(b, 1, 2, f) != 2)
            return -1;
    }
    return 0;
}

static int rd_s16_le(FILE *f, int16_t *x, size_t n)
{
    size_t i;

    for (i = 0; i < n; i++) {
        unsigned char b[2];
        uint16_t u;

        if (rd_full(f, b, 2) != 0)
            return -1;
        u = (uint16_t)b[0] | ((uint16_t)b[1] << 8);
        x[i] = (int16_t)u;
    }
    return 0;
}

static int file_remaining(FILE *f, unsigned long *rem)
{
    long cur;
    long end;

    cur = ftell(f);
    if (cur < 0)
        return -1;
    if (fseek(f, 0, SEEK_END) != 0)
        return -1;
    end = ftell(f);
    if (end < cur || fseek(f, cur, SEEK_SET) != 0)
        return -1;
    *rem = (unsigned long)(end - cur);
    return 0;
}

int eczas_wav_write(const char *path, int32_t sample_rate,
                    const int16_t *x, size_t n)
{
    FILE *f;
    unsigned long data_bytes;
    unsigned long riff_size;
    int rc = -1;

    if (!path || (!x && n > 0))
        return -1;
    if (sample_rate <= 0 || (unsigned long)sample_rate > 0x7FFFFFFFul / 2ul)
        return -1;
    if (n > (0x7FFFFFFFu - 36u) / 2u)
        return -1;

    data_bytes = (unsigned long)n * 2ul;
    riff_size = 36ul + data_bytes;

    f = fopen(path, "wb");
    if (!f)
        return -1;

    if (wr_tag(f, "RIFF") || wr_u32(f, riff_size) || wr_tag(f, "WAVE")
        || wr_tag(f, "fmt ") || wr_u32(f, 16)
        || wr_u16(f, 1) || wr_u16(f, 1)
        || wr_u32(f, (unsigned long)sample_rate)
        || wr_u32(f, (unsigned long)sample_rate * 2ul)
        || wr_u16(f, 2) || wr_u16(f, 16)
        || wr_tag(f, "data") || wr_u32(f, data_bytes)
        || wr_s16_le(f, x, n))
        goto done;

    rc = 0;
done:
    if (fclose(f) != 0)
        rc = -1;
    return rc;
}

int eczas_wav_read(const char *path, int32_t *sample_rate,
                   int16_t **out, size_t *n)
{
    FILE *f;
    unsigned char tag[4];
    unsigned long chunk;
    unsigned audio_format = 0;
    unsigned channels = 0;
    unsigned long rate = 0;
    unsigned bits = 0;
    int have_fmt = 0;
    int16_t *buf = NULL;
    size_t nsamp = 0;
    int rc = -1;

    if (!path || !sample_rate || !out || !n)
        return -1;
    *out = NULL;
    *n = 0;

    f = fopen(path, "rb");
    if (!f)
        return -1;

    if (rd_full(f, tag, 4) || memcmp(tag, "RIFF", 4) != 0)
        goto done;
    if (rd_u32(f, &chunk))
        goto done;
    if (rd_full(f, tag, 4) || memcmp(tag, "WAVE", 4) != 0)
        goto done;

    for (;;) {
        unsigned long sz;
        unsigned long skip;
        unsigned long rem;

        if (rd_full(f, tag, 4) || rd_u32(f, &sz))
            goto done;

        if (memcmp(tag, "fmt ", 4) == 0) {
            unsigned block;
            unsigned long extra;

            if (sz < 16ul || sz > 0x7FFFFFFFul)
                goto done;
            if (rd_u16(f, &audio_format) || rd_u16(f, &channels)
                || rd_u32(f, &rate) || rd_u32(f, &chunk)
                || rd_u16(f, &block) || rd_u16(f, &bits))
                goto done;
            extra = sz - 16ul;
            skip = extra + (sz & 1ul);
            if (skip > 0) {
                if (skip > (unsigned long)LONG_MAX)
                    goto done;
                if (file_remaining(f, &rem) != 0 || skip > rem)
                    goto done;
                if (fseek(f, (long)skip, SEEK_CUR) != 0)
                    goto done;
            }
            have_fmt = 1;
            continue;
        }

        if (memcmp(tag, "data", 4) == 0) {
            if (!have_fmt || audio_format != 1 || channels != 1 || bits != 16)
                goto done;
            if (rate == 0 || rate > 0x7FFFFFFFul)
                goto done;
            if (sz & 1ul)
                goto done;
            if (file_remaining(f, &rem) != 0 || sz > rem)
                goto done;
            if (sz / 2ul > SIZE_MAX / sizeof(int16_t))
                goto done;
            nsamp = (size_t)(sz / 2ul);
            if (nsamp > 0) {
                buf = (int16_t *)malloc(nsamp * sizeof(int16_t));
                if (!buf)
                    goto done;
                if (rd_s16_le(f, buf, nsamp) != 0)
                    goto done;
            }
            *sample_rate = (int32_t)rate;
            *out = buf;
            *n = nsamp;
            buf = NULL;
            rc = 0;
            goto done;
        }

        if (sz > 0x7FFFFFFEul || sz > (unsigned long)LONG_MAX - 1ul)
            goto done;
        skip = sz + (sz & 1ul);
        if (skip > 0) {
            if (file_remaining(f, &rem) != 0 || skip > rem)
                goto done;
            if (fseek(f, (long)skip, SEEK_CUR) != 0)
                goto done;
        }
    }

done:
    free(buf);
    fclose(f);
    return rc;
}

int eczas_raw_write(const char *path, const int16_t *x, size_t n)
{
    FILE *f;
    int rc;

    if (!path || (!x && n > 0))
        return -1;
    f = fopen(path, "wb");
    if (!f)
        return -1;
    rc = wr_s16_le(f, x, n);
    if (fclose(f) != 0)
        rc = -1;
    return rc;
}

int eczas_raw_read(const char *path, int16_t **out, size_t *n)
{
    FILE *f;
    long sz;
    int16_t *buf = NULL;
    size_t nsamp;

    if (!path || !out || !n)
        return -1;
    *out = NULL;
    *n = 0;

    f = fopen(path, "rb");
    if (!f)
        return -1;
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return -1;
    }
    sz = ftell(f);
    if (sz < 0 || (sz & 1L) || fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return -1;
    }
    if ((unsigned long)sz / 2ul > SIZE_MAX / sizeof(int16_t)) {
        fclose(f);
        return -1;
    }
    nsamp = (size_t)sz / 2u;
    if (nsamp > 0) {
        buf = (int16_t *)malloc(nsamp * sizeof(int16_t));
        if (!buf) {
            fclose(f);
            return -1;
        }
        if (rd_s16_le(f, buf, nsamp) != 0) {
            free(buf);
            fclose(f);
            return -1;
        }
    }
    fclose(f);
    *out = buf;
    *n = nsamp;
    return 0;
}
