#ifndef ECZAS_FRAME_H
#define ECZAS_FRAME_H

#include <stdint.h>

/* POSIX seconds of 2000-01-01 00:00:00 UTC. t = ECZAS_UNIX_EPOCH + 3*n3. */
#define ECZAS_UNIX_EPOCH 946684800LL

typedef struct eczas_time_fields {
    uint32_t n3;             /* S0..S29, S0 is the MSB; periods of 3 s */
    uint8_t tz;              /* TZ0 + 2*TZ1, hours 0..3 */
    uint8_t ls;              /* leap-second announcement */
    uint8_t lss;             /* 0 = insert, 1 = delete */
    uint8_t tzc;             /* local-time change next Sunday 01:00 UTC */
    uint8_t sk;              /* SK0 + 2*SK1, transmitter state 0..3 */
} eczas_time_fields_t;

typedef enum eczas_frame_status {
    ECZAS_FRAME_OK = 0,
    ECZAS_FRAME_OK_RS,
    ECZAS_FRAME_OK_SK1,
    ECZAS_FRAME_NOT_TIME,
    ECZAS_FRAME_BAD_STATIC,
    ECZAS_FRAME_BAD_RS,
    ECZAS_FRAME_BAD_CRC
} eczas_frame_status_t;

/* XOR of bytes 3..7 with 0A 47 55 4D 2B. The same call descrambles. */
void eczas_scramble(uint8_t b[5]);

/* Bytes 0..7, unscrambled: sync, marker 0x60, entry 101, fields. */
void eczas_pack_fields(const eczas_time_fields_t *f, uint8_t clear[8]);
void eczas_unpack_fields(const uint8_t clear[8], eczas_time_fields_t *f);

/* Nine data nibbles (bits 27..62) plus six parity nibbles (bytes 8..10).
 * Bits 24..26 and SK1 (bit 63) are not part of the codeword.
 * insert keeps those two fields from the frame and writes the codeword back.
 */
void eczas_frame_extract_cw(const uint8_t frame[12], uint8_t cw[15]);
void eczas_frame_insert_cw(uint8_t frame[12], const uint8_t cw[15]);

/* On-air 12 bytes: pack, scramble, RS, CRC-8 over scrambled bytes 3..7. */
void eczas_frame_encode(const eczas_time_fields_t *f, uint8_t out[12]);

/* Decode order: sync 0x5555 and marker 0x60, else NOT_TIME; bits 24..26
 * must be 101, else BAD_STATIC; RS on the scrambled on-air nibbles, else
 * BAD_RS; CRC over scrambled bytes 3..7 after RS, and if that fails flip
 * SK1 and retry (OK_SK1 or BAD_CRC); then descramble and unpack.
 * out receives the corrected on-air bytes (still scrambled). fields is
 * written only for OK, OK_RS and OK_SK1. rs_nerr may be NULL.
 */
eczas_frame_status_t eczas_frame_decode(const uint8_t in[12], uint8_t out[12],
                                        eczas_time_fields_t *fields, int *rs_nerr);

int64_t eczas_fields_to_unix(const eczas_time_fields_t *f);

#endif
