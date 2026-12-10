/*
 * Host unit test: dt_cal_repair_range() stack bitset equivalence.
 */
#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <math.h>

#define SWEEP_POINTS_MAX 101
#define CAL_TYPE_COUNT 5
#define DT_LOG(...) do {} while (0)

static struct {
  uint16_t _cal_sweep_points;
  float _cal_data[CAL_TYPE_COUNT][SWEEP_POINTS_MAX][2];
} current_props;
#define cal_sweep_points current_props._cal_sweep_points

static float dt_med7(float *v, int n) {
  for (int i = 1; i < n; i++)
    for (int j = i; j > 0 && v[j] < v[j - 1]; j--) { float t = v[j]; v[j] = v[j - 1]; v[j - 1] = t; }
  return v[n / 2];
}

// Reference implementation (original byte array)
static int ref_cal_repair(void) {
  uint8_t bad[SWEEP_POINTS_MAX];
  int n = cal_sweep_points, fixed = 0;
  if (n > SWEEP_POINTS_MAX) n = SWEEP_POINTS_MAX;
  for (int k = 0; k < 3; k++) {
    float (*x)[2] = current_props._cal_data[k];
    for (int i = 0; i < n; i++) {
      float re[7], im[7];
      int lo = i - 3 < 0 ? 0 : i - 3, hi = i + 4 > n ? n : i + 4, m = 0;
      for (int j = lo; j < hi; j++, m++) { re[m] = x[j][0]; im[m] = x[j][1]; }
      float dr = x[i][0] - dt_med7(re, m), di = x[i][1] - dt_med7(im, m);
      bad[i] = dr * dr + di * di > 0.01f;
    }
    for (int i = 0; i < n; i++) {
      if (!bad[i]) continue;
      int a = i - 1, b = i + 1;
      while (a >= 0 && bad[a]) a--;
      while (b < n && bad[b]) b++;
      for (int c = 0; c < 2; c++) {
        float v;
        if (a < 0 && b >= n) v = x[i][c];
        else if (a < 0) v = x[b][c];
        else if (b >= n) v = x[a][c];
        else { float t = (float)(i - a) / (float)(b - a); v = x[a][c] * (1.0f - t) + x[b][c] * t; }
        x[i][c] = v;
      }
      fixed++;
    }
  }
  return fixed;
}

#define DT_BAD_GET(b, i) (((b)[(i) >> 3] >> ((i) & 7)) & 1)
#define DT_BAD_SET(b, i) ((b)[(i) >> 3] |= (uint8_t)(1u << ((i) & 7)))

static int bitset_cal_repair_range(int k_first, int k_last) {
  uint8_t bad[(SWEEP_POINTS_MAX + 7) / 8];
  int n = cal_sweep_points, fixed = 0;
  if (n > SWEEP_POINTS_MAX) n = SWEEP_POINTS_MAX;
  for (int k = k_first; k <= k_last; k++) {
    float (*x)[2] = current_props._cal_data[k];
    memset(bad, 0, sizeof bad);
    for (int i = 0; i < n; i++) {
      float re[7], im[7];
      int lo = i - 3 < 0 ? 0 : i - 3, hi = i + 4 > n ? n : i + 4, m = 0;
      for (int j = lo; j < hi; j++, m++) { re[m] = x[j][0]; im[m] = x[j][1]; }
      float dr = x[i][0] - dt_med7(re, m), di = x[i][1] - dt_med7(im, m);
      if (dr * dr + di * di > 0.01f) DT_BAD_SET(bad, i);
    }
    for (int i = 0; i < n; i++) {
      if (!DT_BAD_GET(bad, i)) continue;
      int a = i - 1, b = i + 1;
      while (a >= 0 && DT_BAD_GET(bad, a)) a--;
      while (b < n && DT_BAD_GET(bad, b)) b++;
      for (int c = 0; c < 2; c++) {
        float v;
        if (a < 0 && b >= n) v = x[i][c];
        else if (a < 0) v = x[b][c];
        else if (b >= n) v = x[a][c];
        else { float t = (float)(i - a) / (float)(b - a); v = x[a][c] * (1.0f - t) + x[b][c] * t; }
        x[i][c] = v;
      }
      fixed++;
    }
  }
  return fixed;
}

static void fill_test_data(void) {
  cal_sweep_points = SWEEP_POINTS_MAX;
  for (int k = 0; k < CAL_TYPE_COUNT; k++)
    for (int i = 0; i < SWEEP_POINTS_MAX; i++) {
      current_props._cal_data[k][i][0] = 0.01f * i + 0.1f * k;
      current_props._cal_data[k][i][1] = -0.005f * i;
    }
  // Inject edge, single, double-adjacent, and high-index (>64) spikes
  current_props._cal_data[0][0][0] += 0.5f;
  current_props._cal_data[0][31][1] -= 0.4f;
  current_props._cal_data[1][63][0] += 0.6f;
  current_props._cal_data[1][64][0] += 0.7f;
  current_props._cal_data[2][100][1] += 0.8f;
  current_props._cal_data[3][50][0] += 0.9f;  // CAL_THRU spike (only repaired when k_last >= 3)
}

int main(void) {
  int fails = 0;
  printf("Unit test: dt_cal_repair_range stack bitset\n");

  fill_test_data();
  int f_ref = ref_cal_repair();
  float expected[CAL_TYPE_COUNT][SWEEP_POINTS_MAX][2];
  memcpy(expected, current_props._cal_data, sizeof expected);

  fill_test_data();
  int f_bit = bitset_cal_repair_range(0, 2);
  int match = (f_ref == f_bit) && (memcmp(expected, current_props._cal_data, sizeof expected) == 0);
  printf("  %s bitset (0..2) matches reference byte-for-byte (fixed=%d)\n", match ? "ok  " : "FAIL", f_bit);
  if (!match) fails++;

  int f_thru = bitset_cal_repair_range(3, 3);
  int ok_thru = (f_thru == 1) && fabsf(current_props._cal_data[3][50][0] - (0.5f + 0.3f)) < 1e-4f;
  printf("  %s range (3..3) repairs CAL_THRU spike cleanly (fixed=%d)\n", ok_thru ? "ok  " : "FAIL", f_thru);
  if (!ok_thru) fails++;

  printf("\n%s: %d failure(s)\n", fails ? "FAILED" : "ALL PASSED", fails);
  return fails != 0;
}
