#include "check.h"
#include "synth.h"
#include "wavio.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void make_tmp_path(char *buf, size_t cap, const char *ext)
{
    static unsigned seq;
    const char *dir = getenv("TMPDIR");

    if (!dir || !*dir)
        dir = ".";
    seq++;
    snprintf(buf, cap, "%s/eczas_t02_%lu_%u%s",
             dir, (unsigned long)(uintptr_t)&seq, seq, ext);
}

static void put_u16_le(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)(v & 0xFFu);
    p[1] = (unsigned char)((v >> 8) & 0xFFu);
}

static void put_u32_le(unsigned char *p, unsigned long v)
{
    p[0] = (unsigned char)(v & 0xFFu);
    p[1] = (unsigned char)((v >> 8) & 0xFFu);
    p[2] = (unsigned char)((v >> 16) & 0xFFu);
    p[3] = (unsigned char)((v >> 24) & 0xFFu);
}

static int write_raw_file(const char *path, const unsigned char *buf, size_t n)
{
    FILE *f = fopen(path, "wb");
    int ok;

    if (!f)
        return -1;
    ok = (n == 0 || fwrite(buf, 1, n, f) == n);
    if (fclose(f) != 0)
        ok = 0;
    return ok ? 0 : -1;
}

static void expect_read_fail(const unsigned char *buf, size_t len)
{
    char path[256];
    int32_t rate = 12345;
    int16_t *y = NULL;
    size_t ny = 99;

    make_tmp_path(path, sizeof path, ".wav");
    CHECK_EQ_INT(write_raw_file(path, buf, len), 0);
    CHECK_EQ_INT(eczas_wav_read(path, &rate, &y, &ny), -1);
    CHECK(y == NULL);
    CHECK_EQ_INT(ny, 0);
    free(y);
    remove(path);
}

static void make_base_wav(unsigned char out[48], unsigned audio_fmt,
                          unsigned channels, unsigned long rate,
                          unsigned bits, unsigned long data_sz)
{
    memcpy(out + 0, "RIFF", 4);
    put_u32_le(out + 4, 36ul + data_sz);
    memcpy(out + 8, "WAVE", 4);
    memcpy(out + 12, "fmt ", 4);
    put_u32_le(out + 16, 16ul);
    put_u16_le(out + 20, audio_fmt);
    put_u16_le(out + 22, channels);
    put_u32_le(out + 24, rate);
    put_u32_le(out + 28, rate * channels * (bits / 8u));
    put_u16_le(out + 32, channels * (bits / 8u));
    put_u16_le(out + 34, bits);
    memcpy(out + 36, "data", 4);
    put_u32_le(out + 40, data_sz);
    out[44] = 0x34;
    out[45] = 0x12;
    out[46] = 0xFE;
    out[47] = 0xFF;
}

static void expect_identical(const int16_t *a, const int16_t *b, size_t n)
{
    size_t i;

    for (i = 0; i < n; i++) {
        if (a[i] != b[i]) {
            fprintf(stderr, "sample %zu: %d != %d\n", i, (int)a[i], (int)b[i]);
            CHECK(0);
            return;
        }
    }
    CHECK(1);
}

static void roundtrip_buf(const int16_t *x, size_t n, int32_t rate)
{
    char wav_path[256];
    char raw_path[256];
    int16_t *y = NULL;
    size_t ny = 0;
    int32_t got_rate = 0;

    make_tmp_path(wav_path, sizeof wav_path, ".wav");
    make_tmp_path(raw_path, sizeof raw_path, ".s16");

    CHECK_EQ_INT(eczas_wav_write(wav_path, rate, x, n), 0);
    CHECK_EQ_INT(eczas_wav_read(wav_path, &got_rate, &y, &ny), 0);
    CHECK_EQ_INT(got_rate, rate);
    CHECK_EQ_INT(ny, n);
    if (y && ny == n)
        expect_identical(x, y, n);
    free(y);
    y = NULL;

    CHECK_EQ_INT(eczas_raw_write(raw_path, x, n), 0);
    CHECK_EQ_INT(eczas_raw_read(raw_path, &y, &ny), 0);
    CHECK_EQ_INT(ny, n);
    if (y && ny == n)
        expect_identical(x, y, n);
    free(y);
    remove(wav_path);
    remove(raw_path);
}

static void test_malformed_and_chunks(void)
{
    unsigned char buf[48];
    char path[256];

    /* Truncated header */
    memcpy(buf, "RIFF\x24\x00\x00\x00WA", 10);
    expect_read_fail(buf, 10);

    /* Wrong RIFF magic */
    make_base_wav(buf, 1, 1, 8000, 16, 4);
    memcpy(buf, "RIFX", 4);
    expect_read_fail(buf, 48);

    /* Wrong WAVE magic */
    make_base_wav(buf, 1, 1, 8000, 16, 4);
    memcpy(buf + 8, "WXYZ", 4);
    expect_read_fail(buf, 48);

    /* Non-PCM format */
    make_base_wav(buf, 3, 1, 8000, 16, 4);
    expect_read_fail(buf, 48);

    /* Stereo */
    make_base_wav(buf, 1, 2, 8000, 16, 4);
    expect_read_fail(buf, 48);

    /* 8-bit */
    make_base_wav(buf, 1, 1, 8000, 8, 4);
    expect_read_fail(buf, 48);

    /* Odd data byte length */
    make_base_wav(buf, 1, 1, 8000, 16, 3);
    expect_read_fail(buf, 47);

    /* Tiny file with giant data chunk size (must fail before giant malloc) */
    make_base_wav(buf, 1, 1, 8000, 16, 0x7FFFFFFEul);
    expect_read_fail(buf, 48);

    /* Unknown chunk with sz == 0xFFFFFFFFu (wraparound guard) */
    {
        unsigned char wrap[20];
        memcpy(wrap + 0, "RIFF", 4);
        put_u32_le(wrap + 4, 12ul);
        memcpy(wrap + 8, "WAVE", 4);
        memcpy(wrap + 12, "JUNK", 4);
        put_u32_le(wrap + 16, 0xFFFFFFFFul);
        expect_read_fail(wrap, sizeof wrap);
    }

    /* Unknown chunk seeking past EOF */
    {
        unsigned char past[20];
        memcpy(past + 0, "RIFF", 4);
        put_u32_le(past + 4, 12ul);
        memcpy(past + 8, "WAVE", 4);
        memcpy(past + 12, "JUNK", 4);
        put_u32_le(past + 16, 100000ul);
        expect_read_fail(past, sizeof past);
    }

    /* Oversized fmt chunk (sz == 0xFFFFFFFFu) */
    {
        unsigned char bigfmt[36];
        memcpy(bigfmt + 0, "RIFF", 4);
        put_u32_le(bigfmt + 4, 28ul);
        memcpy(bigfmt + 8, "WAVE", 4);
        memcpy(bigfmt + 12, "fmt ", 4);
        put_u32_le(bigfmt + 16, 0xFFFFFFFFul);
        memset(bigfmt + 20, 0, 16);
        expect_read_fail(bigfmt, sizeof bigfmt);
    }

    /* Valid WAV with odd-sized JUNK chunk (5 payload bytes + 1 pad byte) before data */
    {
        static const int16_t want[4] = { 0, 1234, -5678, -32768 };
        unsigned char junkwav[12 + 24 + (8 + 6) + (8 + 8)];
        int32_t rate = 0;
        int16_t *y = NULL;
        size_t ny = 0;
        size_t pos = 0;
        size_t i;

        memcpy(junkwav + pos, "RIFF", 4); pos += 4;
        put_u32_le(junkwav + pos, (unsigned long)(sizeof junkwav - 8)); pos += 4;
        memcpy(junkwav + pos, "WAVE", 4); pos += 4;

        memcpy(junkwav + pos, "fmt ", 4); pos += 4;
        put_u32_le(junkwav + pos, 16ul); pos += 4;
        put_u16_le(junkwav + pos, 1); pos += 2;
        put_u16_le(junkwav + pos, 1); pos += 2;
        put_u32_le(junkwav + pos, 16000ul); pos += 4;
        put_u32_le(junkwav + pos, 32000ul); pos += 4;
        put_u16_le(junkwav + pos, 2); pos += 2;
        put_u16_le(junkwav + pos, 16); pos += 2;

        memcpy(junkwav + pos, "JUNK", 4); pos += 4;
        put_u32_le(junkwav + pos, 5ul); pos += 4;
        memcpy(junkwav + pos, "abcde\0", 6); pos += 6;

        memcpy(junkwav + pos, "data", 4); pos += 4;
        put_u32_le(junkwav + pos, 8ul); pos += 4;
        for (i = 0; i < 4; i++) {
            put_u16_le(junkwav + pos, (uint16_t)want[i]);
            pos += 2;
        }

        make_tmp_path(path, sizeof path, ".wav");
        CHECK_EQ_INT(write_raw_file(path, junkwav, sizeof junkwav), 0);
        CHECK_EQ_INT(eczas_wav_read(path, &rate, &y, &ny), 0);
        CHECK_EQ_INT(rate, 16000);
        CHECK_EQ_INT(ny, 4);
        if (y && ny == 4)
            expect_identical(want, y, 4);
        free(y);
        remove(path);
    }

    /* 0-sample WAV round-trip (both NULL and non-NULL x) */
    {
        static const int16_t dummy = 7;
        int32_t rate = 0;
        int16_t *y = NULL;
        size_t ny = 99;

        make_tmp_path(path, sizeof path, ".wav");
        CHECK_EQ_INT(eczas_wav_write(path, 8000, NULL, 0), 0);
        CHECK_EQ_INT(eczas_wav_read(path, &rate, &y, &ny), 0);
        CHECK_EQ_INT(rate, 8000);
        CHECK_EQ_INT(ny, 0);
        free(y);
        y = NULL;
        remove(path);

        CHECK_EQ_INT(eczas_wav_write(path, 40000, &dummy, 0), 0);
        CHECK_EQ_INT(eczas_wav_read(path, &rate, &y, &ny), 0);
        CHECK_EQ_INT(rate, 40000);
        CHECK_EQ_INT(ny, 0);
        free(y);
        remove(path);
    }

    /* Invalid write arguments: bad sample_rate / overflow / NULL data with n > 0 */
    {
        static const int16_t s = 1;
        make_tmp_path(path, sizeof path, ".wav");
        CHECK_EQ_INT(eczas_wav_write(NULL, 8000, &s, 1), -1);
        CHECK_EQ_INT(eczas_wav_write(path, 8000, NULL, 1), -1);
        CHECK_EQ_INT(eczas_wav_write(path, 0, &s, 1), -1);
        CHECK_EQ_INT(eczas_wav_write(path, -8000, &s, 1), -1);
        CHECK_EQ_INT(eczas_wav_write(path, 0x40000000, &s, 1), -1);
        CHECK_EQ_INT(eczas_wav_write(path, 0x7FFFFFFF, &s, 1), -1);
        remove(path);
    }
}

int main(void)
{
    static const int16_t edges[] = {
        0, 1, -1, 32767, -32768, 1234, -2222, 42
    };
    int16_t pattern[1000];
    eczas_synth_config_t cfg;
    eczas_truth_t tr;
    int16_t *pcm = NULL;
    size_t n = 0;
    size_t i;

    roundtrip_buf(edges, sizeof edges / sizeof edges[0], 8000);

    for (i = 0; i < 1000; i++)
        pattern[i] = (int16_t)((int)(i * 17) - 8000);
    roundtrip_buf(pattern, 1000, 48000);

    eczas_truth_init(&tr);
    eczas_synth_config_init(&cfg);
    cfg.duration_s = 0.25;
    cfg.slots = ECZAS_SLOT_NONE;
    cfg.seed = 3;
    CHECK_EQ_INT(eczas_synth_render(&cfg, &pcm, &n, &tr), 0);
    CHECK(pcm != NULL);
    if (pcm)
        roundtrip_buf(pcm, n, 8000);

    free(pcm);
    eczas_truth_free(&tr);

    test_malformed_and_chunks();
    return check_summary("wav_roundtrip");
}
