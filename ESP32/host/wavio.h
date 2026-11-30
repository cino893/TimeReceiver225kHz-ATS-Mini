#ifndef ECZAS_HOST_WAVIO_H
#define ECZAS_HOST_WAVIO_H

#include <stddef.h>
#include <stdint.h>

/* PCM16 mono WAV and raw little-endian int16.
 * Read sample values are host int16 and match what was written
 * (bit-identical on roundtrip). *out is malloc'd; caller frees it.
 * Returns 0 on success, -1 on error.
 */

int eczas_wav_write(const char *path, int32_t sample_rate,
                    const int16_t *x, size_t n);
int eczas_wav_read(const char *path, int32_t *sample_rate,
                   int16_t **out, size_t *n);

int eczas_raw_write(const char *path, const int16_t *x, size_t n);
int eczas_raw_read(const char *path, int16_t **out, size_t *n);

#endif
