#ifndef ECZAS_RS_H
#define ECZAS_RS_H

#include <stdint.h>

/* RS(15,9) over GF(16), primitive polynomial x^4+x+1, primitive element
 * alpha = 2. On-air nibble order c[0..14]:
 *
 *   sum_k c[k] * alpha^(i*k) = 0  for i = 1..6
 *
 * eczas_rs_encode writes the six parity nibbles c[9..14] for data c[0..8].
 * eczas_rs_decode corrects cw in place. It returns the number of corrected
 * symbols (0..3), or -1 when the word is not within distance 3 of a codeword.
 * No heap allocation.
 */
void eczas_rs_encode(const uint8_t data[9], uint8_t parity[6]);
int eczas_rs_decode(uint8_t cw[15]);

#endif
