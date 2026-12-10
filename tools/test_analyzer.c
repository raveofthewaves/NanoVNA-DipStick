/*
 * Host differential unit test:
 * - dt_analyze() using |G|^2 scan & 2:1 BW vs original swr()-loop reference
 * - dt_coaxtest_z0() using |Z|^2 identity vs original dt_g2z() reference
 * - Counts vna_sqrtf() calls to verify the CPU optimization.
 *
 * Run through tools/host_tests.sh.
 */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <math.h>
#include <complex.h>

typedef uint32_t freq_t;
#define SWEEP_POINTS_MAX 101
#define SWEEP_POINTS_MIN 21
#define SAVEAREA_MAX 5
#define TRACES_MAX 4
#define VNA_PI 3.14159265358979323846f
#define INFINITY_F INFINITY
#define vna_isinff(x) isinf(x)
#define vna_fabsf(x) fabsf(x)
#define vna_atan2f(y, x) atan2f(y, x)
#define vna_log10f_x_10(x) (10.0f * log10f(x))
#define __DT_ANALYZER__
#define CALSTAT_APPLY 0x100
#define CAL_LOAD 0
#define CAL_OPEN 1
#define CAL_SHORT 2
#define CAL_THRU 3
#define CAL_ISOLN 4
#define CAL_TYPE_COUNT 5
#define MEASURE_DT_ANALYZER 7
#define DT_BAND_COUNT 24
#define DT_FLAG_Z75 0x08
static unsigned test_flags;                 // DT_FLAG_Z75 selects the 75 ohm reference
#define DT_CFG_FLAGS_RAW (test_flags)
#define DT_CABLE_VALID  0x01
#define DT_CABLE_SHORT  0x02
#define DT_CABLE_LOADED 0x04
#define DT_CABLE_ALIAS  0x08
#define DT_LOG(...) ((void)0)
enum { ST_START, ST_STOP, ST_CENTER, ST_SPAN, ST_CW };
// Antenna Check MODE targets and ITU regions (as in nanovna.h)
enum { DT_MODE_BAND = 0, DT_MODE_CW, DT_MODE_DIGI, DT_MODE_SSB, DT_MODE_AM, DT_MODE_FM, DT_MODE_COUNT };
enum { DT_ITU_R1 = 1, DT_ITU_R2 = 2, DT_ITU_R3 = 3 };
void dt_mode_apply(void);
enum { TRC_SWR = 6 };

typedef struct { freq_t lo, hi; const char *name; } dt_band_t;
typedef struct {
  uint8_t flags, stamp;
  float swr, r, x;
  freq_t f_dip, bw_lo, bw_hi;
} dt_result_t;
typedef struct {
  uint8_t flags;
  float delay, loss_lo, loss_hi;
  freq_t f_lo, f_hi;
} dt_cable_t;
typedef struct {
  freq_t _cal_frequency0, _cal_frequency1;
  uint16_t _cal_status;
  float _cal_data[CAL_TYPE_COUNT][SWEEP_POINTS_MAX][2];
} properties_t;
typedef struct { bool enabled; } trace_t;

static int sqrt_calls = 0;
static float vna_sqrtf(float x) { sqrt_calls++; return sqrtf(x); }

static float measured[2][SWEEP_POINTS_MAX][2];
static uint16_t sweep_points = 101, cal_sweep_points = 101;
static freq_t frequency0 = 14000000, frequency1 = 14350000;
static freq_t cal_frequency0 = 1500000, cal_frequency1 = 31000000;
static trace_t trace[TRACES_MAX];
static properties_t slots[SAVEAREA_MAX], current_props;

static freq_t getFrequency(uint16_t i) {
  return frequency0 + (freq_t)((uint64_t)(frequency1 - frequency0) * i / (sweep_points - 1));
}
static freq_t getFrequencyStep(void) {
  return (frequency1 - frequency0) / (sweep_points - 1);
}
static const properties_t *get_properties(int id) {
  return (id >= 0 && id < SAVEAREA_MAX && (slots[id]._cal_status & CALSTAT_APPLY)) ? &slots[id] : NULL;
}
static void load_properties(int id) {
  cal_frequency0 = slots[id]._cal_frequency0;
  cal_frequency1 = slots[id]._cal_frequency1;
}
static void set_trace_type(int t, int type, int ch) { (void)t; (void)type; (void)ch; }
static void set_trace_enable(int t, bool e) { trace[t].enabled = e; }
static void plot_set_measure_mode(int m) { (void)m; }
static void set_sweep_points(uint16_t n) { sweep_points = n; }
static void set_sweep_frequency(int t, freq_t f) {
  if (t == ST_START) frequency0 = f;
  else if (t == ST_STOP) frequency1 = f;
  else if (t == ST_CW) frequency0 = frequency1 = f;
}

// Same as dt_plot.c: the SWR is of the reflection re-referenced to 50 or 75 ohm
static void dt_rereference(const float *v, float *o);
static float swr(int i, const float *v) {
  (void)i;
  float g[2];
  dt_rereference(v, g);
  float x = vna_sqrtf(g[0] * g[0] + g[1] * g[1]);
  if (x > 0.99f) return INFINITY;
  return (1.0f + x) / (1.0f - x);
}
static float resistance(int i, const float *v) {
  (void)i;
  float dr = 1.0f - v[0], di = -v[1], l = dr * dr + di * di;
  return fabsf(2.0f * 50.0f * dr / l - 50.0f);
}
static float reactance(int i, const float *v) {
  (void)i;
  float dr = 1.0f - v[0], di = -v[1], l = dr * dr + di * di;
  return -2.0f * 50.0f * di / l;
}

// Simulated coax sweep for dt_coaxtest_open / dt_coaxtest_z0
static float sim_z0 = 50.0f, sim_len_m = 15.0f, sim_vf = 0.66f, sim_loss_db_m = 0.05f;
static bool sim_shorted = false;

static void fill_coax_sweep(void) {
  for (int i = 0; i < sweep_points; i++) {
    double f = (double)getFrequency(i);
    double beta_l = 2.0 * M_PI * f * sim_len_m / (299792458.0 * sim_vf);
    double alpha_l = sim_loss_db_m * sim_len_m * sqrt(f / 10e6) / 8.6858896;
    double complex g_l = alpha_l + I * beta_l;
    double complex zin = sim_shorted ? (sim_z0 * ctanh(g_l)) : (sim_z0 / ctanh(g_l));
    double complex gamma = (zin - 50.0) / (zin + 50.0);
    measured[0][i][0] = (float)creal(gamma);
    measured[0][i][1] = (float)cimag(gamma);
  }
}

static void dt_sweep_now(freq_t f0, freq_t f1, uint16_t pts) {
  frequency0 = f0; frequency1 = f1; sweep_points = pts;
  fill_coax_sweep();
}
static void dt_cal_repair_stub(void) {}
#define cal_status (slots[0]._cal_status)

#include "../vna_modules/dt_analyzer.c"

// Reference original dt_analyze (swr()-based loop)
static void ref_analyze(dt_result_t *out) {
  int n = sweep_points, imin = 0;
  float smin = INFINITY, smax = 0.0f;
  for (int i = 0; i < n; i++) {
    float s = dt_swr_at(i);
    if (s < smin) { smin = s; imin = i; }
    if (s > smax) smax = s;
  }
  out->flags = DT_VALID;
  out->stamp = 0;
  out->swr = smin;
  if (vna_isinff(smin)) { out->flags |= DT_OPEN; return; }
  if (smax - smin < DT_FLAT_DELTA) out->flags |= DT_FLAT;
  out->r = resistance(imin, measured[0][imin]);
  out->x = reactance(imin, measured[0][imin]);
  out->f_dip = getFrequency(imin);
  if (imin == 0)          out->flags |= DT_DIP_BELOW;
  else if (imin == n - 1) out->flags |= DT_DIP_ABOVE;
  else {
    float y0 = dt_swr_at(imin - 1), y1 = smin, y2 = dt_swr_at(imin + 1);
    float den = y0 - 2.0f * y1 + y2;
    if (!vna_isinff(y0) && !vna_isinff(y2) && den > 0.0f) {
      float d = 0.5f * (y0 - y2) / den;
      if (d > -0.5f && d < 0.5f)
        out->f_dip = getFrequency(imin) + (int32_t)(d * (float)getFrequencyStep());
    }
  }
  if (smin <= DT_SWR_OK) {
    int l = imin, r = imin;
    out->flags |= DT_BW_VALID;
    while (l > 0     && dt_swr_at(l - 1) <= DT_SWR_OK) l--;
    while (r < n - 1 && dt_swr_at(r + 1) <= DT_SWR_OK) r++;
    if (l == 0)     { out->bw_lo = getFrequency(0);     out->flags |= DT_BW_EDGE_LO; }
    else              out->bw_lo = dt_cross(l, l - 1, DT_SWR_OK);
    if (r == n - 1) { out->bw_hi = getFrequency(n - 1); out->flags |= DT_BW_EDGE_HI; }
    else              out->bw_hi = dt_cross(r, r + 1, DT_SWR_OK);
  }
}

// Reference original dt_coaxtest_z0 (dt_g2z-based)
static void ref_g2z(float gr, float gi, float *zr, float *zi) {
  float dr = 1.0f - gr, d = dr * dr + gi * gi;
  if (d < 1e-9f) d = 1e-9f;
  float nr = 1.0f + gr;
  *zr = 50.0f * (nr * dr - gi * gi) / d;
  *zi = 50.0f * (gi * dr + nr * gi) / d;
}
static float ref_coax_z0_from_buffers(void) {
  int k = 0; float sum = 0;
  for (int i = 0; i < dt_coax_n && i * dt_coax_stride < sweep_points; i++) {
    float or_, oi, sr, si;
    int j = i * dt_coax_stride;
    ref_g2z(dt_open_g[i][0] / 32000.0f, dt_open_g[i][1] / 32000.0f, &or_, &oi);
    ref_g2z(measured[0][j][0], measured[0][j][1], &sr, &si);
    float mo = vna_sqrtf(or_ * or_ + oi * oi), ms = vna_sqrtf(sr * sr + si * si);
    if (mo < 1e-3f || ms < 0.1f * mo || ms > 10.0f * mo) continue;
    sum += vna_sqrtf(mo * ms);
    k++;
  }
  return k >= 5 ? sum / k : 0;
}

static void fill_antenna(freq_t f0, freq_t f1, float f_res, float q, float r0) {
  frequency0 = f0; frequency1 = f1; sweep_points = 101;
  for (int i = 0; i < sweep_points; i++) {
    float f = (float)getFrequency(i);
    float x = q * r0 * (f / f_res - f_res / f);
    float complex z = r0 + I * x;
    float complex g = (z - 50.0f) / (z + 50.0f);
    measured[0][i][0] = crealf(g);
    measured[0][i][1] = cimagf(g);
  }
}

static int check_analyze(const char *name) {
  dt_result_t a, b;
  memset(&a, 0, sizeof a); memset(&b, 0, sizeof b);
  sqrt_calls = 0;
  dt_analyze(&a);
  int fast_sqrts = sqrt_calls;
  sqrt_calls = 0;
  ref_analyze(&b);
  int ref_sqrts = sqrt_calls;
  bool ok = (a.flags == b.flags &&
             ((isinf(a.swr) && isinf(b.swr)) || fabsf(a.swr - b.swr) < 1e-6f) &&
             a.f_dip == b.f_dip && a.bw_lo == b.bw_lo && a.bw_hi == b.bw_hi &&
             fabsf(a.r - b.r) < 1e-5f && fabsf(a.x - b.x) < 1e-5f &&
             fast_sqrts <= 8);
  printf("  %s %-22s flags=0x%02x swr=%.3f dip=%u sqrts=%d (was %d)\n",
         ok ? "ok  " : "FAIL", name, a.flags, a.swr, a.f_dip, fast_sqrts, ref_sqrts);
  if (!ok) {
    fprintf(stderr, "       ref: flags=0x%02x swr=%.3f dip=%u bw=[%u,%u] got bw=[%u,%u]\n",
            b.flags, b.swr, b.f_dip, b.bw_lo, b.bw_hi, a.bw_lo, a.bw_hi);
    return 1;
  }
  return 0;
}

static int analyze_cases(void) {
  int fails = 0;
  fill_antenna(14000000, 14350000, 14175000.0f, 35.0f, 55.0f);
  fails += check_analyze("20m dipole in-band");

  fill_antenna(14000000, 14350000, 13800000.0f, 20.0f, 52.0f);
  fails += check_analyze("dip below band");

  fill_antenna(14000000, 14350000, 14600000.0f, 20.0f, 52.0f);
  fails += check_analyze("dip above band");

  // Flat dummy load (50.5 ohm)
  for (int i = 0; i < 101; i++) { measured[0][i][0] = 0.005f; measured[0][i][1] = 0.0f; }
  fails += check_analyze("flat dummy load");

  // Open / no load
  for (int i = 0; i < 101; i++) { measured[0][i][0] = 0.998f; measured[0][i][1] = 0.0f; }
  fails += check_analyze("open / no load");
  return fails;
}

int main(void) {
  int fails = 0;
  for (int z75 = 0; z75 < 2; z75++) {
    test_flags = z75 ? DT_FLAG_Z75 : 0;
    printf("1. dt_analyze() differential tests, %d ohm reference\n", z75 ? 75 : 50);
    fails += analyze_cases();
    if (z75) {   // a 75 ohm antenna: SWR near 1 only against the 75 ohm reference
      fill_antenna(14000000, 14350000, 14175000.0f, 35.0f, 75.0f);
      fails += check_analyze("75 ohm antenna");
    }
  }
  test_flags = 0;

  printf("2. dt_coaxtest_z0() differential tests\n");
  slots[0]._cal_frequency0 = 1500000; slots[0]._cal_frequency1 = 31000000; slots[0]._cal_status = CALSTAT_APPLY;
  slots[1]._cal_frequency0 = 45000000; slots[1]._cal_frequency1 = 475000000; slots[1]._cal_status = CALSTAT_APPLY;
  const struct { const char *name; float z0, len, vf; } cases[3] = {
    {"RG-58 50 ohm 15m", 50.0f, 15.0f, 0.66f},
    {"RG-6  75 ohm 20m", 75.0f, 20.0f, 0.85f},
    {"Jumper 50 ohm 1m", 50.0f,  1.0f, 0.66f},
  };
  for (int t = 0; t < 3; t++) {
    sim_z0 = cases[t].z0; sim_len_m = cases[t].len; sim_vf = cases[t].vf;
    dt_cable_t c;
    sim_shorted = false;
    dt_coaxtest_open(&c);
    sim_shorted = true;
    sqrt_calls = 0;
    float z_fast = dt_coaxtest_z0(&c);
    int fast_sqrts = sqrt_calls;
    sqrt_calls = 0;
    float z_ref = ref_coax_z0_from_buffers();
    int ref_sqrts = sqrt_calls;
    float err = fabsf(z_fast - z_ref);
    bool ok = (err < 1e-4f && fabsf(z_fast - cases[t].z0) < 0.5f);
    printf("  %s %-18s fast=%.5f ref=%.5f err=%.2e (loop+analyze sqrts=%d, ref_loop=%d)\n",
           ok ? "ok  " : "FAIL", cases[t].name, z_fast, z_ref, err, fast_sqrts, ref_sqrts);
    if (!ok) fails++;
  }

  if (fails) { fprintf(stderr, "FAILED: %d error(s)\n", fails); return 1; }
  printf("ALL PASSED\n");
  return 0;
}
