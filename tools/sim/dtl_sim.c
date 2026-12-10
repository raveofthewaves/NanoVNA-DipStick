/*
 * PC simulator for DipStick Lite (2.8" NanoVNA-H, portrait 240x320).
 * Same simulated antenna, cal parts and coax as dt_sim.c; the stock LCD
 * text and fill functions draw into a framebuffer. Screenshots: out_lite/.
 */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <math.h>
#include <complex.h>
#include <stddef.h>
#include "golden.h"

//------------------------------------------------------------------------------
// Firmware stand-ins
//------------------------------------------------------------------------------
typedef uint32_t freq_t;
typedef uint32_t systime_t;
#define SWEEP_POINTS_MAX 101
#define SAVEAREA_MAX 3       // as hardware.h for the H
#define DT_HOT               // nanovna.h: -O2 in an -Os build
#define TRACES_MAX 4
#define LCD_WIDTH 320
#define LCD_HEIGHT 240
#define SPI_BUFFER_SIZE 2048
#define INFINITY_F INFINITY
#define vna_isinff(x) isinf(x)
#define vna_sqrtf(x) sqrtf(x)
#define MS2ST(ms) ((systime_t)(ms))
#define __DT_ANALYZER__
#define __DT_UI__
#define __LCD_BRIGHTNESS__
enum { ST_START, ST_STOP, ST_CENTER, ST_SPAN, ST_CW };
#define SWEEP_POINTS_MIN 21
#define FREQUENCY_MIN 600
#define FREQUENCY_MAX 2700000000U
enum { TRC_LOGMAG = 0, TRC_SMITH = 3, TRC_SWR = 6, TRC_R = 9, TRC_X = 10 };
#define MEASURE_NONE 0
#define MEASURE_DT_ANALYZER 7
#define MEASURE_UPD_SWEEP 1
#define CALSTAT_APPLY 0x100
#define CAL_LOAD 0
#define CAL_OPEN 1
#define CAL_SHORT 2
#define CAL_THRU 3
#define CAL_ISOLN 4
#define CALSTAT_ED 0x01
#define CALSTAT_ES 0x20
#define CALSTAT_ER 0x40
#define REDRAW_PLOT 0x01
#define REDRAW_ALL  0x02
#define UI_NORMAL 0
#define OP_LEVER 1
#define OP_TOUCH 2
#define EVT_BUTTON_SINGLE_CLICK 0x01
#define EVT_BUTTON_DOWN_LONG    0x04
#define EVT_UP   0x10
#define EVT_DOWN 0x20
#define EVT_TOUCH_NONE     0
#define EVT_TOUCH_DOWN     1
#define EVT_TOUCH_PRESSED  2
#define EVT_TOUCH_RELEASED 3
#define BUTTON_UP   1
#define BUTTON_DOWN 2
#define BUTTON_PUSH 4
// The stock USB / SERIAL connection flag (config._vna_mode bit) and its toggle
enum { VNA_MODE_CONNECTION = 2 };
enum { VNA_MODE_CLR = 0, VNA_MODE_SET, VNA_MODE_TOGGLE };
static int sim_serial, sim_console_resets;
#define VNA_MODE(x) ((x) == VNA_MODE_CONNECTION ? sim_serial : 0)
static void apply_VNA_mode(int idx, int op) { if (idx == VNA_MODE_CONNECTION && op == VNA_MODE_TOGGLE) { sim_serial ^= 1; sim_console_resets++; } }

typedef struct { freq_t lo, hi; const char *name; } dt_band_t;
#define DT_BAND_COUNT     24
#define DT_BAND_HF_FIRST    0
#define DT_BAND_VU_FIRST   10
#define DT_BAND_LORA_FIRST 16
#define DT_BAND_SVC_FIRST  19
enum {
  DT_MODE_BAND = 0, DT_MODE_CW, DT_MODE_DIGI, DT_MODE_SSB, DT_MODE_AM, DT_MODE_FM, DT_MODE_COUNT
};
enum { DT_ITU_R1 = 1, DT_ITU_R2 = 2, DT_ITU_R3 = 3 };
typedef struct { uint8_t flags, stamp; float swr, r, x; freq_t f_dip, bw_lo, bw_hi; } dt_result_t;
extern const dt_band_t dt_bands[DT_BAND_COUNT];
extern int8_t dt_mode;
extern int8_t dt_itu;
freq_t dt_band_lo(int b);
freq_t dt_band_hi(int b);
freq_t dt_band_center(int b);

typedef struct {
  freq_t _cal_frequency0, _cal_frequency1, _frequency0, _frequency1;
  uint16_t _cal_status, _sweep_points, _cal_sweep_points;
  uint8_t _reserved;
  float _cal_data[5][SWEEP_POINTS_MAX][2];
} properties_t;
#define DT_CAL_IMPORTED 0xD1
#define DT_LOG(...) do {} while (0)
#define DT_CAL_FROM_SD 0xD2
#define DT_CAL_STARTER 0xD3
static struct { uint8_t _reserved; float _cal_data[5][SWEEP_POINTS_MAX][2]; } current_props;
static int import_calls;
static int dt_import_old_cal(void) { import_calls++; return 0; }

static struct { uint8_t _reserved[4]; uint8_t _brightness; uint8_t _band_mode; } config = {{0}, 70, 0};
static int band_mode_set = -1;
static void si5351_set_band_mode(uint16_t t) { band_mode_set = t; }
static properties_t slots[SAVEAREA_MAX]; static bool slot_used[SAVEAREA_MAX];
static uint16_t cal_status; static freq_t cal_frequency0, cal_frequency1; static uint16_t cal_sweep_points;
static float cal_data[5][SWEEP_POINTS_MAX][2];
static freq_t frequency0 = 50000, frequency1 = 900000000; static int sweep_points = 101;
static float measured[2][SWEEP_POINTS_MAX][2];
static struct { bool enabled; int type; } trace[TRACES_MAX] = {{true, 0}, {true, 0}, {false, 0}, {false, 0}};
static int ui_mode = UI_NORMAL, measure_mode, rotation, brightness_set, touch_cal_runs, config_saves;
static uint16_t last_button, operation_requested;
static systime_t sim_now = 1000;
static uint16_t spi_buffer[SPI_BUFFER_SIZE];
static uint32_t scratch[8020 / 4];
static uint8_t fb[320][240][3];   // portrait, as the panel shows it after rotation

static systime_t chVTGetSystemTimeX(void) { return sim_now; }
static void chThdSleepMilliseconds(int ms) { sim_now += ms; }
static freq_t getFrequency(int i) { return frequency0 + (uint64_t)(frequency1 - frequency0) * i / (sweep_points - 1); }
static freq_t getFrequencyStep(void) { return (frequency1 - frequency0) / (sweep_points - 1); }
static freq_t get_sweep_frequency(int t) { return t == ST_CENTER ? frequency0 / 2 + frequency1 / 2 : t == ST_START ? frequency0 : frequency1; }
static float linear(const float *v) { return sqrtf(v[0] * v[0] + v[1] * v[1]); }
#define VNA_PI 3.14159265358979323846f
#define vna_atan2f atan2f
static inline void vna_sincosf(float a, float *sn, float *cs) { a *= 2 * VNA_PI; *sn = sinf(a); *cs = cosf(a); }
#define vna_log10f_x_10(x) (10.0f * log10f(x))
typedef struct { uint8_t flags; float delay; float loss_lo, loss_hi; freq_t f_lo, f_hi; } dt_cable_t;   // as in nanovna.h
#define DT_CABLE_VALID   0x01
#define DT_CABLE_SHORT   0x02
#define DT_CABLE_LOADED  0x04
#define DT_CABLE_ALIAS   0x08
#define DT_CFG_FLAGS_RAW  config._reserved[1]
#define DT_FLAG_Z75       0x10
float dt_port_z(void);
static void dt_rereference(const float *v, float *o);   // in dt_analyzer.c, as on the H4
static float swr(int i, const float *v) { (void)i; float g[2]; dt_rereference(v, g); float x = linear(g); return x > 0.99f ? INFINITY : (1 + x) / (1 - x); }
static float resistance(int i, const float *v) { (void)i; float complex g = v[0] + I * v[1]; return crealf(50 * (1 + g) / (1 - g)); }
static float reactance(int i, const float *v) { (void)i; float complex g = v[0] + I * v[1]; return cimagf(50 * (1 + g) / (1 - g)); }
static void set_trace_type(int t, int ty, int ch) { (void)ch; trace[t].type = ty; }
static void set_trace_enable(int t, bool e) { trace[t].enabled = e; }
static void plot_set_measure_mode(int m) { measure_mode = m; }
static void request_to_redraw(int f) { (void)f; }
static const properties_t *get_properties(int id) { return slot_used[id] ? &slots[id] : NULL; }
static void set_sweep_points(int n) { sweep_points = n; }
static void set_sweep_frequency(int t, freq_t f) {
  if (t == ST_CW) { frequency0 = frequency1 = f; return; }
  if (t == ST_START) { frequency0 = f; if (frequency1 < f) frequency1 = f; }
  else { frequency1 = f; if (frequency0 > f) frequency0 = f; }
}
static int load_properties(int id) {
  const properties_t *p = &slots[id];
  cal_status = p->_cal_status; cal_frequency0 = p->_cal_frequency0; cal_frequency1 = p->_cal_frequency1;
  cal_sweep_points = p->_cal_sweep_points; frequency0 = p->_frequency0; frequency1 = p->_frequency1; sweep_points = p->_sweep_points;
  current_props._reserved = p->_reserved;
  return 0;
}
static int sim_flash_bad;              // pretend flash did not keep a calibration
static bool caldata_verify(int id) { return slot_used[id] && !sim_flash_bad; }
static int caldata_save(int id) {
  slots[id] = (properties_t){cal_frequency0, cal_frequency1, frequency0, frequency1, cal_status, sweep_points, cal_sweep_points, current_props._reserved};
  memcpy(slots[id]._cal_data, cal_data, sizeof cal_data);
  slot_used[id] = true;
  return 0;
}
static int sim_vbat = 3950;
static int adc_vbat_read(void) { return sim_vbat; }
static int config_save(void) { config_saves++; return 0; }
static void lcd_set_rotation(uint8_t r) { rotation = r; }
static void lcd_set_flip(bool f) { rotation = f ? 2 : 0; }
static void lcd_setBrightness(int b) { brightness_set = b; }
static void ui_mode_normal(void) { ui_mode = UI_NORMAL; }
// The stock routine waits for a release and takes the point from it: started with
// the finger still on the menu row, its first point would be that tap (issue #19)
static int touch_cal_finger_down;
static int sim_finger_down(void);
static void ui_touch_cal_exec(void) { touch_cal_runs++; if (sim_finger_down()) touch_cal_finger_down++; }
static void *plot_scratch_memory(uint32_t *size) { *size = sizeof scratch; return scratch; }
static void px(int x, int y, uint16_t c);
static void lcd_bulk(int x, int y, int w, int h) {
  for (int r = 0; r < h; r++)
    for (int c = 0; c < w; c++) {
      px(x + c, y + r, spi_buffer[r * w + c]);
    }
}

//------------------------------------------------------------------------------
// Simulated world: an antenna (sum of series-RLC resonances) and the cal parts
//------------------------------------------------------------------------------
enum { PART_ANTENNA, PART_OPEN, PART_SHORT, PART_LOAD, PART_NOTHING, PART_CABLE };
// Cable on PORT 1: length, velocity factor, far end (+1 open, -1 short, 0.1 an antenna), loss k*sqrt(MHz) dB per 10 m
static double cab_len = 10, cab_vf = 0.78, cab_end = 1, cab_k = 0.05, cab_z0 = 50; static int cab_disp;
static int attached = PART_ANTENNA;
static struct { double fr, rr, q; } res[4] = {{14.05e6, 60, 12}}; static int n_res = 1;

static double complex antenna_gamma(double f) {
  // Parallel combination of series resonances (a fan dipole / multiband vertical)
  double complex y = 0;
  for (int k = 0; k < n_res; k++) y += 1.0 / (res[k].rr + I * res[k].rr * res[k].q * (f / res[k].fr - res[k].fr / f));
  double complex z = 1.0 / y;
  return (z - 50) / (z + 50);
}
static double complex part_gamma(int part, double f) {
  switch (part) {
    case PART_OPEN: case PART_NOTHING: return 1;
    case PART_SHORT: return -1;
    case PART_LOAD: return 0;
    case PART_CABLE: {
      double loss_db = cab_k * sqrt(f / 1e6) * cab_len / 10;          // one way
      // Real coax: skin-effect loss comes with an equal extra phase lag (alpha = beta_extra, in nepers)
      double extra = cab_disp * 2 * loss_db / 8.686;
      if (cab_z0 != 50 && (cab_end == 1 || cab_end == -1)) {
        // A line of impedance cab_z0, open or shorted: Zin = Z0 coth(gl) or Z0 tanh(gl)
        double complex gl = loss_db / 8.686 + I * (2 * M_PI * f * cab_len / (cab_vf * 299792458.0) + extra / 2);
        double complex t = ctanh(gl), zin = cab_end > 0 ? cab_z0 / t : cab_z0 * t;
        return (zin - 50) / (zin + 50);
      }
      return cab_end * pow(10, -2 * loss_db / 20) * cexp(-I * (4 * M_PI * f * cab_len / (cab_vf * 299792458.0) + extra));
    }
  }
  return antenna_gamma(f);
}
// Raw (uncalibrated) reading: 0.93 gain and the internal path delay rotate the phase
// weak_uhf: like a real H4 above 900 MHz, where the generator runs on harmonics and the raw signal is far weaker
static int weak_uhf;
static double complex raw_reading(int part, double f) {
  double gain = weak_uhf && f > 900e6 ? 0.15 : 0.93;
  return gain * part_gamma(part, f) * cexp(-I * 2 * M_PI * f * 1.2e-9) + 0.02;
}

static int glitch;
static void sim_sweep(void) {
  for (int i = 0; i < sweep_points; i++) {
    double f = getFrequency(i);
    double complex g = (cal_status & CALSTAT_APPLY) ? part_gamma(attached, f) : raw_reading(attached, f);
    if (glitch && sweep_points > 50 && (i == 23 || i == 117)) g = -g;   // one-point spikes, as at a generator mode change
    measured[0][i][0] = creal(g); measured[0][i][1] = cimag(g);
  }
}
static void cal_collect(int type) {
  if (cal_frequency0 != frequency0 || cal_frequency1 != frequency1 || cal_sweep_points != sweep_points) {
    cal_status = 0; cal_frequency0 = frequency0; cal_frequency1 = frequency1; cal_sweep_points = sweep_points;
  }
  for (int i = 0; i < sweep_points; i++) {
    double complex g = raw_reading(attached, getFrequency(i));
    cal_data[type][i][0] = creal(g); cal_data[type][i][1] = cimag(g);
  }
  sim_now += 800;
}
static void cal_done(void) { cal_status |= CALSTAT_APPLY; }
static void dt_sweep_now(freq_t lo, freq_t hi, uint16_t points) {
  set_sweep_points(points); set_sweep_frequency(ST_START, lo); set_sweep_frequency(ST_STOP, hi); sim_sweep();
}

// Scripted input
static uint16_t q_btn, q_release; static int q_touch_x = -1, q_touch_y = -1, q_touch_phase;
// Jog held: get_buttons reports the direction until sim_now passes hold_until
static systime_t hold_until; static int hold_mask;
static int get_buttons(void) { return sim_now < hold_until ? hold_mask : 0; }
static systime_t last_button_down_ticks;
static uint16_t btn_check(void) { uint16_t v = q_btn; q_btn = 0; return v; }
static uint16_t btn_wait_release(void) { return q_release; }
// As the panel reports a tap: PRESSED once, DOWN while the finger stays, RELEASED once, then NONE
static int touch_check(void) {
  if (q_touch_phase == 0) return EVT_TOUCH_NONE;
  if (q_touch_phase == 1) { q_touch_phase = 2; return EVT_TOUCH_PRESSED; }
  if (q_touch_phase < 5)  { q_touch_phase++; return EVT_TOUCH_DOWN; }
  q_touch_phase = 0; return EVT_TOUCH_RELEASED;
}
static int sim_finger_down(void) { return q_touch_phase != 0; }
static void touch_position(int *x, int *y) { *x = q_touch_x; *y = q_touch_y; }

// Saved-results flash page: starts full of leftovers from an old calibration slot
#define DT_RESULTS_SIZE 0x800
static uint16_t fake_flash[DT_RESULTS_SIZE / 2];
static int flash_writes;
static void sim_flash_write(const void *buf) { memcpy(fake_flash, buf, DT_RESULTS_SIZE); flash_writes++; }
#define main dt_unused_main

// Stock LCD functions as used by Lite: fills, 6x10 text (scaled), lines
typedef uint16_t pixel_t;
#define RGB565(r,g,b)  ( (((g)&0x1c)<<11) | (((b)&0xf8)<<5) | ((r)&0xf8) | (((g)&0xe0)>>5) )
static pixel_t foreground_color, background_color;
#include "lite_font6x10.h"
#define FONT_START_CHAR   0x16
#define FONT_GET_HEIGHT     10
#define FONT_GET_DATA(ch)   (&x6x10_bits[(ch-FONT_START_CHAR)*FONT_GET_HEIGHT])
#define FONT_GET_WIDTH(ch)  (8-(x6x10_bits[(ch-FONT_START_CHAR)*FONT_GET_HEIGHT]&0x7))
static int lite_overflow;
static void px(int x, int y, pixel_t c) {
  if (x < 0 || y < 0 || x >= LCD_HEIGHT || y >= LCD_WIDTH) { lite_overflow++; return; }
  uint16_t v = (uint16_t)((c >> 8) | (c << 8));
  fb[y][x][0] = ((v >> 11) & 31) * 255 / 31; fb[y][x][1] = ((v >> 5) & 63) * 255 / 63; fb[y][x][2] = (v & 31) * 255 / 31;
}
static int big_fills;   // clears of a large area: what makes the H's screen blink
static void lcd_fill(int x, int y, int w, int h) { if (w * h > 20000) big_fills++; for (int r = 0; r < h; r++) for (int c = 0; c < w; c++) px(x + c, y + r, background_color); }
static int lcd_drawchar_size(uint8_t ch, int x, int y, int size) {
  const uint8_t *b = FONT_GET_DATA(ch); int w = FONT_GET_WIDTH(ch);
  for (int r = 0; r < FONT_GET_HEIGHT; r++) for (int c = 0; c < w; c++)
    for (int i = 0; i < size; i++) for (int j = 0; j < size; j++)
      px(x + c * size + j, y + r * size + i, (b[r] << c) & 0x80 ? foreground_color : background_color);
  return w * size;
}
static void lcd_drawstring(int x, int y, const char *s) { while (*s) x += lcd_drawchar_size((uint8_t)*s++, x, y, 1); }
static int lcd_drawstring_size(const char *s, int x, int y, int size) { while (*s) x += lcd_drawchar_size((uint8_t)*s++, x, y, size); return x; }
static void lcd_line(int x0, int y0, int x1, int y1) {
  int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1, dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1, e = dx + dy;
  for (;;) { px(x0, y0, foreground_color); if (x0 == x1 && y0 == y1) break; int e2 = 2 * e; if (e2 >= dy) { e += dy; x0 += sx; } if (e2 <= dx) { e += dx; y0 += sy; } }
}
#define plot_printf snprintf
#define DT_LITE_VERSION "Lite 0.9"
void dt_enter(void);
void dt_at_freq(freq_t f, float *s, float *r, float *x);
#define main dt_unused_main
#include "../../vna_modules/dt_analyzer.c"
#define __DFU_SOFTWARE_MODE__
static int dfu_entered;
static void ui_enter_dfu(void) { dfu_entered++; }
#include "../../vna_modules/dtl_fonts.c"
static long l_decoded;            // pixels l_text decoded (see L_COUNT in dtl_ui.c)
#define L_COUNT(n) (l_decoded += (n))
static int l_missing; static char l_missing_ch[64];   // characters drawn that a font lacks
#define L_MISSING(f, c) do { if (l_missing < 63) l_missing_ch[l_missing] = (c); l_missing++; } while (0)
#include "../../vna_modules/dtl_ui.c"
#undef main

//------------------------------------------------------------------------------
// Test driver
//------------------------------------------------------------------------------
static int fails, shot_n;
static void loop_once(void) { sim_sweep(); dt_ui_draw(REDRAW_PLOT); sim_now += 300; }
static void shot(const char *name) {
  char path[256]; snprintf(path, sizeof path, "out_lite/%02d_%s.ppm", ++shot_n, name);
  FILE *f = fopen(path, "wb"); fprintf(f, "P6 240 320 255\n"); fwrite(fb, 1, sizeof fb, f); fclose(f);
  { char gn[64]; snprintf(gn, sizeof gn, "%02d_%s", shot_n, name); golden_add(gn, fb, sizeof fb); }
}
static void expect(const char *what, int ok) { printf("  %s %s\n", ok ? "ok  " : "FAIL", what); if (!ok) fails++; }
static void act(void) { operation_requested |= OP_LEVER; dt_ui_input(); loop_once(); }
static void push(void)      { q_btn = EVT_BUTTON_SINGLE_CLICK; q_release = EVT_BUTTON_SINGLE_CLICK; act(); }
static void long_push(void) { q_btn = EVT_BUTTON_SINGLE_CLICK; q_release = EVT_BUTTON_DOWN_LONG; act(); }
static void jog(int d)      { q_btn = d > 0 ? EVT_UP : EVT_DOWN; act(); }
static void tap(int x, int y) { q_touch_x = y; q_touch_y = LCD_HEIGHT - 1 - x; /* portrait -> landscape panel */ q_touch_phase = 1; operation_requested |= OP_TOUCH; dt_ui_input(); loop_once(); }
static void key(int k) { tap(k * 60 + 30, 300); }
static uint8_t fb_live[320][240][3];
// A sweep redraws in place: no large clear, and the result must be exactly what
// a full redraw draws (nothing of the old values left behind)
static void live_check(const char *name) {
  char m[96];
  big_fills = 0; loop_once();
  snprintf(m, sizeof m, "%s: sweep redraw has no full-screen clear", name); expect(m, big_fills == 0);
  memcpy(fb_live, fb, sizeof fb); L.dirty = true; l_render();
  snprintf(m, sizeof m, "%s: sweep redraw matches a full redraw", name); expect(m, memcmp(fb_live, fb, sizeof fb) == 0);
}
static void screen(const char *name) { lite_overflow = 0; L.dirty = true; l_render(); shot(name); expect(name, lite_overflow == 0); }


// l_text decodes each character pixel about once, however many strips the
// string takes (the old method decoded every character from its top in every strip)
static void text_cost(const char *str, int size) {
  const dt_font_t *f = l_font(size, str);
  l_box_t bx = l_font_box(f);
  int w = l_width_f(f, str);
  if (w > L_W) w = L_W;
  long area = 0, old = 0, n = 0;
  int rows = SPI_BUFFER_SIZE / w;
  for (const char *p = str; *p; p++) { const dt_glyph_t *g = l_glyph(f, (uint8_t)*p); if (g) { area += g->w * g->h; n++; } }
  for (int r0 = 0; r0 < bx.h; r0 += rows) {
    int rh = bx.h - r0 < rows ? bx.h - r0 : rows;
    for (const char *p = str; *p; p++) {
      const dt_glyph_t *g = l_glyph(f, (uint8_t)*p);
      if (!g || !g->w) continue;
      int gr0 = bx.top + r0 - g->yo, gr1 = gr0 + rh;
      if (gr0 < 0) gr0 = 0;
      if (gr1 > g->h) gr1 = g->h;
      if (gr0 < gr1) old += gr1 * g->w;
    }
  }
  l_decoded = 0;
  l_text(0, 100, 0, size, C_TEXT, C_BG, str);
  int strips = (bx.h + rows - 1) / rows;
  char m[128];
  snprintf(m, sizeof m, "\"%s\" size %d: %ld pixels decoded for %ld (was %ld, %d strips)", str, size, l_decoded, area, old, strips);
  expect(m, l_decoded <= area + 16 * n * strips && (strips < 2 || l_decoded < old));
}

int main(int argc, char **argv) {
  printf("DipStick Lite simulator\n");
  dt_ui_start(); loop_once();
  expect("starts on the menu with no calibration", L.view == LV_MENU);
  screen("menu");
  { int ok = 1; for (int i = 0; i < L_CAL_PRESETS; i++) ok &= l_cal_ranges[i].slot < SAVEAREA_MAX;
    for (int i = 0; i < L_CAL_PRESETS; i++) for (int j = i + 1; j < L_CAL_PRESETS; j++) ok &= l_cal_ranges[i].slot != l_cal_ranges[j].slot;
    expect("each calibration range has its own slot below SAVEAREA_MAX", ok); }
  printf("1. Calibrate HF ALL\n");
  L.sel = LM_CAL; push(); screen("cal_setup");
  push(); expect("calibration started", L.view == LV_CAL_STEP && L.cal_step == 0); screen("cal_open");
  attached = PART_LOAD; push(); expect("a LOAD at the OPEN step is caught", L.cal_warn == 3); screen("cal_wrong_part");
  attached = PART_OPEN; key(3); attached = PART_SHORT; key(3); attached = PART_LOAD; key(3);
  expect("calibrated and saved", L.view == LV_CAL_DONE && !L.cal_bad && slot_used[0]); screen("cal_done");
  printf("2. Antenna Check on 20m\n");
  attached = PART_ANTENNA; res[0].fr = 14.05e6; res[0].rr = 55; res[0].q = 12;
  L.view = LV_BANDS; L.sel = 5; push();
  loop_once(); loop_once();
  expect("20m open", L.view == LV_CHECK && dt_band == 5 && L.have);
  screen("check_20m");
  res[0].fr = 14.19e6; live_check("check"); screen("check_on_target");
  res[0].fr = 13.70e6; live_check("check, dip below band");
  res[0].fr = 14.25e6; res[0].rr = 90; live_check("check, higher SWR"); res[0].rr = 55;
  attached = PART_NOTHING; loop_once(); screen("check_no_load");
  attached = PART_LOAD; loop_once(); screen("check_dummy_load");
  attached = PART_ANTENNA;
  printf("2a. MODE under TARGET\n");
  expect("MODE starts as BAND, target mid-band", dt_mode == DT_MODE_BAND && dt_target_freq == 14175000);
  push(); expect("jog push -> CW, stays in Antenna Check", L.view == LV_CHECK && dt_mode == DT_MODE_CW && dt_target_freq == 14035000);
  screen("check_mode_cw");
  tap(120, 137); expect("tap MODE -> DIGITAL", dt_mode == DT_MODE_DIGI);
  push(); expect("push -> SSB", dt_mode == DT_MODE_SSB && dt_target_freq == 14250000);
  push(); expect("push -> AM", dt_mode == DT_MODE_AM);
  push(); expect("20m has no FM: wraps to BAND", dt_mode == DT_MODE_BAND && dt_target_freq == 14175000);
  printf("3. SWR chart\n");
  long_push(); L.sel = LM_CHART; push(); loop_once();
  expect("chart open", L.view == LV_CHART); for (int i = 0; i < 5; i++) jog(1); res[0].fr = 14.10e6; live_check("chart"); screen("chart");
  printf("3b. Smith chart\n");
  long_push(); L.sel = LM_SMITH; push(); loop_once();
  expect("Smith chart open", L.view == LV_CHART && L.smith && L.have);
  live_check("smith"); screen("smith");
  {
    uint8_t p[2]; char m[96];
    l_smith_px(0, 0, p);  expect("50 ohm at the centre", p[0] == L_SM_C && p[1] == L_SM_C);
    l_smith_px(1, 0, p);  expect("open at the right edge", p[0] == L_SM_C + L_SM_R && p[1] == L_SM_C);
    l_smith_px(-1, 0, p); expect("short at the left edge", p[0] == L_SM_C - L_SM_R && p[1] == L_SM_C);
    l_smith_px(0, 1, p);  expect("+j (inductive) at the top", p[0] == L_SM_C && p[1] == L_SM_C - L_SM_R);
    l_smith_px(3, -3, p); expect("off-chart values stay in the box", p[0] == L_SM_BOX - 1 && p[1] == L_SM_BOX - 1);
    // Grid only, then check grid lines pass where they should (within 1 px)
    bool have = L.have; L.have = false; l_smith_chart(); L.have = have;
    #define NEAR_LINE(g0, g1, col) ({ uint8_t q[2]; l_smith_px(g0, g1, q); int hit = 0; \
      for (int dy = -1; dy <= 1; dy++) for (int dx = -1; dx <= 1; dx++) { \
        uint8_t *f = fb[L_SM_Y + q[1] + dy][L_SM_X + q[0] + dx]; pixel_t c = col; uint16_t v = (uint16_t)((c >> 8) | (c << 8)); \
        hit |= f[0] == ((v >> 11) & 31) * 255 / 31 && f[1] == ((v >> 5) & 63) * 255 / 63 && f[2] == (v & 31) * 255 / 31; } hit; })
    expect("100 ohm (gamma 1/3) on the R = 2 circle and the 2:1 circle", NEAR_LINE(1.0f / 3, 0.0f, C_GOOD));
    expect("50 + j50 (gamma 0.2 + j0.4): R = 1 circle meets the X = +1 arc", NEAR_LINE(0.2f, 0.4f, C_LINE));
    // (not at 25 ohm itself: the 2:1 circle touches R = 0.5 there and is drawn over it)
    expect("25 + j25 ohm (gamma -0.2 + j0.4) on the R = 0.5 circle", NEAR_LINE(-0.2f, 0.4f, C_LINE));
    expect("50 - j50 ohm (gamma 0.2 - j0.4) on the X = -1 arc", NEAR_LINE(0.2f, -0.4f, C_LINE));
    expect("the outer circle at +j1", NEAR_LINE(0.0f, 1.0f, C_MUTED));
    shot("smith_grid");
    // Known loads land where they should
    int parts[3] = {PART_LOAD, PART_OPEN, PART_SHORT}, want[3] = {L_SM_C, L_SM_C + L_SM_R, L_SM_C - L_SM_R};
    const char *pn[3] = {"LOAD in the centre", "OPEN at the right edge", "SHORT at the left edge"};
    for (int k = 0; k < 3; k++) {
      attached = parts[k]; loop_once(); loop_once();
      int worst = 0;
      for (int i = 0; i < sweep_points; i++) {
        int d = abs(l_sm_pt[i][0] - want[k]) + abs(l_sm_pt[i][1] - L_SM_C);
        if (d > worst) worst = d;
      }
      snprintf(m, sizeof m, "%s (every point within %d px)", pn[k], worst);
      expect(m, worst <= 4);
    }
    attached = PART_ANTENNA; loop_once(); loop_once();
    // Tap a trace point: the marker goes to it
    int t = 30;
    tap(L_SM_X + l_sm_pt[t][0], L_SM_Y + l_sm_pt[t][1]);
    snprintf(m, sizeof m, "tap picks the nearest point (marker %d)", L.marker);
    expect(m, l_sm_pt[L.marker][0] == l_sm_pt[t][0] && l_sm_pt[L.marker][1] == l_sm_pt[t][1]);
    jog(1); live_check("smith after the jog");
    screen("smith_marker");
    long_push(); expect("back to the menu on Smith Chart", L.view == LV_MENU && L.sel == LM_SMITH);
  }
  printf("4. Tune Mode\n");
  long_push(); L.sel = LM_TUNE; push(); loop_once(); loop_once();
  expect("tune open", L.view == LV_TUNE && L.tune_f > 14000000 && L.tune_f < 14400000); live_check("tune");
  jog(1); live_check("tune after a step"); screen("tune");
  printf("5. Cable Check\n");
  long_push(); L.sel = LM_CABLE; push(); screen("cable_start");
  attached = PART_CABLE; cab_len = 15.39; cab_vf = 0.66; cab_k = 0.173; cab_end = 1;
  while (L_CFG_COAX != 0) jog(1);
  key(2); expect("50 ft RG-58 open", (L.cab.flags & DT_CABLE_VALID) && !(L.cab.flags & DT_CABLE_SHORT)); screen("cable_open");
  cab_end = -1; key(2); expect("shorted far end", L.cab.flags & DT_CABLE_SHORT); screen("cable_short");
  printf("5b. Coax Test\n");
  long_push(); L.sel = LM_COAX; push(); screen("coax_length");
  if (L_CFG_FLAGS & L_FLAG_METRES) key(1);           // feet
  L.cx_lstep = 2; for (int i = 0; i < 5; i++) jog(1); L.cx_lstep = 0; jog(1); jog(-1);
  expect("length entered: 50.0 ft", L.cx_len10 == 500);
  live_check("coax length");
  screen("coax_length_set");
  key(0); expect("MENU on the length step goes back to the menu", L.view == LV_MENU && L.sel == LM_COAX);
  push(); expect("back in Coax Test, length kept", L.view == LV_COAX && L.cx_len10 == 500);
  { int was = L.cx_lstep; tap(120, 120); expect("tapping STEP changes the step", L.cx_lstep == (was + 1) % 3); }
  key(3); expect("on to the open step", L.cx_step == 1); screen("coax_open");
  attached = PART_CABLE; cab_len = 15.24; cab_vf = 0.66; cab_k = 0.173; cab_z0 = 50; cab_end = -1;
  key(3); expect("open step refuses a shorted far end", L.cx_step == 1 && L.cx_err == L_CX_SHORTED); screen("coax_open_shorted");
  cab_end = 1; key(3); expect("open measured", L.cx_step == 2 && !L.cx_err);
  key(3); expect("short step warns when the far end is still open", L.cx_step == 2 && L.cx_err == L_CX_NOSHORT); screen("coax_not_shorted");
  cab_end = -1; key(3); expect("results", L.cx_step == 3);
  printf("   Z0 %.2f ohm (50), VF %.3f (0.66)\n", L.cx_z0, 2 * l_cx_len_m() / (299792458.0 * L.cx.delay));
  expect("Z0 within 3% of 50", fabsf(L.cx_z0 - 50) < 1.5f);
  expect("VF within 0.02 of 0.66", fabsf(2 * l_cx_len_m() / (299792458.0f * L.cx.delay) - 0.66f) < 0.02f);
  screen("coax_result");
  // A 75 ohm cable, 20 m of RG-6 (VF 0.85), no length given
  key(0); L.cx_len10 = 0; key(3);
  cab_len = 20; cab_vf = 0.85; cab_k = 0.12; cab_z0 = 75; cab_end = 1; key(3);
  cab_end = -1; key(3);
  printf("   75 ohm: Z0 %.2f\n", L.cx_z0);
  expect("Z0 within 3% of 75", fabsf(L.cx_z0 - 75) < 2.25f);
  screen("coax_result_75");
  // A short jumper: 1 m of 50 ohm (the VHF/UHF sweep does it)
  key(0); L.cx_len10 = 33; key(3);
  cab_len = 1.0; cab_vf = 0.66; cab_k = 0.173; cab_z0 = 50; cab_end = 1; key(3);
  cab_end = -1; key(3);
  printf("   1 m jumper: Z0 %.2f, VF %.3f\n", L.cx_z0, 2 * l_cx_len_m() / (299792458.0 * L.cx.delay));
  expect("1 m jumper: Z0 within 5% of 50", fabsf(L.cx_z0 - 50) < 2.5f);
  cab_z0 = 50; attached = PART_ANTENNA; key(3);
  printf("6. Menu, About, easter egg\n");
  long_push(); L.sel = LM_GEN; screen("menu_gen");
  expect("portrait rotation set", rotation == L_ROT_PORTRAIT);
  for (int i = 0; i < 3; i++) jog(1); screen("menu_scrolled");
  L.sel = LM_DFU; push(); expect("firmware update asks first", L.dfu_armed && !dfu_entered); screen("menu_dfu_armed");
  jog(1); jog(-1); push(); expect("moving away cancels the ask", L.dfu_armed && !dfu_entered);
  push(); expect("second press enters firmware mode", dfu_entered == 1);
  // issue #20: the stock USB / SERIAL connection flag, which DipStick had no way to change
  L.sel = LM_LINK; { int sv = config_saves; screen("menu_link");
    expect("PC link shown as USB", !strcmp(l_menu_label(LM_LINK), "PC link") && !strcmp(l_menu_value(LM_LINK), "USB"));
    push(); expect("PC link -> serial port, console moved, saved", sim_serial == 1 && sim_console_resets == 1 && config_saves > sv && !strcmp(l_menu_value(LM_LINK), "serial port"));
    screen("menu_link_serial");
    push(); expect("PC link back to USB", sim_serial == 0 && !strcmp(l_menu_value(LM_LINK), "USB")); }
  // issue #19: touch calibration started by tapping its row must wait for that finger to lift
  L.sel = LM_TOUCH; { int runs = touch_cal_runs, sv = config_saves; push();
    expect("touch calibration by the jog push runs, and is saved", touch_cal_runs == runs + 1 && rotation == L_ROT_PORTRAIT && config_saves == sv + 1);
    loop_once(); tap(120, L_BAR_H + (LM_TOUCH - L.top) * L_ROW_H + L_ROW_H / 2);
    expect("touch calibration by a tap starts only once the finger is up", L.sel == LM_TOUCH && touch_cal_runs == runs + 2 && touch_cal_finger_down == 0 && rotation == L_ROT_PORTRAIT);
    jog(-1); expect("the jog still works after it (nothing left waiting for a release)", L.sel == LM_TOUCH - 1); }
  L.sel = LM_ABOUT; push(); for (int i = 0; i < 5; i++) tap(120, 160);
  expect("DUDE APPROVED after 5 taps", L.about_taps == 5); screen("about");
  L.view = LV_BANDS; L.sel = 20; screen("bands");
  printf("7. Battery in the title bar\n");
  {
    // room in the bar at 100 %: title, band (or range) name and battery must not touch
    const dt_font_t *f = &dt_font_smallb;
    int tight = 0, bw = l_width_f(f, "100%");
    for (int b = 0; b < DT_BAND_COUNT; b++)
      if (24 + l_width_f(f, "ANTENNA CHECK") + 4 > L_W - 4 - bw - 6 - l_width_f(f, dt_bands[b].name)) { tight++; printf("   too long: %s\n", dt_bands[b].name); }
    for (int r = 0; r < L_CAL_PRESETS; r++)
      if (24 + l_width_f(f, "CALIBRATE") + 4 > L_W - 4 - bw - 6 - l_width_f(f, l_cal_ranges[r].name)) tight++;
    expect("title, band name and battery fit side by side", tight == 0);
    sim_vbat = 3950; L.view = LV_MENU; L.sel = LM_CHECK; screen("menu_battery");
    expect("3.95 V shows 83%", l_bat_pct == 83 && l_bat_w == bw);
    sim_vbat = 4200; screen("menu_battery_full"); expect("4.2 V (charging) shows 100%", l_bat_pct == 100);
    // Antenna Check on GMRS/FRS, the longest band name
    int gm = -1; for (int b = 0; b < DT_BAND_COUNT; b++) if (!strcmp(dt_bands[b].name, "GMRS/FRS")) gm = b;
    expect("GMRS/FRS band found", gm >= 0);
    l_open_band(gm); l_go(LV_CHECK, 0); loop_once(); loop_once(); screen("check_battery_gmrs");
    // it drops while a screen stays open: the next sweep redraws just the number
    sim_vbat = 3740; live_check("battery change"); expect("3.74 V shows 60%", l_bat_pct == 60);
    sim_vbat = 3260; live_check("battery low"); screen("check_battery_low");
    int red = 0; for (int y = 0; y < L_BAR_H; y++) for (int x = L_W - 4 - bw; x < L_W - 4; x++) if (fb[y][x][0] > 200 && fb[y][x][1] < 110) red++;
    expect("6% is shown white on red", l_bat_pct == 6 && red > 100);
    sim_vbat = 3000; screen("check_battery_empty"); expect("below 3.2 V shows 0%", l_bat_pct == 0);
    // a board that cannot measure the battery: nothing drawn, band name back at the edge
    sim_vbat = -1; screen("check_no_battery_reading");
    int ink = 0; for (int y = 0; y < L_BAR_H; y++) for (int x = L_W - 4; x < L_W; x++) if (fb[y][x][2] > 60 || fb[y][x][0] < 200) ink++;
    expect("no reading: no battery field", l_bat_pct == -1 && l_bat_w == 0 && ink == 0);
    sim_vbat = 3950;
  }
  printf("8. Stock screens (touch calibration, firmware update): landscape, smooth text\n");
  L.dirty = false;
  dtl_ui_landscape(true);
  expect("turned to landscape, text clipped at 320", rotation == 0 && l_clip_w == LCD_WIDTH);
  background_color = C_BG; l_fill(0, 0, L_W, L_H, C_BG);
  foreground_color = C_TEXT; lite_overflow = 0;
  dtl_ui_text(8, 40, "TOUCH UPPER LEFT *\nsecond line");
  int lit1 = 0, lit2 = 0;
  for (int y = 40; y < 52; y++) for (int x = 0; x < 240; x++) lit1 += fb[y][x][0] > 0;
  for (int y = 54; y < 66; y++) for (int x = 0; x < 240; x++) lit2 += fb[y][x][0] > 0;
  expect("two lines of text, 14 px apart", lit1 > 50 && lit2 > 50 && lite_overflow == 0);
  shot("stock_text");
  dtl_ui_landscape(false);
  expect("back to portrait, full redraw asked", rotation == L_ROT_PORTRAIT && l_clip_w == L_W && L.dirty);
  printf("9. Text drawing cost\n");
  text_cost("12.34", 5); text_cost("HIGH", 4); text_cost("Antenna Check", 2); text_cost("Free and open source (GPL).", 1);
  { char m[128]; snprintf(m, sizeof m, "every character drawn is in its font (missing: \"%s\")", l_missing_ch);
    expect(m, l_missing == 0); }
  printf("10. 4-shade fonts: l_text draws each pixel's stored shade\n");
  {
    const dt_font_t *fs[2] = {&dt_font_smallb, &dt_font_big};
    const char *test = "AgW6.y";   // (not j or %: ink outside a string's advance is clipped, as before)
    for (int n = 0; n < 2; n++) {
      const dt_font_t *f = fs[n];
      l_box_t bx = l_font_box(f);
      int bad = 0, seen[4] = {0};
      for (const char *c = test; *c; c++) {
        const dt_glyph_t *g = &f->g[(uint8_t)*c - f->first];
        l_fill(0, 100, L_W, 100, 0);
        l_text(20, 120, 0, n ? 2 : 0, 0xFFFF, 0, (char[]){*c, 0});
        for (int row = 0; row < g->h; row++)
          for (int col = 0; col < g->w; col++) {
            int p = row * g->w + col, sh = (f->bits[g->off + (p >> 2)] >> (6 - 2 * (p & 3))) & 3, a = sh * 5;
            seen[sh]++;
            uint16_t v = (uint16_t)(((31 * a + 7) / 15) << 11 | ((63 * a + 7) / 15) << 5 | ((31 * a + 7) / 15));
            uint8_t *px = fb[120 + g->yo - bx.top + row][20 + g->xo + col];
            bad += px[0] != ((v >> 11) & 31) * 255 / 31 || px[1] != ((v >> 5) & 63) * 255 / 63 || px[2] != (v & 31) * 255 / 31;
          }
      }
      char m[96];
      snprintf(m, sizeof m, "%s font: \"%s\" drawn as stored (%d pixels wrong; shades used %d/%d/%d/%d)",
               n ? "big" : "small", test, bad, seen[0], seen[1], seen[2], seen[3]);
      expect(m, f->fmt == DT_FONT_2BIT && bad == 0 && seen[1] && seen[2] && seen[3]);
    }
  }
  fails += golden_finish(argc, argv);
  printf("\n%s: %d failure(s)\n", fails ? "FAILED" : "ALL PASSED", fails);
  return fails != 0;
}
