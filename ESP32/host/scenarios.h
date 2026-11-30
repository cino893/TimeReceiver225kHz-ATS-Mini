#ifndef ECZAS_SCENARIOS_H
#define ECZAS_SCENARIOS_H

#include "synth.h"

#include "eczas/demod.h"
#include "eczas/frame.h"

#include "eczas_app/app.h"
#include "hal_host.h"

#include <stddef.h>
#include <stdint.h>

int cmd_synth(int argc, char **argv);
int cmd_decode(int argc, char **argv);
int cmd_selftest(int argc, char **argv);
int cmd_board(int argc, char **argv);

int eczas_cli_parse_iso(const char *s, int64_t *unix_out);
void eczas_cli_fmt_iso(int64_t unix_sec, char *dst, size_t n);

/* Library defaults, then a time frame in every 3 s slot.
 * AM, DCC, image and AWGN stay off until the matching flag is passed.
 */
void eczas_cli_synth_begin(eczas_synth_config_t *cfg);

/* 1 if argv[*i] was a synth flag (a value, if any, is consumed),
 * 0 if it is not a synth flag, -1 on a bad value (*err set).
 */
int eczas_cli_synth_flag(eczas_synth_config_t *cfg,
                         eczas_synth_err_t **errs, int *nerr,
                         int argc, char **argv, int *i,
                         char *err, size_t err_n);

/* WAV, raw S16LE, or "-" for raw stdin. have_fs selects fs_user over a
 * WAV header. *pcm is malloc'd.
 */
int eczas_load_pcm(const char *path, int fs_user, int have_fs,
                   int16_t **pcm, size_t *n, int *fs,
                   char *err, size_t err_n);

int eczas_demod_collect(const int16_t *pcm, size_t n, int fs, float f_if, int mode,
                        eczas_demod_frame_t **out, int *nout);

typedef void (*eczas_play_fn)(void *user, const eczas_host_evt_t *ev);

/* Run the firmware app on pcm. host is initialised on entry to playback
 * and is always left for the caller to release (a zeroed host is safe).
 * *app_out is malloc'd on success and NULL on failure.
 */
int eczas_play_pcm(const int16_t *pcm, size_t n, double fs, float f_if,
                   const eczas_app_config_t *cfg, int realtime,
                   eczas_play_fn on_evt, void *user,
                   eczas_hal_host_t *host, eczas_app_t **app_out);

const char *eczas_codec_status(eczas_frame_status_t st);

int eczas_selftest_main(int quick);

#endif
