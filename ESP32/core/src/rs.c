#include "eczas/rs.h"

/* Reed-Solomon RS(15,9) written from the field and syndrome definition.
 * No code is taken from the reference decoders.
 *
 * A codeword c[0..14] satisfies
 *   sum_k c[k] * alpha^(i*k) = 0 for i = 1..6.
 * Data sits in c[0..8]; parity in c[9..14]. The parity symbols are the
 * unique solution of that Vandermonde system. The decoder is
 * Berlekamp-Massey, Chien search and Forney, and it rejects a word unless
 * the corrected syndromes are zero.
 */

static const uint8_t gf_exp[30] = {
    1, 2, 4, 8, 3, 6, 12, 11, 5, 10, 7, 14, 15, 13, 9,
    1, 2, 4, 8, 3, 6, 12, 11, 5, 10, 7, 14, 15, 13, 9
};

static const uint8_t gf_log[16] = {
    0,
    0,  /* 1 */
    1,  /* 2 */
    4,  /* 3 */
    2,  /* 4 */
    8,  /* 5 */
    5,  /* 6 */
    10, /* 7 */
    3,  /* 8 */
    14, /* 9 */
    9,  /* 10 */
    7,  /* 11 */
    6,  /* 12 */
    13, /* 13 */
    11, /* 14 */
    12  /* 15 */
};

static uint8_t gf_mul(uint8_t a, uint8_t b)
{
    if (a == 0 || b == 0)
        return 0;
    return gf_exp[gf_log[a] + gf_log[b]];
}

static uint8_t gf_inv(uint8_t a)
{
    return gf_exp[15 - gf_log[a]];
}

static void syndromes(const uint8_t cw[15], uint8_t s[7])
{
    int i;

    s[0] = 0;
    for (i = 1; i <= 6; i++) {
        uint8_t acc = 0;
        int k;
        for (k = 0; k < 15; k++) {
            if (cw[k])
                acc ^= gf_mul(cw[k], gf_exp[(i * k) % 15]);
        }
        s[i] = acc;
    }
}

static int syndromes_clear(const uint8_t s[7])
{
    int i;
    for (i = 1; i <= 6; i++) {
        if (s[i] != 0)
            return 0;
    }
    return 1;
}

/* Lambda(x) = product (1 - X_j x), constant term 1. Degree is *deg. */
static void berlekamp_massey(const uint8_t s[7], uint8_t lambda[7], int *deg)
{
    uint8_t C[7] = {1, 0, 0, 0, 0, 0, 0};
    uint8_t B[7] = {1, 0, 0, 0, 0, 0, 0};
    int L = 0;
    int m = 1;
    uint8_t b = 1;
    int n;

    for (n = 0; n < 6; n++) {
        uint8_t delta = 0;
        int i;

        for (i = 0; i <= L; i++)
            delta ^= gf_mul(C[i], s[n + 1 - i]);

        if (delta == 0) {
            m++;
        } else if (2 * L <= n) {
            uint8_t T[7];
            uint8_t scale;
            int t;

            for (t = 0; t < 7; t++)
                T[t] = C[t];
            scale = gf_mul(delta, gf_inv(b));
            for (i = 0; i < 7 - m; i++)
                C[i + m] ^= gf_mul(scale, B[i]);
            L = n + 1 - L;
            for (t = 0; t < 7; t++)
                B[t] = T[t];
            b = delta;
            m = 1;
        } else {
            uint8_t scale = gf_mul(delta, gf_inv(b));
            for (i = 0; i < 7 - m; i++)
                C[i + m] ^= gf_mul(scale, B[i]);
            m++;
        }
    }

    for (n = 0; n < 7; n++)
        lambda[n] = C[n];
    *deg = L;
}

/* Correct tmp in place. Symbols are already masked to 4 bits. */
static int rs_fix(uint8_t cw[15])
{
    uint8_t s[7];
    uint8_t lambda[7];
    uint8_t omega[6];
    int pos[3];
    int L;
    int npos;
    int k;
    int i;

    syndromes(cw, s);
    if (syndromes_clear(s))
        return 0;

    berlekamp_massey(s, lambda, &L);
    if (L <= 0 || L > 3)
        return -1;

    npos = 0;
    for (k = 0; k < 15; k++) {
        uint8_t xinv = (k == 0) ? 1 : gf_exp[15 - k];
        uint8_t acc = 0;
        uint8_t xp = 1;

        for (i = 0; i <= L; i++) {
            acc ^= gf_mul(lambda[i], xp);
            xp = gf_mul(xp, xinv);
        }
        if (acc == 0) {
            if (npos >= 3)
                return -1;
            pos[npos++] = k;
        }
    }
    if (npos != L)
        return -1;

    for (i = 0; i < 6; i++) {
        uint8_t acc = 0;
        int lim = i + 1;
        int j;
        if (lim > L + 1)
            lim = L + 1;
        for (j = 0; j < lim; j++)
            acc ^= gf_mul(lambda[j], s[i + 1 - j]);
        omega[i] = acc;
    }

    for (i = 0; i < npos; i++) {
        uint8_t xinv = (pos[i] == 0) ? 1 : gf_exp[15 - pos[i]];
        uint8_t acc = 0;
        uint8_t xp = 1;
        uint8_t der = 0;
        uint8_t xx = 1;
        uint8_t err;
        int t;

        for (t = 0; t < 6; t++) {
            acc ^= gf_mul(omega[t], xp);
            xp = gf_mul(xp, xinv);
        }
        for (t = 1; t <= L; t += 2) {
            der ^= gf_mul(lambda[t], xx);
            xx = gf_mul(xx, gf_mul(xinv, xinv));
        }
        if (der == 0)
            return -1;
        err = gf_mul(acc, gf_inv(der));
        if (err == 0)
            return -1;
        cw[pos[i]] ^= err;
    }

    syndromes(cw, s);
    if (!syndromes_clear(s))
        return -1;
    return npos;
}

void eczas_rs_encode(const uint8_t data[9], uint8_t parity[6])
{
    uint8_t d[9];
    uint8_t M[6][7];
    int i;

    for (i = 0; i < 9; i++)
        d[i] = (uint8_t)(data[i] & 0x0F);

    for (i = 0; i < 6; i++) {
        int ii = i + 1;
        uint8_t acc = 0;
        int k;
        int j;

        for (k = 0; k < 9; k++) {
            if (d[k])
                acc ^= gf_mul(d[k], gf_exp[(ii * k) % 15]);
        }
        M[i][6] = acc;
        for (j = 0; j < 6; j++)
            M[i][j] = gf_exp[(ii * (9 + j)) % 15];
    }

    for (i = 0; i < 6; i++) {
        int piv = -1;
        int r;
        int c;
        uint8_t inv;
        int col = i;

        for (r = col; r < 6; r++) {
            if (M[r][col] != 0) {
                piv = r;
                break;
            }
        }
        if (piv < 0) {
            for (c = 0; c < 6; c++)
                parity[c] = 0;
            return;
        }
        if (piv != col) {
            for (c = 0; c < 7; c++) {
                uint8_t tmp = M[col][c];
                M[col][c] = M[piv][c];
                M[piv][c] = tmp;
            }
        }
        inv = gf_inv(M[col][col]);
        for (c = 0; c < 7; c++)
            M[col][c] = gf_mul(M[col][c], inv);
        for (r = 0; r < 6; r++) {
            uint8_t f;
            if (r == col || M[r][col] == 0)
                continue;
            f = M[r][col];
            for (c = 0; c < 7; c++)
                M[r][c] ^= gf_mul(f, M[col][c]);
        }
    }

    for (i = 0; i < 6; i++)
        parity[i] = M[i][6];
}

int eczas_rs_decode(uint8_t cw[15])
{
    uint8_t tmp[15];
    int nerr;
    int i;

    for (i = 0; i < 15; i++)
        tmp[i] = (uint8_t)(cw[i] & 0x0F);
    nerr = rs_fix(tmp);
    if (nerr >= 0) {
        for (i = 0; i < 15; i++)
            cw[i] = tmp[i];
    }
    return nerr;
}
