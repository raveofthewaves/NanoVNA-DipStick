/*
 * Host unit test: the fixed 12 kHz IF table in dsp.c equals what the runtime
 * generator (generate_DSP_Table with the firmware's own vna_sincosf) builds,
 * entry for entry. Linked against vna_math.c by tools/host_tests.sh.
 */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>

#define AUDIO_ADC_FREQ       192000
#define AUDIO_SAMPLES_COUNT  48
#define FREQUENCY_OFFSET     12000

void vna_sincosf(float angle, float *s, float *c);

// The table as it is in dsp.c (one IF period: 192 kHz / 12 kHz = 16 samples)
static const int16_t sincos_tbl[16][2] = {
  {  6379, 32071}, { 18167, 27189}, { 27189, 18167}, { 32071,  6379},
  { 32071, -6379}, { 27189,-18167}, { 18167,-27189}, {  6379,-32071},
  { -6379,-32071}, {-18167,-27189}, {-27189,-18167}, {-32071, -6379},
  {-32071,  6379}, {-27189, 18167}, {-18167, 27189}, { -6379, 32071},
};

int main(void) {
  // generate_DSP_Table(offset), as in dsp.c
  float audio_freq = AUDIO_ADC_FREQ;
  float step = FREQUENCY_OFFSET / audio_freq;
  float w = step / 2;
  int differ = 0, worst = 0;
  for (int i = 0; i < AUDIO_SAMPLES_COUNT; i++) {
    float s, c;
    vna_sincosf(w, &s, &c);
    int16_t ts = s * 32700.0f, tc = c * 32700.0f;
    int ds = abs(ts - sincos_tbl[i & 15][0]), dc = abs(tc - sincos_tbl[i & 15][1]);
    if (ds || dc) differ++;
    if (ds > worst) worst = ds;
    if (dc > worst) worst = dc;
    w += step;
  }
  printf("  generate_DSP_Table(12000) vs the flash table: %d of %d entries differ, worst %d LSB\n",
         differ, AUDIO_SAMPLES_COUNT, worst);
  if (differ) { printf("\nFAILED: 1 failure(s)\n"); return 1; }
  printf("\nALL PASSED: 0 failure(s)\n");
  return 0;
}
