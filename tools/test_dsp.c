/*
 * Host unit test: fixed 12 kHz IF sincos_tbl (16-sample period) and
 * Cortex-M0 dsp_process (>> 4 shift + int64_t accumulators).
 */
#include <stdio.h>
#include <stdint.h>
#include <stddef.h>
#include <math.h>
#include <stdlib.h>

#define AUDIO_ADC_FREQ       192000
#define AUDIO_SAMPLES_COUNT  48
#define AUDIO_BUFFER_LEN     (AUDIO_SAMPLES_COUNT * 2)
#define FREQUENCY_OFFSET     12000
typedef int16_t audio_sample_t;

// Include real dsp.c without nanovna.h dependencies
#define NANOVNA_H_STUB
#include "../dsp.c"

static int fails = 0;
static void expect(const char *msg, int ok) {
  printf("  %s %s\n", ok ? "ok  " : "FAIL", msg);
  if (!ok) fails++;
}

int main(void) {
  printf("Unit test: dsp_process (12 kHz fixed table + int64_t acc + >> 4)\n");

  // 1. Verify 16-entry table matches analytic sin/cos across all 48 samples
  int max_err = 0;
  double step = (double)FREQUENCY_OFFSET / (double)AUDIO_ADC_FREQ;
  double w = step / 2.0;
  for (int i = 0; i < AUDIO_SAMPLES_COUNT; i++) {
    int s_ref = (int)(sin(2.0 * M_PI * w) * 32700.0);
    int c_ref = (int)(cos(2.0 * M_PI * w) * 32700.0);
    int s_tbl = sincos_tbl[i & 15][0];
    int c_tbl = sincos_tbl[i & 15][1];
    int es = abs(s_ref - s_tbl), ec = abs(c_ref - c_tbl);
    if (es > max_err) max_err = es;
    if (ec > max_err) max_err = ec;
    w += step;
  }
  printf("  max table error vs double sin/cos: %d LSB\n", max_err);
  expect("16-entry table matches 48-sample 12 kHz IF within 2 LSB", max_err <= 2);

  // 2. Verify complex reflection recovery across amplitudes, phases, and BANDWIDTH_30 (132 frames)
  const double test_phases[] = {0.0, 0.7, 1.5707963, -2.1, 3.0};
  const double test_mags[]   = {0.01, 0.25, 0.85, 1.0};
  double worst_err = 0.0;
  for (size_t pm = 0; pm < sizeof(test_mags) / sizeof(test_mags[0]); pm++) {
    for (size_t pp = 0; pp < sizeof(test_phases) / sizeof(test_phases[0]); pp++) {
      double mag = test_mags[pm], dphi = test_phases[pp];
      double ref_phi = 0.37;
      audio_sample_t buf[AUDIO_BUFFER_LEN];
      for (int i = 0; i < AUDIO_SAMPLES_COUNT; i++) {
        double ang = 2.0 * M_PI * ((i + 0.5) * step);
        buf[2 * i + 0] = (int16_t)llround(30000.0 * sin(ang + ref_phi));
        buf[2 * i + 1] = (int16_t)llround(30000.0 * mag * sin(ang + ref_phi + dphi));
      }
      reset_dsp_accumerator();
      for (int iter = 0; iter < 132; iter++)  // BANDWIDTH_30
        dsp_process(buf, AUDIO_BUFFER_LEN);
      float g[2];
      calculate_gamma(g);
      double exp_re = mag * cos(dphi);
      double exp_im = -mag * sin(dphi);  // NanoVNA convention: (sc*rc + ss*rs)/rr, (ss*rc - sc*rs)/rr
      double err = hypot(g[0] - exp_re, g[1] - exp_im);
      if (err > worst_err) worst_err = err;
    }
  }
  printf("  worst gamma error across 20 cases (132 frames): %.6f\n", worst_err);
  expect("gamma matches analytic within 5e-4 across 132 frames (no int64 overflow)", worst_err < 5e-4);

  // 3. Extreme full-scale saturation check (512 frames max bandwidth)
  audio_sample_t sat[AUDIO_BUFFER_LEN];
  for (int i = 0; i < AUDIO_SAMPLES_COUNT; i++) {
    double ang = 2.0 * M_PI * ((i + 0.5) * step);
    sat[2 * i + 0] = (int16_t)llround(32767.0 * sin(ang));
    sat[2 * i + 1] = (int16_t)llround(32767.0 * cos(ang));
  }
  reset_dsp_accumerator();
  for (int iter = 0; iter < 512; iter++)
    dsp_process(sat, AUDIO_BUFFER_LEN);
  float gs[2];
  calculate_gamma(gs);
  expect("512-frame full-scale quadrature signal gives |gamma - (-j)| < 5e-4",
         fabsf(gs[0]) < 5e-4f && fabsf(gs[1] + 1.0f) < 5e-4f);

  printf("\n%s: %d failure(s)\n", fails ? "FAILED" : "ALL PASSED", fails);
  return fails != 0;
}
