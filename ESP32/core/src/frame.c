#include "eczas/frame.h"

#include "eczas/crc.h"
#include "eczas/rs.h"

#include <string.h>

static const uint8_t SCR[5] = {0x0A, 0x47, 0x55, 0x4D, 0x2B};

void eczas_scramble(uint8_t b[5])
{
    int i;
    for (i = 0; i < 5; i++)
        b[i] = (uint8_t)(b[i] ^ SCR[i]);
}

void eczas_pack_fields(const eczas_time_fields_t *f, uint8_t clear[8])
{
    uint32_t n = f->n3 & 0x3FFFFFFFu;
    uint8_t tz0 = (uint8_t)(f->tz & 1u);
    uint8_t tz1 = (uint8_t)((f->tz >> 1) & 1u);
    uint8_t sk0 = (uint8_t)(f->sk & 1u);
    uint8_t sk1 = (uint8_t)((f->sk >> 1) & 1u);

    clear[0] = 0x55;
    clear[1] = 0x55;
    clear[2] = 0x60;
    clear[3] = (uint8_t)(0xA0u | ((n >> 25) & 0x1Fu));
    clear[4] = (uint8_t)((n >> 17) & 0xFFu);
    clear[5] = (uint8_t)((n >> 9) & 0xFFu);
    clear[6] = (uint8_t)((n >> 1) & 0xFFu);
    clear[7] = (uint8_t)(((n & 1u) << 7)
        | ((uint32_t)tz0 << 6)
        | ((uint32_t)tz1 << 5)
        | ((uint32_t)(f->ls & 1u) << 4)
        | ((uint32_t)(f->lss & 1u) << 3)
        | ((uint32_t)(f->tzc & 1u) << 2)
        | ((uint32_t)sk0 << 1)
        | (uint32_t)sk1);
}

void eczas_unpack_fields(const uint8_t clear[8], eczas_time_fields_t *f)
{
    uint8_t b3 = clear[3];
    uint8_t b4 = clear[4];
    uint8_t b5 = clear[5];
    uint8_t b6 = clear[6];
    uint8_t b7 = clear[7];

    f->n3 = ((uint32_t)(b3 & 0x1Fu) << 25)
        | ((uint32_t)b4 << 17)
        | ((uint32_t)b5 << 9)
        | ((uint32_t)b6 << 1)
        | ((uint32_t)b7 >> 7);
    f->tz = (uint8_t)(((b7 >> 6) & 1u) + 2u * ((b7 >> 5) & 1u));
    f->ls = (uint8_t)((b7 >> 4) & 1u);
    f->lss = (uint8_t)((b7 >> 3) & 1u);
    f->tzc = (uint8_t)((b7 >> 2) & 1u);
    f->sk = (uint8_t)(((b7 >> 1) & 1u) + 2u * (b7 & 1u));
}

void eczas_frame_extract_cw(const uint8_t frame[12], uint8_t cw[15])
{
    uint64_t bits = 0;
    uint64_t payload;
    int i;

    for (i = 0; i < 5; i++)
        bits = (bits << 8) | frame[3 + i];

    payload = (bits >> 1) & ((1ULL << 36) - 1ULL);
    for (i = 0; i < 9; i++)
        cw[i] = (uint8_t)((payload >> (4 * (8 - i))) & 0xF);

    for (i = 0; i < 3; i++) {
        cw[9 + 2 * i] = (uint8_t)((frame[8 + i] >> 4) & 0xF);
        cw[10 + 2 * i] = (uint8_t)(frame[8 + i] & 0xF);
    }
}

void eczas_frame_insert_cw(uint8_t frame[12], const uint8_t cw[15])
{
    uint64_t bits = 0;
    uint64_t entry;
    uint64_t sk1;
    uint64_t payload = 0;
    int i;

    for (i = 0; i < 5; i++)
        bits = (bits << 8) | frame[3 + i];

    entry = (bits >> 37) & 7ULL;
    sk1 = bits & 1ULL;
    for (i = 0; i < 9; i++)
        payload = (payload << 4) | (uint64_t)(cw[i] & 0xF);

    bits = (entry << 37) | (payload << 1) | sk1;
    for (i = 0; i < 5; i++) {
        frame[7 - i] = (uint8_t)(bits & 0xFF);
        bits >>= 8;
    }
    for (i = 0; i < 3; i++) {
        frame[8 + i] = (uint8_t)(((cw[9 + 2 * i] & 0xF) << 4)
            | (cw[10 + 2 * i] & 0xF));
    }
}

int64_t eczas_fields_to_unix(const eczas_time_fields_t *f)
{
    return (int64_t)ECZAS_UNIX_EPOCH + 3 * (int64_t)f->n3;
}

void eczas_frame_encode(const eczas_time_fields_t *f, uint8_t out[12])
{
    uint8_t cw[15];
    uint8_t parity[6];
    int i;

    eczas_pack_fields(f, out);
    out[8] = 0;
    out[9] = 0;
    out[10] = 0;
    out[11] = 0;
    for (i = 0; i < 5; i++)
        out[3 + i] = (uint8_t)(out[3 + i] ^ SCR[i]);

    eczas_frame_extract_cw(out, cw);
    eczas_rs_encode(cw, parity);
    for (i = 0; i < 6; i++)
        cw[9 + i] = parity[i];
    eczas_frame_insert_cw(out, cw);
    out[11] = eczas_crc8(out + 3, 5);
}

static void fill_fields(const uint8_t frame[12], eczas_time_fields_t *fields)
{
    uint8_t clear[8];
    int i;

    if (!fields)
        return;
    memcpy(clear, frame, 8);
    for (i = 0; i < 5; i++)
        clear[3 + i] = (uint8_t)(clear[3 + i] ^ SCR[i]);
    eczas_unpack_fields(clear, fields);
}

eczas_frame_status_t eczas_frame_decode(const uint8_t in[12], uint8_t out[12],
                                        eczas_time_fields_t *fields, int *rs_nerr)
{
    uint8_t cw[15];
    int nerr;

    memcpy(out, in, 12);
    if (rs_nerr)
        *rs_nerr = 0;

    if (in[0] != 0x55 || in[1] != 0x55 || in[2] != 0x60)
        return ECZAS_FRAME_NOT_TIME;
    if ((in[3] & 0xE0) != 0xA0)
        return ECZAS_FRAME_BAD_STATIC;

    eczas_frame_extract_cw(out, cw);
    nerr = eczas_rs_decode(cw);
    if (rs_nerr)
        *rs_nerr = nerr;
    if (nerr < 0)
        return ECZAS_FRAME_BAD_RS;

    eczas_frame_insert_cw(out, cw);

    if (eczas_crc8(out + 3, 5) != out[11]) {
        out[7] = (uint8_t)(out[7] ^ 0x01);
        if (eczas_crc8(out + 3, 5) != out[11]) {
            out[7] = (uint8_t)(out[7] ^ 0x01);
            return ECZAS_FRAME_BAD_CRC;
        }
        fill_fields(out, fields);
        return ECZAS_FRAME_OK_SK1;
    }

    fill_fields(out, fields);
    if (nerr > 0)
        return ECZAS_FRAME_OK_RS;
    return ECZAS_FRAME_OK;
}
