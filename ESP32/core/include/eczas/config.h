#ifndef ECZAS_CONFIG_H
#define ECZAS_CONFIG_H

/* Defaults for the ESP32 receiver. The host may override fs, IF, acquisition
 * span and LPF cutoff per demodulator instance. LPF_HZ is the value chosen
 * from the {40, 50, 60, 80, 100} sweep recorded in NOTES.md.
 */

#define ECZAS_FS_DEFAULT_HZ     40000
#define ECZAS_IF_DEFAULT_HZ     988.70f
#define ECZAS_ACQ_DEFAULT_HZ    60.0f
#define ECZAS_LPF_DEFAULT_HZ    40.0f
#define ECZAS_LPF_TAPS          63
#define ECZAS_BB_HZ             1000
#define ECZAS_DC_FC_HZ          5.0f
#define ECZAS_PLL_BL_HZ         1.0f
#define ECZAS_PLL_ZETA          0.707f
#define ECZAS_DD_BL_HZ          0.3f
#define ECZAS_T0_OFFSET_US      0

#define ECZAS_R_MAX             64
#define ECZAS_PREAMBLE_BITS     16
#define ECZAS_FRAME_BITS        96
#define ECZAS_BIT_MS            20

#endif
