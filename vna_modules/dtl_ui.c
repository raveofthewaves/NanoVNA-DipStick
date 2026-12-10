/*
 * DipStick Lite: the 2.8" NanoVNA-H (STM32F072, 16 KB RAM, 320x240).
 *
 * Portrait (ports on top, like the H4), drawn straight to the screen with the
 * stock LCD code and fonts:
 * the H has no RAM to spare for the H4's display list. Antenna Check, Tune
 * Mode, SWR chart, Cable Check and the calibration wizard, using the same
 * analyzer (dt_analyzer.c) as the H4 build.
 *
 * Included from ui.c, so it uses ui.c's button and touch helpers.
 * GPL v3 or later, like the rest of the firmware.
 */

// Settings kept in the config's spare bytes (same places as the H4 build)
#define L_CFG_FLAGS  config._reserved[1]
#define L_CFG_BAND   config._reserved[2]   // last band used + 1 (0 = none); bit7 ITU with FLAGS 0x04
#define L_CFG_COAX   config._reserved[0]   // Cable Check coax type (the H4 keeps its theme here; Lite has none)
#define L_FLAG_ROT_ALT 0x01                // the other portrait orientation
#define L_FLAG_JOG_REV 0x02                // jog direction reversed
#define L_FLAG_ITU0    0x04                // ITU region bit 0 (shared with H4)
#define L_FLAG_METRES  0x20
#define L_BAND_ITU1    0x80

// Portrait: the panel is turned a quarter turn (MADCTL), so the screen is
// LCD_HEIGHT wide and LCD_WIDTH tall. Same rotation values as the H4 build.
void lcd_set_rotation(uint8_t r);
#define L_ROT_PORTRAIT      3
#define L_ROT_PORTRAIT_ALT  1
#define L_W        LCD_HEIGHT              // 240
#define L_H        LCD_WIDTH               // 320
#define L_BAR_H    18                      // title bar
#define L_KEYS_Y   280                     // soft keys
#define L_KEYS_H   (L_H - L_KEYS_Y)
#define L_ROW_H    30                      // list rows
#define L_ROWS     ((L_KEYS_Y - L_BAR_H) / L_ROW_H)

// Colours (RGB565)
#define C_BG     RGB565(0, 0, 0)
#define C_TEXT   RGB565(255, 255, 255)
#define C_MUTED  RGB565(205, 205, 205)
#define C_LINE   RGB565(70, 70, 70)
#define C_ACCENT RGB565(255, 200, 0)
#define C_GOOD   RGB565(40, 220, 90)
#define C_WARN   RGB565(255, 140, 0)
#define C_BAD    RGB565(255, 60, 60)
#define C_KEY    RGB565(40, 40, 40)

enum { LV_MENU, LV_CHECK, LV_BANDS, LV_TUNE, LV_CHART, LV_CABLE, LV_COAX, LV_CAL_SETUP, LV_CAL_STEP, LV_CAL_DONE, LV_ABOUT };
// PC link: USB or the board's serial pins, the stock CONNECTION setting. A unit
// that had it on SERIAL before DipStick went in answers nothing over USB, and
// the stock menu that changes it is gone (issue #20), so the menu lists it.
enum { LM_CHECK, LM_TUNE, LM_CHART, LM_SMITH, LM_CABLE, LM_COAX, LM_CAL, LM_GEN, LM_ROT, LM_JOG, LM_ITU, LM_LINK, LM_TOUCH, LM_DFU, LM_ABOUT, LM_COUNT };
static const char *const l_menu[LM_COUNT] = {
  "Antenna Check", "Tune Mode", "SWR Chart", "Smith Chart", "Cable Check", "Coax Test", "Calibrate", "Generator", "Screen", "Jog", "ITU region", "PC link", "Touch cal", "Firmware", "About"
};

// ITU region, coded as on the H4: 0 or 1 = Region 2, 2 = Region 1, 3 = Region 3
static int l_itu_load(void) {
  int c = ((L_CFG_FLAGS & L_FLAG_ITU0) ? 1 : 0) | ((L_CFG_BAND & L_BAND_ITU1) ? 2 : 0);
  return c == 2 ? DT_ITU_R1 : c == 3 ? DT_ITU_R3 : DT_ITU_R2;
}
static void l_itu_store(int r) {
  L_CFG_FLAGS &= (uint8_t)~L_FLAG_ITU0;
  L_CFG_BAND &= (uint8_t)~L_BAND_ITU1;
  if (r == DT_ITU_R1) L_CFG_BAND |= L_BAND_ITU1;
  else if (r == DT_ITU_R3) { L_CFG_BAND |= L_BAND_ITU1; L_CFG_FLAGS |= L_FLAG_ITU0; }
}

typedef struct { const char *name; freq_t lo, hi; uint8_t slot; } l_calrange_t;
static const l_calrange_t l_cal_ranges[] = {
  {"HF ALL",       1500000,   31000000, 0},
  {"VHF/UHF",     45000000,  475000000, 1},
  {"LoRa/33cm",  800000000, 1000000000, 2},
};
#define L_CAL_PRESETS 3
_Static_assert(L_CAL_PRESETS <= SAVEAREA_MAX, "each calibration range needs its own flash slot");
static const uint8_t l_cal_type[3] = {CAL_OPEN, CAL_SHORT, CAL_LOAD};
static const char *const l_cal_part[3] = {"OPEN", "SHORT", "LOAD"};

static const struct { const char *name; float vf; } l_coax[] = {
  {"RG-58", 0.66f}, {"RG-8X", 0.78f}, {"RG-213", 0.66f}, {"LMR-240", 0.84f}, {"LMR-400", 0.85f},
  {"RG-174", 0.66f}, {"RG-316", 0.69f}, {"RG-6", 0.85f}, {"RG-59", 0.66f},
};
#define L_COAX_COUNT ((int)(sizeof l_coax / sizeof l_coax[0]))

static const freq_t l_tune_steps[] = {1000, 10000, 100000, 1000000};
#define L_TUNE_STEPS 4

static struct {
  bool active, dirty, have, live;       // dirty: draw it all; live: only what a sweep changed
  bool smith;                           // the chart screen shows the Smith chart (else SWR)
  uint8_t mode, dfu_armed;
  uint8_t view, sel, top;
  uint8_t cal_range, cal_step, cal_warn, cal_bad;
  uint8_t tune_step, cab_done, about_taps;
  // Coax Test: step 0 length, 1 open, 2 short, 3 results
  uint8_t cx_step, cx_lstep, cx_err;
  int16_t cx_len10;                      // real length in tenths of a foot or metre, 0 = not given
  float cx_z0;
  dt_cable_t cx;
  int16_t marker;                        // SWR chart marker point
  freq_t tune_f;
  float tune_swr, tune_r, tune_x, tune_best;
  dt_result_t res;
  dt_cable_t cab;
} L;

bool dt_ui_active(void) { return L.active; }
// Wait until nothing touches the screen
static void l_touch_wait_up(void) { while (touch_check() != EVT_TOUCH_NONE) chThdSleepMilliseconds(10); }

static void l_rotate(void) { lcd_set_rotation((L_CFG_FLAGS & L_FLAG_ROT_ALT) ? L_ROT_PORTRAIT_ALT : L_ROT_PORTRAIT); }

#include "dtl_fonts.h"   // Lite's subset of the H4 fonts (tools/dtlfont.py)

//------------------------------------------------------------------------------
// Drawing helpers. Text uses the H4's smooth fonts (Atkinson Hyperlegible, see
// dt_fonts.h): small for size 1, big for 2 to 4, huge digits for size 5.
// There's no screen buffer on the H, so each string is drawn on its own
// background into the stock spi_buffer a few rows at a time and sent to the
// screen: no extra RAM, and it paints its own background (no flicker).
//------------------------------------------------------------------------------
static void l_fill(int x, int y, int w, int h, pixel_t c) { background_color = c; lcd_fill(x, y, w, h); }

static const dt_glyph_t *l_glyph(const dt_font_t *f, uint8_t ch) {
  if (ch < f->first || ch > f->last) return NULL;
  return &f->g[ch - f->first];
}
// The rows a font's printable characters use: y in l_text is the top of these,
// so a size keeps about the height the stock font had (12, 20, 50 px)
typedef struct { int8_t top, h; } l_box_t;
static l_box_t l_font_box(const dt_font_t *f) {
  static const dt_font_t *cf[3];                 // worked out once per font
  static l_box_t cb[3];
  for (int i = 0; i < 3; i++) if (cf[i] == f) return cb[i];
  int top = 127, bot = -127;
  for (int ch = 0x21; ch <= 0x7e && ch <= f->last; ch++) {
    const dt_glyph_t *g = l_glyph(f, ch);
    if (!g || !g->w) continue;
    if (g->yo < top) top = g->yo;
    if (g->yo + g->h > bot) bot = g->yo + g->h;
  }
  l_box_t r = {(int8_t)top, (int8_t)(bot - top)};
  for (int i = 0; i < 3; i++) if (!cf[i]) { cf[i] = f; cb[i] = r; break; }
  return r;
}
// A string ends at '\0' or '\n' (l_lines draws one line per '\n')
#define L_END(c) ((c) == 0 || (c) == '\n')
static const dt_font_t *l_font(int size, const char *s) {
  if (size < 2) return &dt_font_smallb;        // bold: thin 11px text is hard to read on the 2.8" screen
  if (size < 5) return &dt_font_big;
  for (const char *p = s; !L_END(*p); p++) {     // huge has digits, '.', '-', H, I only
    const dt_glyph_t *g = l_glyph(&dt_font_huge, (uint8_t)*p);
    if (*p != ' ' && (!g || !g->w)) return &dt_font_big;
  }
  return &dt_font_huge;
}
static int l_font_h(int size) {
  static int8_t h[3];
  int i = size < 2 ? 0 : size < 5 ? 1 : 2;
  if (!h[i]) h[i] = l_font_box(i == 0 ? &dt_font_smallb : i == 1 ? &dt_font_big : &dt_font_huge).h;
  return h[i];
}
static int l_width_f(const dt_font_t *f, const char *s) {
  int w = 0;
  for (; !L_END(*s); s++) { const dt_glyph_t *g = l_glyph(f, (uint8_t)*s); if (g) w += g->adv; }
  return w;
}
#ifndef L_COUNT
#define L_COUNT(n) do {} while (0)          // the simulator counts decoded pixels here
#endif
#ifndef L_MISSING
#define L_MISSING(f, c) do {} while (0)     // the simulator records characters a font lacks
#endif
#define L_SWAP(v) ((uint16_t)(((v) >> 8) | ((v) << 8)))
#define L_RLE_KEEP 16                         // run-length decoders kept between strips
static int l_clip_w = L_W;                    // screen width: L_W, or LCD_WIDTH in landscape
// Text at x (align: 0 left, 1 centre, 2 right), y = top of the letters
DT_HOT static int l_text(int x, int y, int align, int size, pixel_t fg, pixel_t bg, const char *s) {
  const dt_font_t *f = l_font(size, s);
  l_box_t bx = l_font_box(f);
  int w = l_width_f(f, s);
  if (align == 1) x -= w / 2; else if (align == 2) x -= w;
  if (w <= 0) return 0;
  if (x < 0) x = 0;
  if (x + w > l_clip_w) w = l_clip_w - x;
  // 16 shades from the background to the text colour (kept for the last pair:
  // most text on a screen shares its colours)
  static pixel_t ramp[16], r_fg = 1, r_bg = 1;
  if (fg != r_fg || bg != r_bg) {
    uint16_t F = L_SWAP(fg), B = L_SWAP(bg);
    for (int a = 0; a < 16; a++) {
      int r = ((F >> 11) * a + (B >> 11) * (15 - a) + 7) / 15;
      int g = (((F >> 5) & 63) * a + ((B >> 5) & 63) * (15 - a) + 7) / 15;
      int b = ((F & 31) * a + (B & 31) * (15 - a) + 7) / 15;
      ramp[a] = L_SWAP((uint16_t)(r << 11 | g << 5 | b));
    }
    r_fg = fg; r_bg = bg;
  }
  // Run-length fonts can't jump to a row: each character's decoder (byte,
  // pixel) carries on from where the last strip stopped
  uint16_t rle_i[L_RLE_KEEP], rle_pos[L_RLE_KEEP];
  if (f->fmt == DT_FONT_RLE) for (int k = 0; k < L_RLE_KEEP; k++) rle_i[k] = rle_pos[k] = 0;
  int rows = SPI_BUFFER_SIZE / w;
  for (int r0 = 0; r0 < bx.h; r0 += rows) {
    int rh = bx.h - r0 < rows ? bx.h - r0 : rows;
    pixel_t *buf = spi_buffer;
    for (int i = 0; i < w * rh; i++) buf[i] = bg;
    int gx = 0, k = 0;
    for (const char *p = s; !L_END(*p); p++, k++) {
      const dt_glyph_t *g = l_glyph(f, (uint8_t)*p);
      if (!g || !g->adv) { L_MISSING(f, *p); if (!g) continue; }
      // glyph rows that fall in this strip: strip row r is glyph row (bx.top + r0 + r - yo)
      int gr0 = bx.top + r0 - g->yo, gr1 = gr0 + rh;
      if (gr0 < 0) gr0 = 0;
      if (gr1 > g->h) gr1 = g->h;
      if (g->w && gr0 < gr1) {
        const uint8_t *d = f->bits + g->off;
        int ox = gx + g->xo, oy = g->yo - bx.top - r0, gw = g->w;
        if (f->fmt != DT_FONT_RLE) {
          // 4 shades, 4 pixels a byte (shade 0..3 -> ramp 0, 5, 10, 15), or
          // 16 shades, 2 a byte: start straight at the first row in the strip
          bool two = f->fmt == DT_FONT_2BIT;
          for (int row = gr0; row < gr1; row++) {
            if ((unsigned)(oy + row) >= (unsigned)rh) continue;
            pixel_t *line = buf + (oy + row) * w + ox;
            int pos = row * gw;
            L_COUNT(gw);
            for (int col = 0; col < gw; col++, pos++) {
              int a = two ? ((d[pos >> 2] >> (6 - 2 * (pos & 3))) & 3) * 5
                          : (pos & 1) ? (d[pos >> 1] & 15) : (d[pos >> 1] >> 4);
              if (a && (unsigned)(ox + col) < (unsigned)w) line[col] = ramp[a];
            }
          }
        } else {
          // Runs: byte = shade << 4 | (length - 1). Walk them in order, keeping
          // row and column as we go (the H's chip has no divide instruction)
          bool keep = k < L_RLE_KEEP;
          int i = keep ? rle_i[k] : 0, pos = keep ? rle_pos[k] : 0, end = gr1 * gw;
          int row = pos / gw, col = pos - row * gw, si = -1, sp = 0;
          pixel_t *line = buf + (oy + row) * w + ox;
          while (pos < end) {
            uint8_t v = d[i];
            int a = v >> 4, n = (v & 15) + 1;
            if (pos + n > end) { si = i; sp = pos; }   // runs on into the next strip: start there again
            i++; pos += n;
            L_COUNT(n);
            while (n--) {
              if (a && row >= gr0 && (unsigned)(ox + col) < (unsigned)w && (unsigned)(oy + row) < (unsigned)rh)
                line[col] = ramp[a];
              if (++col == gw) { col = 0; row++; line += w; }
            }
          }
          if (keep) { rle_i[k] = si >= 0 ? si : i; rle_pos[k] = si >= 0 ? sp : pos; }
        }
      }
      gx += g->adv;
    }
    lcd_bulk(x, y + r0, w, rh);
  }
  return w;
}
// The stock screens Lite still shows (ui.c: touch calibration and test,
// message box, firmware update) are landscape: turn the screen for them and
// back, and write their text in the small smooth font, lines split at '\n'
void dtl_ui_landscape(bool on) {
  if (on) { lcd_set_rotation(0); l_clip_w = LCD_WIDTH; return; }
  l_clip_w = L_W;
  l_rotate();
  L.dirty = true;
}
void dtl_ui_text(int x, int y, const char *s) {
  for (;;) {
    l_text(x, y, 0, 1, foreground_color, background_color, s);
    while (!L_END(*s)) s++;
    if (!*s++) return;
    y += 14;
  }
}
// Lines of text, one per '\n', each step pixels below the last
static void l_lines(int x, int y, int size, pixel_t fg, int step, const char *s) {
  for (;;) {
    l_text(x, y, 0, size, fg, C_BG, s);
    while (!L_END(*s)) s++;
    if (!*s++) return;
    y += step;
  }
}
static void l_hline(int y, pixel_t c) { l_fill(0, y, L_W, 1, c); }
// True while redrawing after a sweep: the screen is not cleared first, values are
// redrawn in place (text paints its own background), so nothing blinks
static bool l_live;
// Text in a fixed-width field: the text, then the rest of the field cleared,
// so a shorter new value leaves nothing of the old one behind
static void l_textf(int x, int y, int align, int size, pixel_t fg, pixel_t bg, int fw, const char *s) {
  int w = l_text(x, y, align, size, fg, bg, s), h = l_font_h(size);
  if (w >= fw) return;
  int x0 = align == 1 ? x - fw / 2 : align == 2 ? x - fw : x;
  int tx = align == 1 ? x - w / 2 : align == 2 ? x - w : x;
  if (tx > x0) l_fill(x0, y, tx - x0, h, bg);
  if (tx + w < x0 + fw) l_fill(tx + w, y, x0 + fw - tx - w, h, bg);
}

#ifndef ARG_F
#define ARG_F(x) (x)
#endif

static void l_fmt_mhz(char *b, int n, freq_t f) { plot_printf(b, n, "%.3f MHz", ARG_F((float)f / 1e6f)); }

// Battery, at the right end of the title bar: percent from the cell voltage, on the
// same scale as the H4 build (3.2 V = 0 %, 4.1 V = 100 %), white on red at 10 % or
// less. Nothing is drawn on boards that cannot measure it (older NanoVNA-H boards
// without diode D2: adc_vbat_read() gives -1). The reading is cached for 5 s.
static int16_t l_bat_pct = -1;               // percent in the title bar now (-1: none)
static int     l_bat_w;                      // width kept for it (0: none)
static void l_battery(void) {
  int v = adc_vbat_read(), p = -1;
  if (v > 0) { p = (v - 3200) * 100 / 900; if (p < 0) p = 0; if (p > 100) p = 100; }
  if (l_live && p == l_bat_pct) return;      // after a sweep: redraw only when it changed
  l_bat_pct = p;
  l_bat_w = p < 0 ? 0 : l_width_f(&dt_font_smallb, "100%");
  if (p < 0) return;
  char b[6];
  plot_printf(b, sizeof b, "%d%c", p, '%');
  l_textf(L_W - 4, 4, 2, 1, p <= 10 ? C_TEXT : C_BG, p <= 10 ? C_BAD : C_ACCENT, l_bat_w, b);
}

static void l_title(const char *t, const char *right) {
  if (!l_live) {
    l_fill(0, 0, L_W, L_BAR_H, C_ACCENT);
    l_text(4, 4, 0, 1, C_BG, C_ACCENT, "DT");
    l_text(24, 4, 0, 1, C_BG, C_ACCENT, t);
  }
  l_battery();
  if (!l_live && right) l_text(L_W - 4 - (l_bat_w ? l_bat_w + 6 : 0), 4, 2, 1, C_BG, C_ACCENT, right);
}

static void l_keys(const char *a, const char *b, const char *c, const char *d) {
  if (l_live) return;
  const char *k[4] = {a, b, c, d};
  int w = L_W / 4;
  l_fill(0, L_KEYS_Y, L_W, L_KEYS_H, C_BG);
  for (int i = 0; i < 4; i++) {
    if (!k[i]) continue;
    l_fill(i * w + 2, L_KEYS_Y + 3, w - 4, L_KEYS_H - 5, i == 3 ? C_ACCENT : C_KEY);
    l_text(i * w + w / 2, L_KEYS_Y + (L_KEYS_H - 10) / 2, 1, 1, i == 3 ? C_BG : C_TEXT, i == 3 ? C_ACCENT : C_KEY, k[i]);
  }
}

// "Measuring..." where the soft keys are, while a blocking sweep runs
static void l_busy(void) {
  l_fill(0, L_KEYS_Y, L_W, L_KEYS_H, C_BG);
  l_text(L_W / 2, L_KEYS_Y + 12, 1, 1, C_ACCENT, C_BG, "Measuring...");
}

static bool l_cal_ok(void) { return (cal_status & CALSTAT_APPLY) != 0; }

static int l_stars(float swr) {
  return swr < 1.205f ? 5 : swr < 1.505f ? 4 : swr < 2.005f ? 3 : swr < 2.505f ? 2 : 1;
}
static void l_draw_stars(int x, int y, int n) {
  for (int i = 0; i < 5; i++) l_fill(x + i * 14, y, 10, 10, i < n ? C_ACCENT : C_LINE);
}

//------------------------------------------------------------------------------
// Bands and sweeps
//------------------------------------------------------------------------------
static void l_go(uint8_t v, uint8_t sel) {
  L.view = v; L.sel = sel; L.top = 0; L.dirty = true; L.about_taps = 0; L.dfu_armed = 0;
}

static void l_open_band(int b) {
  dt_enter();
  dt_select_band(b);
  if ((L_CFG_BAND & 0x1F) != b + 1) {
    L_CFG_BAND = (uint8_t)((L_CFG_BAND & ~0x1F) | ((b + 1) & 0x1F));
    config_save();
  }
  L.have = false;
  L.marker = sweep_points / 2;
}

static void l_band_step(int dir) {
  int b = dt_band + dir;
  if (b < 0) b = DT_BAND_COUNT - 1;
  if (b >= DT_BAND_COUNT) b = 0;
  l_open_band(b);
  L.dirty = true;
}

static void l_tune_apply(void) {
  dt_tune_set(L.tune_f);
  L.tune_best = 0;
  L.live = true;
}

static void l_tune_open(void) {
  freq_t f = dt_band >= 0 ? (dt_target_freq ? dt_target_freq : dt_band_center(dt_band)) : 14200000;
  if (L.have && (L.res.flags & 0x80) && !(L.res.flags & 0x40) && L.res.f_dip >= frequency0 && L.res.f_dip <= frequency1) f = L.res.f_dip;
  L.tune_step = f >= 100000000 ? 2 : 1;
  freq_t st = l_tune_steps[L.tune_step];
  L.tune_f = (f + st / 2) / st * st;
  dt_enter();
  dt_tune_reset();
  l_tune_apply();
  l_go(LV_TUNE, 0);
}

static void l_tune_leave(void) {
  set_sweep_points(SWEEP_POINTS_MAX);
  if (dt_band >= 0) dt_select_band(dt_band);
}

//------------------------------------------------------------------------------
// Calibration wizard (same part checks as the H4)
//------------------------------------------------------------------------------
static float l_mag(const float *v) { return vna_sqrtf(v[0] * v[0] + v[1] * v[1]); }

static uint8_t l_cal_check(uint8_t step) {
  int n = sweep_points, judged = 0, v_load = 0, v_open = 0, v_short = 0, v_openload = 0;
  for (int i = 0; i < n; i++) {
    const float *o = cal_data[CAL_OPEN][i], *s = cal_data[CAL_SHORT][i], *l = cal_data[CAL_LOAD][i];
    if (step == 0) {
      if (getFrequency(i) > 300000000U) continue;
      judged++;
      if (l_mag(o) < 0.25f) v_load++;
    } else if (step == 1) {
      judged++;
      if (l_mag(s) < 0.25f * l_mag(o)) v_load++;
      else if (l_mag(o) < 0.25f * l_mag(s)) v_openload++;
      else if (s[0] * o[0] + s[1] * o[1] > 0) v_open++;
    } else {
      judged++;
      float mo = l_mag(o), ms = l_mag(s), ml = l_mag(l);
      if (ml > 0.25f * (mo + ms)) {
        float dopen = (l[0] - o[0]) * (l[0] - o[0]) + (l[1] - o[1]) * (l[1] - o[1]);
        float dshort = (l[0] - s[0]) * (l[0] - s[0]) + (l[1] - s[1]) * (l[1] - s[1]);
        if (dopen < dshort) v_open++; else v_short++;
      }
    }
  }
  int half = judged / 2;
  if (!judged) return 0;
  if (v_openload > half) return 4;
  if (v_load > half) return 3;
  if (v_open > half) return 1;
  if (v_short > half) return 2;
  return 0;
}

static void l_render(void);

static void l_cal_begin(uint8_t r) {
  L.cal_range = r;
  set_sweep_points(SWEEP_POINTS_MAX);
  set_sweep_frequency(ST_START, l_cal_ranges[r].lo);
  set_sweep_frequency(ST_STOP, l_cal_ranges[r].hi);
  cal_status = 0;
  L.cal_step = L.cal_warn = 0;
  l_go(LV_CAL_STEP, 0);
}

static void l_cal_advance(void) {
  L.cal_warn = 0;
  if (L.cal_step < 2) { L.cal_step++; L.dirty = true; return; }
  cal_done();
  dt_cal_repair();
  uint8_t slot = l_cal_ranges[L.cal_range].slot;
  current_props._reserved = 0;
  L.cal_bad = caldata_save(slot) != 0 || !caldata_verify(slot);
  l_go(LV_CAL_DONE, 0);
}

static void l_cal_measure(void) {
  l_busy();
  cal_collect(l_cal_type[L.cal_step]);
  L.cal_warn = l_cal_check(L.cal_step);
  if (!L.cal_warn) l_cal_advance();
  L.dirty = true;
}

//------------------------------------------------------------------------------
// Cable Check: length and far end, from the HF (or VHF) calibration sweep
//------------------------------------------------------------------------------
static void l_cable_measure(void) {
  l_busy();
  int s = dt_cal_slot_for(3000000, 28000000);
  if (s < 0) s = dt_cal_slot_for(50000000, 200000000);
  L.cab.flags = 0;
  if (s >= 0) {
    load_properties(s);
    dt_sweep_now(cal_frequency0, cal_frequency1, SWEEP_POINTS_MAX);
    dt_cable_analyze(&L.cab, cal_frequency0, cal_frequency1);
  }
  L.cab_done = 1;
  if (dt_band >= 0) dt_select_band(dt_band);
  L.dirty = true;
}

//------------------------------------------------------------------------------
// Coax Test: velocity factor from a known length, impedance from open and short
//------------------------------------------------------------------------------
#define L_CX_NOCAL   1
#define L_CX_LOADED  2
#define L_CX_LONG    3
#define L_CX_NOSHORT 4
#define L_CX_SHORTED 5
static const int16_t l_cx_steps[3] = {1, 10, 100};   // 0.1, 1, 10 ft or m

static void l_cx_restore(void) {
  if (dt_band >= 0) dt_select_band(dt_band);
  else { int sl = dt_any_cal_slot(); if (sl >= 0) load_properties(sl); }
}
static void l_cx_open(void) {
  l_busy();
  L.cx_err = 0;
  if (dt_coaxtest_open(&L.cx) < 0) L.cx_err = L_CX_NOCAL;
  else if (!(L.cx.flags & DT_CABLE_VALID)) L.cx_err = L_CX_NOCAL;
  else if (L.cx.flags & DT_CABLE_LOADED) L.cx_err = L_CX_LOADED;
  else if (L.cx.flags & DT_CABLE_ALIAS) L.cx_err = L_CX_LONG;
  else if (L.cx.flags & DT_CABLE_SHORT) L.cx_err = L_CX_SHORTED;
  else L.cx_step = 2;
  l_cx_restore();
  L.dirty = true;
}
static void l_cx_short(void) {
  l_busy();
  dt_cable_t c;
  float z = dt_coaxtest_z0(&c);
  L.cx_err = 0;
  if (z < 0) L.cx_err = L_CX_NOSHORT;
  else { L.cx_z0 = z; L.cx_step = 3; }
  l_cx_restore();
  L.dirty = true;
}
// Real length in metres, 0 if not given
static float l_cx_len_m(void) {
  float v = L.cx_len10 / 10.0f;
  return (L_CFG_FLAGS & L_FLAG_METRES) ? v : v / 3.28084f;
}

//------------------------------------------------------------------------------
// Screens
//------------------------------------------------------------------------------
static void l_list(const char *title, int n, const char *(*label)(int), const char *(*value)(int)) {
  if (L.sel < L.top) L.top = L.sel;
  if (L.sel >= L.top + L_ROWS) L.top = L.sel - L_ROWS + 1;
  l_title(title, NULL);
  for (int r = 0; r < L_ROWS; r++) {
    int i = L.top + r, y = L_BAR_H + r * L_ROW_H;
    bool on = i == L.sel;
    pixel_t bg = on ? C_KEY : C_BG;
    l_fill(0, y, L_W, L_ROW_H, bg);
    if (i >= n) continue;
    if (on) l_fill(0, y, 4, L_ROW_H, C_ACCENT);
    l_text(12, y + 6, 0, 2, on ? C_ACCENT : C_TEXT, bg, label(i));
    if (value) { const char *v = value(i); if (v) l_text(L_W - 8, y + 10, 2, 1, C_MUTED, bg, v); }
  }
}

static const char *l_menu_label(int i) { return l_menu[i]; }
static const char *l_menu_value(int i) {
  static const char *const gen[3] = {"Si5351", "MS5351", "SWC5351"};
  if (i == LM_CHECK && dt_band >= 0) return dt_bands[dt_band].name;
  if (i == LM_CABLE) return l_coax[L_CFG_COAX % L_COAX_COUNT].name;
  if (i == LM_GEN) return gen[config._band_mode % 3];
  if (i == LM_ROT) return (L_CFG_FLAGS & L_FLAG_ROT_ALT) ? "turned" : "ports up";
  if (i == LM_JOG) return (L_CFG_FLAGS & L_FLAG_JOG_REV) ? "reversed" : "normal";
  if (i == LM_ITU) return dt_itu_name(dt_itu);
  if (i == LM_LINK) return VNA_MODE(VNA_MODE_CONNECTION) ? "serial port" : "USB";
  if (i == LM_DFU) return L.dfu_armed ? "press again" : "DFU mode";
  return NULL;
}
static const char *l_cal_value(int i) {
  static const char *const span[L_CAL_PRESETS] = {"1.5-31 MHz", "45-475 MHz", "800-1000"};
  return span[i];
}
static const char *l_band_label(int i) { return dt_bands[i].name; }
static const char *l_band_value(int i) { return dt_band_cal_slot(i) >= 0 ? NULL : "NO CAL"; }
static const char *l_cal_label(int i) { return l_cal_ranges[i].name; }

// SWR value colour: green to 1.5, yellow to 2, red above
static pixel_t l_swr_color(float swr) { return swr <= 1.5f ? C_GOOD : swr <= 2.0f ? C_ACCENT : C_BAD; }
// A label on the left and a value on the right, small font
static void l_row(int y, const char *label, const char *value, pixel_t vc) {
  int lw = l_text(8, y, 0, 1, C_MUTED, C_BG, label);
  l_textf(L_W - 8, y, 2, 1, vc, C_BG, L_W - 24 - lw, value);   // the value's field ends where the label does
}
// SWR curve across the sweep, 1:1 at the bottom to top:1 at the top, drawn as
// vertical spans. Each point's strip is cleared and its grid lines and marker
// redrawn just before its span goes in, so a new sweep replaces the old curve
// strip by strip instead of the whole graph blinking
static void l_curve(int gx, int gy, int gw, int gh, float top, const int16_t *grid, const pixel_t *gcol, int ng, int mark) {
  int n = sweep_points, py = -1;
  if (n < 2) return;
  // Point i's column is gx + i * (gw - 2) / (n - 1), stepped with a remainder
  // instead of divided (no divide instruction on the H's chip)
  int span = gw - 2, den = n - 1, x = gx, xr = 0;
  for (int i = 0; i < n; i++) {
    int nx = x, nxr = xr + span;
    while (nxr >= den) { nxr -= den; nx++; }
    int xe = i + 1 < n ? nx : gx + gw;
    l_fill(x, gy, xe - x, gh, C_BG);
    for (int k = 0; k < ng; k++) l_fill(x, grid[k], xe - x, 1, gcol[k]);
    if (mark >= x && mark < xe) l_fill(mark, gy, 1, gh, C_TEXT);
    float v = dt_swr_point(i);
    if (!(v < top)) v = top;
    int y = gy + gh - 2 - (int)((v - 1.0f) / (top - 1.0f) * (gh - 3));
    int y0 = py < 0 ? y : (py < y ? py : y), y1 = py < 0 ? y : (py > y ? py : y);
    l_fill(x, y0, 2, y1 - y0 + 2, C_ACCENT);
    py = y;
    x = nx; xr = nxr;
  }
}

static void l_check_screen(void) {
  char b[32];
  freq_t target = dt_target_freq ? dt_target_freq : get_sweep_frequency(ST_CENTER);
  bool ok = L.have && (L.res.flags & 0x80) && !(L.res.flags & 0x40);
  uint8_t mode = !L.have ? 0 : !ok ? 1 : 2;          // the layout changes with these: draw it all
  if (mode != L.mode) l_live = false;
  L.mode = mode;
  l_title("ANTENNA CHECK", dt_band >= 0 ? dt_bands[dt_band].name : NULL);
  if (!l_live) l_fill(0, L_BAR_H, L_W, L_KEYS_Y - L_BAR_H, C_BG);
  float t_swr = 99, t_r = 0, t_x = 0;
  if (ok) dt_at_freq(target, &t_swr, &t_r, &t_x);
  // Big SWR at the target, verdict and stars beside it
  if (mode == 0) l_text(8, 34, 0, 2, C_MUTED, C_BG, "Measuring...");
  else if (mode == 1) {
    l_text(8, 26, 0, 4, C_BAD, C_BG, "No load");
    l_text(8, 70, 0, 1, C_MUTED, C_BG, "Check the coax and connector.");
  } else {
    if (t_swr < 10.0f) plot_printf(b, sizeof b, "%.2f", ARG_F(t_swr)); else strcpy(b, "HIGH");
    pixel_t c = l_swr_color(t_swr);
    l_textf(8, 26, 0, 5, c, C_BG, 166, b);
    l_textf(L_W - 8, 28, 2, 2, c, C_BG, 64, t_swr <= 1.5f ? "GOOD" : t_swr <= 2.0f ? "OK" : "HIGH");
    if (l_cal_ok() && !(L.res.flags & 0x20)) l_draw_stars(L_W - 74, 58, l_stars(t_swr));
    else l_fill(L_W - 74, 58, 70, 10, C_BG);
  }
  int y = 88;
  if (!l_live) l_hline(y - 4, C_LINE);
  if (ok) {
    plot_printf(b, sizeof b, "%.2f at %.3f", ARG_F(L.res.swr), ARG_F((float)L.res.f_dip / 1e6f));
    l_row(y, "BEST SWR", b, C_TEXT); y += 14;
    plot_printf(b, sizeof b, "%.1f %c j%.1f", ARG_F(t_r), t_x < 0 ? '-' : '+', ARG_F(t_x < 0 ? -t_x : t_x));
    l_row(y, "Z AT TARGET", b, C_TEXT); y += 14;
  } else y += 28;
  l_fmt_mhz(b, sizeof b, target);
  l_row(y, "TARGET", b, C_ACCENT); y += 14;
  // MODE sits under TARGET; tap it or push the jog to step the band-plan segment
  { int lw = l_text(16, y, 0, 1, C_MUTED, C_BG, "MODE (TAP OR PUSH)");
    l_textf(L_W - 8, y, 2, 1, C_ACCENT, C_BG, L_W - 32 - lw, dt_band >= 0 ? dt_mode_name(dt_mode) : "-"); }
  y += 16;
  // Trim advice
  const char *sub = "";
  pixel_t ac = C_MUTED;
  b[0] = 0;
  if (!l_cal_ok()) { strcpy(b, "NOT CALIBRATED"); ac = C_WARN; }
  else if (ok && !(L.res.flags & 0x20)) {
    float ratio = (float)L.res.f_dip / (float)target;
    float pct = (ratio < 1.0f ? 1.0f - ratio : ratio - 1.0f) * 100.0f;
    if (L.res.flags & 0x01)      strcpy(b, "SHORTEN");
    else if (L.res.flags & 0x02) strcpy(b, "LENGTHEN");
    else if (pct < 0.3f)         strcpy(b, "ON TARGET");
    else plot_printf(b, sizeof b, "%s %.1f%%", ratio < 1.0f ? "SHORTEN" : "LENGTHEN", ARG_F(pct));
    ac = pct < 0.3f && !(L.res.flags & 0x03) ? C_GOOD : C_ACCENT;
    if (L.res.flags & 0x03) sub = "The dip is outside the sweep.";
  } else if (ok) strcpy(b, "NO DIP: dummy load?");
  l_textf(8, y, 0, 2, ac, C_BG, L_W - 16, b);
  l_textf(8, y + 24, 0, 1, C_MUTED, C_BG, L_W - 16, sub);
  // SWR across the band, 1:1 to 3:1, with the target marked
  int gx = 20, gy = 188, gw = L_W - 28, gh = 80;
  const int16_t grid[2] = {(int16_t)(gy + gh - 1), (int16_t)(gy + gh / 2)};   // 1:1, 2:1
  const pixel_t gcol[2] = {C_LINE, C_LINE};
  if (!l_live) {
    l_text(8, gy, 0, 1, C_MUTED, C_BG, "3");
    l_text(8, gy + gh / 2 - 5, 0, 1, C_MUTED, C_BG, "2");
  }
  if (L.have && sweep_points > 1) {
    int mark = -1;
    if (target >= frequency0 && target <= frequency1 && frequency1 > frequency0)
      mark = gx + (int)((float)(target - frequency0) / (float)(frequency1 - frequency0) * (gw - 2));
    l_curve(gx, gy, gw, gh, 3.0f, grid, gcol, 2, mark);
  } else for (int k = 0; k < 2; k++) l_fill(gx, grid[k], gw, 1, gcol[k]);
  l_keys("BAND-", l_cal_ok() ? "BANDS" : "CAL", "BAND+", "MENU");
}

static void l_tune_screen(void) {
  char b[32];
  l_title("TUNE MODE", NULL);
  if (!l_live) l_fill(0, L_BAR_H, L_W, L_KEYS_Y - L_BAR_H, C_BG);
  if (L.tune_swr > 0 && L.tune_swr < 10.0f) {
    plot_printf(b, sizeof b, "%.2f", ARG_F(L.tune_swr));
    l_textf(8, 26, 0, 5, l_swr_color(L.tune_swr), C_BG, 166, b);
  } else l_textf(8, 26, 0, 5, C_BAD, C_BG, 166, "HIGH");
  b[0] = 0;
  if (L.tune_best > 0) plot_printf(b, sizeof b, "best %.2f", ARG_F(L.tune_best));
  l_textf(L_W - 8, 32, 2, 1, C_MUTED, C_BG, 70, b);
  int y = 88;
  if (!l_live) l_hline(y - 4, C_LINE);
  l_text(8, y, 0, 1, C_MUTED, C_BG, "FREQUENCY");
  l_fmt_mhz(b, sizeof b, L.tune_f);
  l_textf(8, y + 14, 0, 2, C_ACCENT, C_BG, L_W - 16, b); y += 44;
  plot_printf(b, sizeof b, "%u kHz", (unsigned)(l_tune_steps[L.tune_step] / 1000));
  l_row(y, "STEP", b, C_TEXT); y += 14;
  plot_printf(b, sizeof b, "%.1f %c j%.1f", ARG_F(L.tune_r), L.tune_x < 0 ? '-' : '+', ARG_F(L.tune_x < 0 ? -L.tune_x : L.tune_x));
  l_row(y, "IMPEDANCE", b, C_TEXT);
  // Meter: 1 to 3, green to 1.5, yellow to 2
  int mx = 8, my = 200, mw = L_W - 16, mh = 24;
  float v = L.tune_swr > 0 ? L.tune_swr : 3.0f;
  if (!(v < 3.0f)) v = 3.0f;
  int w = (int)((v - 1.0f) / 2.0f * mw);
  if (w < 2) w = 2;
  if (w > mw) w = mw;
  l_fill(mx, my - 3, mw, 3, C_BG); l_fill(mx, my + mh, mw, 3, C_BG);   // old best marker ends
  l_fill(mx, my, w, mh, l_swr_color(v));                               // bar, then the rest: no clear first
  if (w < mw) l_fill(mx + w, my, mw - w, mh, C_KEY);
  if (L.tune_best > 0 && L.tune_best < 3.0f) l_fill(mx + (int)((L.tune_best - 1.0f) / 2.0f * mw), my - 3, 2, mh + 6, C_TEXT);
  l_text(mx, my + mh + 4, 0, 1, C_MUTED, C_BG, "1"); l_text(mx + mw / 4, my + mh + 4, 1, 1, C_MUTED, C_BG, "1.5");
  l_text(mx + mw / 2, my + mh + 4, 1, 1, C_MUTED, C_BG, "2"); l_text(mx + mw, my + mh + 4, 2, 1, C_MUTED, C_BG, "3+");
  l_keys("STEP", "-", "+", "MENU");
}

#define L_CHART_X 22
#define L_CHART_W (L_W - L_CHART_X - 8)
static void l_chart_screen(void) {
  char b[40];
  l_title("SWR CHART", dt_band >= 0 ? dt_bands[dt_band].name : NULL);
  int gx = L_CHART_X, gy = 50, gw = L_CHART_W, gh = 220, n = sweep_points;
  int16_t grid[4]; pixel_t gcol[4];
  for (int k = 1; k <= 4; k++) {                               // 1 to 4 : 1
    grid[k - 1] = gy + gh - 1 - (k - 1) * (gh - 1) / 3;
    gcol[k - 1] = k == 2 ? C_MUTED : C_LINE;
  }
  if (!l_live) {
    l_fill(0, L_BAR_H, L_W, L_KEYS_Y - L_BAR_H, C_BG);
    for (int k = 0; k < 4; k++) {
      plot_printf(b, sizeof b, "%d", k + 1);
      l_text(gx - 6, grid[k] - 5, 2, 1, C_MUTED, C_BG, b);
    }
  }
  if (L.marker < 0) L.marker = 0;
  if (L.marker >= n) L.marker = n - 1;
  if (L.have && n > 1) {
    l_curve(gx, gy, gw, gh, 4.0f, grid, gcol, 4, gx + L.marker * (gw - 2) / (n - 1));
    float v = dt_swr_point(L.marker);
    plot_printf(b, sizeof b, "%.3f MHz", ARG_F((float)getFrequency(L.marker) / 1e6f));
    l_textf(8, L_BAR_H + 6, 0, 1, C_TEXT, C_BG, 100, b);
    if (v < 10.0f) plot_printf(b, sizeof b, "SWR %.2f", ARG_F(v)); else strcpy(b, "SWR HIGH");
    l_textf(L_W - 8, L_BAR_H + 4, 2, 2, v < 10.0f ? l_swr_color(v) : C_BAD, C_BG, 120, b);
  } else for (int k = 0; k < 4; k++) l_fill(gx, grid[k], gw, 1, gcol[k]);
  l_keys("BAND-", "BANDS", "BAND+", "MENU");
}

//------------------------------------------------------------------------------
// Smith chart. The H has no screen buffer, so the chart is drawn into
// spi_buffer a strip of rows at a time and sent to the screen: each sweep
// redraws it whole, with no clear and no blink. The grid is a table of points
// (dtl_smith_grid.h, from tools/dtlsmith.py): no maths at draw time.
//------------------------------------------------------------------------------
#include "dtl_smith_grid.h"
#define L_SM_BOX  (2 * L_SM_R + 4)              // 220: the chart and a 2 px margin
#define L_SM_X    ((L_W - L_SM_BOX) / 2)        // 10
#define L_SM_Y    (L_KEYS_Y - L_SM_BOX)         // 60: the box ends at the soft keys
#define L_SM_C    (L_SM_R + 2)                  // centre, in box pixels
static uint8_t l_sm_pt[SWEEP_POINTS_MAX][2];    // trace points, box pixels

// Box pixel of reflection coefficient gr + j gi, kept inside the box
static void l_smith_px(float gr, float gi, uint8_t *p) {
  float v[2] = {gr * L_SM_R, -gi * L_SM_R};
  for (int k = 0; k < 2; k++) {
    int q = L_SM_C + (int)(v[k] + (v[k] < 0 ? -0.5f : 0.5f));
    p[k] = q < 0 ? 0 : q >= L_SM_BOX ? L_SM_BOX - 1 : q;
  }
}
// The trace point nearest box pixel (x, y)
static int l_smith_nearest(int x, int y) {
  int best = 0, bd = 1 << 30;
  for (int i = 0; i < sweep_points; i++) {
    int dx = l_sm_pt[i][0] - x, dy = l_sm_pt[i][1] - y, d = dx * dx + dy * dy;
    if (d < bd) { bd = d; best = i; }
  }
  return best;
}
static pixel_t *l_sb;                           // strip being drawn: buffer, first row, rows
static int l_sr0, l_srh;
static void l_sm_dot(int x, int y, pixel_t c) {
  y -= l_sr0;
  if ((unsigned)x < L_SM_BOX && (unsigned)y < (unsigned)l_srh) l_sb[y * L_SM_BOX + x] = c;
}
// A line in box pixels, its part in the strip; thick: 2 px
static void l_sm_line(int x0, int y0, int x1, int y1, pixel_t c, bool thick) {
  int lo = y0 < y1 ? y0 : y1, hi = y0 < y1 ? y1 : y0;
  if (hi + 1 < l_sr0 || lo >= l_sr0 + l_srh) return;       // misses the strip
  int dx = x1 > x0 ? x1 - x0 : x0 - x1, sx = x0 < x1 ? 1 : -1;
  int dy = y1 > y0 ? y0 - y1 : y1 - y0, sy = y0 < y1 ? 1 : -1, e = dx + dy;
  for (;;) {
    l_sm_dot(x0, y0, c);
    if (thick) { l_sm_dot(x0 + 1, y0, c); l_sm_dot(x0, y0 + 1, c); l_sm_dot(x0 + 1, y0 + 1, c); }
    if (x0 == x1 && y0 == y1) break;
    int e2 = 2 * e;
    if (e2 >= dy) { e += dy; x0 += sx; }
    if (e2 <= dx) { e += dx; y0 += sy; }
  }
}
static void l_smith_chart(void) {
  static const pixel_t gc[3] = {C_LINE, C_MUTED, C_GOOD};   // grid, outer circle, SWR 2:1
  int n = L.have && sweep_points > 1 ? sweep_points : 0;
  for (int i = 0; i < n; i++) {
    float gr, gi, r, x;
    dt_point(i, &gr, &gi, &r, &x);
    l_smith_px(gr, gi, l_sm_pt[i]);
  }
  int rows = SPI_BUFFER_SIZE / L_SM_BOX;
  for (l_sr0 = 0; l_sr0 < L_SM_BOX; l_sr0 += rows) {
    l_srh = L_SM_BOX - l_sr0 < rows ? L_SM_BOX - l_sr0 : rows;
    l_sb = spi_buffer;
    for (int i = 0; i < L_SM_BOX * l_srh; i++) l_sb[i] = C_BG;
    for (const int8_t *p = l_smith_grid; *p; ) {           // count, colour, points
      int k = *p++;
      pixel_t c = gc[*p++];
      for (int j = 1; j < k; j++, p += 2) l_sm_line(L_SM_C + p[0], L_SM_C + p[1], L_SM_C + p[2], L_SM_C + p[3], c, false);
      p += 2;
    }
    for (int i = 1; i < n; i++) l_sm_line(l_sm_pt[i - 1][0], l_sm_pt[i - 1][1], l_sm_pt[i][0], l_sm_pt[i][1], C_ACCENT, true);
    if (n) {                                                // marker: a 9 px square
      int mx = l_sm_pt[L.marker][0], my = l_sm_pt[L.marker][1];
      for (int d = -4; d <= 4; d++) {
        l_sm_dot(mx + d, my - 4, C_TEXT); l_sm_dot(mx + d, my + 4, C_TEXT);
        l_sm_dot(mx - 4, my + d, C_TEXT); l_sm_dot(mx + 4, my + d, C_TEXT);
      }
    }
    lcd_bulk(L_SM_X, L_SM_Y + l_sr0, L_SM_BOX, l_srh);
  }
}
static void l_smith_screen(void) {
  char b[40];
  l_title("SMITH CHART", dt_band >= 0 ? dt_bands[dt_band].name : NULL);
  if (!l_live) l_fill(0, L_BAR_H, L_W, L_KEYS_Y - L_BAR_H, C_BG);
  int n = sweep_points;
  if (L.marker < 0) L.marker = 0;
  if (L.marker >= n) L.marker = n - 1;
  if (L.have && n > 1) {
    float gr, gi, r, x;
    dt_point(L.marker, &gr, &gi, &r, &x);
    float v = dt_swr_point(L.marker);
    plot_printf(b, sizeof b, "%.3f MHz", ARG_F((float)getFrequency(L.marker) / 1e6f));
    l_textf(8, L_BAR_H + 6, 0, 1, C_TEXT, C_BG, 100, b);
    if (v < 10.0f) plot_printf(b, sizeof b, "SWR %.2f", ARG_F(v)); else strcpy(b, "SWR HIGH");
    l_textf(L_W - 8, L_BAR_H + 4, 2, 2, v < 10.0f ? l_swr_color(v) : C_BAD, C_BG, 120, b);
    plot_printf(b, sizeof b, "Z %.1f %c j%.1f", ARG_F(r), x < 0 ? '-' : '+', ARG_F(x < 0 ? -x : x));
    l_textf(8, L_BAR_H + 24, 0, 1, C_MUTED, C_BG, 150, b);
  }
  if (!l_live) l_text(L_W - 8, L_BAR_H + 24, 2, 1, C_GOOD, C_BG, "SWR 2:1");   // the green circle
  l_smith_chart();
  l_keys("BAND-", "BANDS", "BAND+", "MENU");
}

static void l_cable_screen(void) {
  char b[32];
  l_title("CABLE CHECK", NULL);
  l_fill(0, L_BAR_H, L_W, L_KEYS_Y - L_BAR_H, C_BG);
  int ci = L_CFG_COAX % L_COAX_COUNT;
  bool feet = !(L_CFG_FLAGS & L_FLAG_METRES);
  if (!L.cab_done) {
    l_lines(8, 30, 2, C_TEXT, 26, "Far end open,\nthen MEASURE");
  } else if (!(L.cab.flags & DT_CABLE_VALID) || (L.cab.flags & DT_CABLE_ALIAS)) {
    l_text(8, 30, 0, 2, C_WARN, C_BG, (L.cab.flags & DT_CABLE_ALIAS) ? "Too long" : "No reading");
    l_text(8, 58, 0, 1, C_MUTED, C_BG, (L.cab.flags & DT_CABLE_ALIAS) ? "Too long to measure." : "Calibrate the HF range first.");
  } else if (L.cab.flags & DT_CABLE_LOADED) {
    l_text(8, 30, 0, 2, C_WARN, C_BG, "Far end loaded");
    l_text(8, 58, 0, 1, C_MUTED, C_BG, "Take the antenna or load off.");
  } else {
    float len = 299792458.0f * l_coax[ci].vf * L.cab.delay / 2;
    plot_printf(b, sizeof b, feet ? "%.1f" : "%.2f", ARG_F(feet ? len * 3.28084f : len));
    int w = l_text(8, 26, 0, 5, C_TEXT, C_BG, b);
    l_text(14 + w, 56, 0, 2, C_TEXT, C_BG, feet ? "ft" : "m");
    bool sh = L.cab.flags & DT_CABLE_SHORT;
    l_text(8, 86, 0, 2, sh ? C_WARN : C_GOOD, C_BG, sh ? "SHORT" : "OPEN END");
    if (sh) {
      l_lines(8, 112, 1, C_MUTED, 12, "Should it be open? Then there's\na short at this distance.");
    }
  }
  int y = 150;
  l_hline(y - 6, C_LINE);
  plot_printf(b, sizeof b, "%s  VF %.2f", l_coax[ci].name, ARG_F(l_coax[ci].vf));
  l_row(y, "COAX (jog)", b, C_ACCENT);
  l_text(8, y + 18, 0, 1, C_MUTED, C_BG, "Length uses the coax's VF.");
  l_keys("COAX", feet ? "M" : "FT", "MEASURE", "MENU");
}

static void l_coax_screen(void) {
  char b[40];
  bool feet = !(L_CFG_FLAGS & L_FLAG_METRES);
  const char *u = feet ? "ft" : "m";
  l_title("COAX TEST", NULL);
  if (!l_live || L.cx_step) l_fill(0, L_BAR_H, L_W, L_KEYS_Y - L_BAR_H, C_BG);
  else l_fill(0, 44, L_W, 62, C_BG);            // a jog step: only the length
  if (L.cx_step == 0) {
    l_text(8, 28, 0, 1, C_MUTED, C_BG, "Real length of the cable (optional)");
    if (L.cx_len10) {
      plot_printf(b, sizeof b, "%d.%d", L.cx_len10 / 10, L.cx_len10 % 10);
      int w = l_text(8, 50, 0, 5, C_TEXT, C_BG, b);
      l_text(14 + w, 80, 0, 2, C_TEXT, C_BG, u);
    } else l_text(8, 66, 0, 2, C_MUTED, C_BG, "Not given");
    int st = l_cx_steps[L.cx_lstep];
    if (st < 10) plot_printf(b, sizeof b, "0.1 %s", u);
    else plot_printf(b, sizeof b, "%d %s", st / 10, u);
    l_row(116, "STEP (TAP TO CHANGE)", b, C_ACCENT);
    l_lines(8, 144, 1, C_TEXT, 14, "Enter the length you measured and\nCoax Test works out its velocity\nfactor (VF). Leave it at 0 to skip:\nthe impedance (Z0) needs no length.");
    l_keys("MENU", "-", "+", "NEXT");
    return;
  }
  if (L.cx_step == 1 || L.cx_step == 2) {
    plot_printf(b, sizeof b, "Step %d of 2", L.cx_step);
    l_text(8, 28, 0, 1, C_MUTED, C_BG, b);
    l_text(8, 48, 0, 1, C_TEXT, C_BG, L.cx_step == 1 ? "Cable on PORT 1 (CH0), far end" : "Now put a SHORT on the far end");
    l_text(8, 70, 0, 4, C_ACCENT, C_BG, L.cx_step == 1 ? "OPEN" : "SHORTED");
    l_text(8, 104, 0, 1, C_MUTED, C_BG, L.cx_step == 1 ? "Nothing on the far end." : "A shorting plug, or the centre");
    if (L.cx_step == 2) l_text(8, 118, 0, 1, C_MUTED, C_BG, "pin tied to the shield.");
    if (L.cx_err) {
      const char *m1 = L.cx_err == L_CX_NOCAL ? "No reading: calibrate HF ALL" : L.cx_err == L_CX_LOADED ? "Far end loaded: take the" :
                       L.cx_err == L_CX_LONG ? "Too long to measure." : L.cx_err == L_CX_SHORTED ? "The far end reads as a short." : "The far end doesn't read as";
      const char *m2 = L.cx_err == L_CX_NOCAL ? "(and VHF/UHF for short cables)." : L.cx_err == L_CX_LOADED ? "antenna or load off." :
                       L.cx_err == L_CX_LONG ? "" : L.cx_err == L_CX_SHORTED ? "Open it (or a fault?) and MEASURE." : "a short. Check it and MEASURE.";
      l_text(8, 150, 0, 1, C_WARN, C_BG, m1);
      l_text(8, 164, 0, 1, C_WARN, C_BG, m2);
    }
    l_keys("BACK", NULL, NULL, "MEASURE");
    return;
  }
  // Results
  l_text(8, 28, 0, 1, C_MUTED, C_BG, "IMPEDANCE (Z0)");
  if (L.cx_z0 > 0) {
    plot_printf(b, sizeof b, L.cx_z0 < 100 ? "%.1f" : "%.0f", ARG_F(L.cx_z0));
    int w = l_text(8, 44, 0, 5, C_TEXT, C_BG, b);
    l_text(14 + w, 74, 0, 2, C_TEXT, C_BG, "ohm");
  } else {
    l_text(8, 52, 0, 2, C_WARN, C_BG, "Couldn't tell");
    l_text(8, 78, 0, 1, C_MUTED, C_BG, "Try a longer cable, or check both ends.");
  }
  int y = 110;
  l_hline(y - 6, C_LINE);
  float len = l_cx_len_m();
  if (len > 0 && L.cx.delay > 0) {
    float vf = 2.0f * len / (299792458.0f * L.cx.delay);
    plot_printf(b, sizeof b, "%.2f", ARG_F(vf));
    l_row(y, "VELOCITY FACTOR", b, vf < 0.3f || vf > 1.0f ? C_WARN : C_ACCENT); y += 16;
    plot_printf(b, sizeof b, "%d.%d %s", L.cx_len10 / 10, L.cx_len10 % 10, u);
    l_row(y, "LENGTH (YOURS)", b, C_TEXT); y += 16;
    if (vf < 0.3f || vf > 1.0f) { l_text(8, y + 4, 0, 1, C_WARN, C_BG, "That VF is unlikely: check the length."); y += 18; }
  } else { l_row(y, "VELOCITY FACTOR", "enter a length", C_MUTED); y += 16; }
  plot_printf(b, sizeof b, "%.1f ns", ARG_F(L.cx.delay * 0.5e9f));
  l_row(y, "DELAY (ONE WAY)", b, C_TEXT); y += 24;
  l_text(8, y, 0, 1, C_MUTED, C_BG, "Z0 from open and short: needs no VF.");
  l_text(8, y + 14, 0, 1, C_MUTED, C_BG, "Most coax is 50 or 75 ohm.");
  l_keys("AGAIN", feet ? "M" : "FT", NULL, "MENU");
}

static void l_cal_step_screen(void) {
  char b[40];
  l_title("CALIBRATE", l_cal_ranges[L.cal_range].name);
  l_fill(0, L_BAR_H, L_W, L_KEYS_Y - L_BAR_H, C_BG);
  plot_printf(b, sizeof b, "Step %d of 3", L.cal_step + 1);
  l_text(8, 26, 0, 1, C_MUTED, C_BG, b);
  l_text(8, 46, 0, 1, C_TEXT, C_BG, "Attach the");
  l_text(8, 66, 0, 4, C_ACCENT, C_BG, l_cal_part[L.cal_step]);
  l_lines(8, 112, 1, C_MUTED, 12, "On PORT 1 (CH0), finger-tight,\nthen MEASURE.");
  for (int i = 0; i < 3; i++) {
    int y = 148 + i * 26;
    pixel_t c = i < L.cal_step ? C_GOOD : i == L.cal_step ? C_ACCENT : C_MUTED;
    l_text(16, y, 0, 2, c, C_BG, l_cal_part[i]);
    l_text(L_W - 16, y + 4, 2, 1, c, C_BG, i < L.cal_step ? "done" : i == L.cal_step ? "now" : "");
  }
  if (L.cal_warn) {
    static const char *const looks[5] = {"", "an OPEN", "a SHORT", "a LOAD", "a LOAD"};
    if (L.cal_warn == 4) {
      l_lines(8, 232, 1, C_WARN, 12, "The OPEN step read a LOAD:\nredo OPEN.");
    } else {
      plot_printf(b, sizeof b, "That reads like %s.", looks[L.cal_warn]);
      l_text(8, 232, 0, 1, C_WARN, C_BG, b);
      l_text(8, 244, 0, 1, C_WARN, C_BG, "Check the part.");
    }
    l_keys("BACK", L.cal_warn == 4 ? NULL : "IGNORE", NULL, L.cal_warn == 4 ? "REDO" : "MEASURE");
  } else l_keys("BACK", NULL, NULL, "MEASURE");
}

static void l_cal_done_screen(void) {
  l_title("CALIBRATE", NULL);
  l_fill(0, L_BAR_H, L_W, L_KEYS_Y - L_BAR_H, C_BG);
  if (L.cal_bad) {
    l_text(8, 30, 0, 3, C_WARN, C_BG, "Not saved");
    l_lines(8, 70, 1, C_TEXT, 12, "Flash didn't keep the calibration.\nTry again; if it fails again,\nplease open an issue on GitHub.");
  } else {
    l_text(8, 30, 0, 3, C_GOOD, C_BG, "Calibrated");
    l_text(8, 70, 0, 2, C_TEXT, C_BG, l_cal_ranges[L.cal_range].name);
    l_lines(8, 96, 1, C_MUTED, 12, "Every band in this range now\nuses it.");
  }
  l_keys("REDO", NULL, NULL, "CHECK");
}

static void l_about_screen(void) {
  l_title("ABOUT", NULL);
  l_fill(0, L_BAR_H, L_W, L_KEYS_Y - L_BAR_H, C_BG);
  l_text(8, 28, 0, 3, C_ACCENT, C_BG, "DipStick");
  l_text(8, 62, 0, 2, C_ACCENT, C_BG, "Lite");
  l_text(8, 88, 0, 1, C_TEXT, C_BG, "by Dude Tested   " DT_LITE_VERSION);
  l_lines(8, 110, 1, C_MUTED, 12, "Free and open source (GPL).\nBuilt on NanoVNA-D by DiSlord,\nfrom the original NanoVNA by edy555.");
  l_lines(8, 156, 1, C_MUTED, 12, "github.com/HamRadioDude/\nNanoVNA-DipStick");
  if (L.about_taps >= 5) {
    l_fill(12, 196, L_W - 24, 40, C_ACCENT);
    l_text(L_W / 2, 206, 1, 2, C_BG, C_ACCENT, "DUDE APPROVED");
  }
  l_keys("BACK", NULL, NULL, NULL);
}

static void l_render(void) {
  l_live = !L.dirty;                     // only a sweep or a value change: no clear, no flash
  L.dirty = L.live = false;
  switch (L.view) {
    case LV_MENU:      l_list("DIPSTICK LITE", LM_COUNT, l_menu_label, l_menu_value); l_keys("UP", "DOWN", NULL, "OPEN"); break;
    case LV_BANDS:     l_list("BANDS", DT_BAND_COUNT, l_band_label, l_band_value); l_keys("UP", "DOWN", "BACK", "OPEN"); break;
    case LV_CAL_SETUP: l_list("CALIBRATE", L_CAL_PRESETS, l_cal_label, l_cal_value); l_keys("UP", "DOWN", "BACK", "START"); break;
    case LV_CHECK:     l_check_screen(); break;
    case LV_TUNE:      l_tune_screen(); break;
    case LV_CHART:     if (L.smith) l_smith_screen(); else l_chart_screen(); break;
    case LV_CABLE:     l_cable_screen(); break;
    case LV_COAX:      l_coax_screen(); break;
    case LV_CAL_STEP:  l_cal_step_screen(); break;
    case LV_CAL_DONE:  l_cal_done_screen(); break;
    case LV_ABOUT:     l_about_screen(); break;
  }
}

//------------------------------------------------------------------------------
// Input: jog (up/down/push, long push = back), soft keys and taps
//------------------------------------------------------------------------------
static int l_list_len(void) {
  return L.view == LV_MENU ? LM_COUNT : L.view == LV_BANDS ? DT_BAND_COUNT : L.view == LV_CAL_SETUP ? L_CAL_PRESETS : 0;
}

static void l_open_check(void) {
  if (dt_band < 0) { l_go(LV_BANDS, 5); return; }
  l_open_band(dt_band);
  l_go(LV_CHECK, 0);
}

static void l_back(void) {
  switch (L.view) {
    case LV_TUNE: l_tune_leave(); l_go(LV_MENU, LM_TUNE); break;
    case LV_CAL_STEP: if (dt_band >= 0) dt_select_band(dt_band); l_go(LV_CAL_SETUP, L.cal_range); break;
    case LV_COAX:
      if (L.cx_step == 1 || L.cx_step == 2) { L.cx_step--; L.cx_err = 0; L.dirty = true; break; }
      l_go(LV_MENU, LM_COAX); break;
    case LV_BANDS: case LV_CHECK: case LV_CHART: case LV_CABLE: case LV_CAL_SETUP: case LV_CAL_DONE: case LV_ABOUT:
      l_go(LV_MENU, L.view == LV_CHECK ? LM_CHECK : L.view == LV_CHART ? (L.smith ? LM_SMITH : LM_CHART) : L.view == LV_CABLE ? LM_CABLE :
                    L.view == LV_ABOUT ? LM_ABOUT : L.view == LV_BANDS ? LM_CHECK : LM_CAL);
      break;
    default: break;
  }
}

static void l_select(void) {
  switch (L.view) {
    case LV_MENU:
      switch (L.sel) {
        case LM_CHECK: l_open_check(); break;
        case LM_TUNE:  l_tune_open(); break;
        case LM_CHART: case LM_SMITH:
          L.smith = L.sel == LM_SMITH;
          if (dt_band < 0) { l_go(LV_BANDS, 5); break; }
          l_open_band(dt_band); l_go(LV_CHART, 0); break;
        case LM_CABLE: L.cab_done = 0; l_go(LV_CABLE, 0); break;
        case LM_COAX:  L.cx_step = 0; L.cx_err = 0; if (!L.cx_lstep) L.cx_lstep = 1; l_go(LV_COAX, 0); break;
        case LM_CAL:   l_go(LV_CAL_SETUP, 0); break;
        case LM_GEN:   config._band_mode = (config._band_mode + 1) % 3; si5351_set_band_mode(config._band_mode); config_save(); L.dirty = true; break;
        case LM_ROT:   L_CFG_FLAGS ^= L_FLAG_ROT_ALT; config_save(); l_rotate(); L.dirty = true; break;
        case LM_JOG:   L_CFG_FLAGS ^= L_FLAG_JOG_REV; config_save(); L.dirty = true; break;
        case LM_ITU: {
          int r = dt_itu >= DT_ITU_R3 ? DT_ITU_R1 : dt_itu + 1;
          l_itu_store(r);
          dt_itu_apply(r);
          if (dt_band >= 0) dt_select_band(dt_band);
          config_save();
          L.dirty = true;
          break;
        }
        case LM_LINK:  apply_VNA_mode(VNA_MODE_CONNECTION, VNA_MODE_TOGGLE); config_save(); L.dirty = true; break;   // also moves the shell over
        case LM_TOUCH:
          // Started by a tap, the finger is still on the row: let it lift first, or the
          // stock routine takes that same tap as its first point and shows only the
          // second (issue #19). It runs in landscape and turns back (dtl_ui_landscape).
          l_touch_wait_up();
          ui_touch_cal_exec();
          config_save();                             // (it was lost at power-off unless another setting was changed)
          L.dirty = true; break;
        case LM_DFU:                                 // first press asks, second goes dark for a flash
          if (!L.dfu_armed) { L.dfu_armed = 1; L.dirty = true; break; }
#ifdef __DFU_SOFTWARE_MODE__
          ui_enter_dfu();
#endif
          break;
        case LM_ABOUT: l_go(LV_ABOUT, 0); break;
      }
      break;
    case LV_BANDS: l_open_band(L.sel); l_go(LV_CHECK, 0); break;
    case LV_CAL_SETUP: l_cal_begin(L.sel); break;
    case LV_CAL_STEP:
      if (L.cal_warn == 4) { L.cal_step = 0; L.cal_warn = 0; L.dirty = true; }
      else l_cal_measure();
      break;
    case LV_CAL_DONE: l_open_check(); break;
    case LV_CHECK: dt_mode_cycle(1); L.dirty = true; break;   // jog push: next MODE (long push or MENU: back)
    case LV_CHART: case LV_ABOUT: l_back(); break;
    case LV_TUNE: L.tune_step = (L.tune_step + 1) % L_TUNE_STEPS; L.live = true; break;
    case LV_CABLE: l_cable_measure(); break;
    case LV_COAX:                                // jog push: the main key
      if (L.cx_step == 0) { L.cx_step = 1; L.dirty = true; }
      else if (L.cx_step == 1) l_cx_open();
      else if (L.cx_step == 2) l_cx_short();
      else l_back();
      break;
  }
}

static void l_move(int dir) {
  int n = l_list_len();
  if (n) { L.sel = (L.sel + n + dir) % n; L.dfu_armed = 0; L.dirty = true; return; }
  switch (L.view) {
    case LV_CHECK: l_band_step(dir); break;
    case LV_CHART: L.marker += dir * (sweep_points > 60 ? 2 : 1); L.live = true; break;
    case LV_TUNE: {
      freq_t st = l_tune_steps[L.tune_step], f = L.tune_f;
      if (dir > 0 && f + st <= FREQUENCY_MAX) f += st;
      if (dir < 0 && f >= FREQUENCY_MIN + st) f -= st;
      if (f != L.tune_f) { L.tune_f = f; l_tune_apply(); }
      break;
    }
    case LV_CABLE: L_CFG_COAX = (L_CFG_COAX + L_COAX_COUNT + dir) % L_COAX_COUNT; config_save(); L.dirty = true; break;
    case LV_COAX:
      if (L.cx_step == 0) {
        int v = L.cx_len10 + dir * l_cx_steps[L.cx_lstep];
        if (v < 0) v = 0;
        if (v > 9999) v = 9999;
        L.cx_len10 = v; L.live = true;
      }
      break;
    default: break;
  }
}

static void l_key(int k) {
  int n = l_list_len();
  if (n) {
    if (k == 0) l_move(-1);
    if (k == 1) l_move(1);
    if (k == 2 && L.view != LV_MENU) l_back();
    if (k == 3) l_select();
    return;
  }
  switch (L.view) {
    case LV_CHECK: case LV_CHART:
      if (k == 0) l_band_step(-1);
      if (k == 1) { if (L.view == LV_CHECK && !l_cal_ok()) l_go(LV_CAL_SETUP, 0); else l_go(LV_BANDS, dt_band >= 0 ? dt_band : 0); }
      if (k == 2) l_band_step(1);
      if (k == 3) l_back();
      break;
    case LV_TUNE:
      if (k == 0) { L.tune_step = (L.tune_step + 1) % L_TUNE_STEPS; L.live = true; }
      if (k == 1) l_move(-1);
      if (k == 2) l_move(1);
      if (k == 3) l_back();
      break;
    case LV_CABLE:
      if (k == 0) l_move(1);
      if (k == 1) { L_CFG_FLAGS ^= L_FLAG_METRES; config_save(); L.dirty = true; }
      if (k == 2) l_cable_measure();
      if (k == 3) l_back();
      break;
    case LV_COAX:
      if (L.cx_step == 0) {
        if (k == 0) { l_back(); break; }           // MENU (STEP: tap the STEP row)
        if (k == 1) l_move(-1);
        if (k == 2) l_move(1);
        if (k == 3) l_select();
      } else if (L.cx_step < 3) {
        if (k == 0) l_back();
        if (k == 3) l_select();
      } else {
        if (k == 0) { L.cx_step = 0; L.dirty = true; }
        if (k == 1) {                            // units: keep the length the same
          float m = l_cx_len_m();
          L_CFG_FLAGS ^= L_FLAG_METRES; config_save();
          float v = (L_CFG_FLAGS & L_FLAG_METRES) ? m : m * 3.28084f;
          L.cx_len10 = (int16_t)(v * 10.0f + 0.5f);
          L.dirty = true;
        }
        if (k == 3) l_go(LV_MENU, LM_COAX);
      }
      break;
    case LV_CAL_STEP:
      if (k == 0) l_back();
      if (k == 1 && L.cal_warn && L.cal_warn != 4) l_cal_advance();
      if (k == 3) l_select();
      break;
    case LV_CAL_DONE:
      if (k == 0) l_cal_begin(L.cal_range);
      if (k == 3) l_open_check();
      break;
    case LV_ABOUT: if (k == 0) l_back(); break;
  }
}

static void l_touch(int x, int y) {
  if (y >= L_KEYS_Y) { l_key(x * 4 / L_W); return; }
  int n = l_list_len();
  if (n && y >= L_BAR_H) {
    int i = L.top + (y - L_BAR_H) / L_ROW_H;
    if (i < n) { if (L.sel != i) L.dfu_armed = 0; L.sel = i; l_select(); }
    return;
  }
  if (L.view == LV_ABOUT) { if (L.about_taps < 5 && ++L.about_taps == 5) L.dirty = true; return; }
  if (L.view == LV_CHECK) {
    // TARGET at y=116, MODE just under it (same layout as l_check_screen)
    if (y >= 116 && y < 130) { dt_mode_apply(); L.dirty = true; return; }
    if (y >= 130 && y < 146) { dt_mode_cycle(1); L.dirty = true; return; }
  }
  if (L.view == LV_COAX && L.cx_step == 0 && y >= 108 && y < 136) {   // tap STEP: 0.1, 1, 10
    L.cx_lstep = (L.cx_lstep + 1) % 3; L.live = true; return;
  }
  if (L.view == LV_CHART && L.smith) {             // tap the Smith chart: the nearest point
    if (L.have && x >= L_SM_X && x < L_SM_X + L_SM_BOX && y >= L_SM_Y && y < L_SM_Y + L_SM_BOX) {
      L.marker = l_smith_nearest(x - L_SM_X, y - L_SM_Y);
      L.live = true;
    }
  } else if (L.view == LV_CHART && y > L_BAR_H) {   // tap the chart: move the marker there
    if (x >= L_CHART_X && x < L_CHART_X + L_CHART_W) { L.marker = (x - L_CHART_X) * (sweep_points - 1) / (L_CHART_W - 1); L.live = true; }
  }
}

static void dt_ui_input(void) {
  if (operation_requested & OP_LEVER) {
    uint16_t status = btn_check();
    if (status & EVT_BUTTON_SINGLE_CLICK) {
      if (btn_wait_release() == EVT_BUTTON_DOWN_LONG) l_back();
      else l_select();
    }
    // As on the H4: with the ports on top, the wheel's UP is down the screen;
    // the other orientation swaps it back, and Jog: reversed swaps both
    int d = (status & EVT_UP) ? 1 : (status & EVT_DOWN) ? -1 : 0;
    if (L_CFG_FLAGS & L_FLAG_ROT_ALT) d = -d;
    if (L_CFG_FLAGS & L_FLAG_JOG_REV) d = -d;
    if (d) l_move(d);
  }
  if (operation_requested & OP_TOUCH) {
    if (touch_check() == EVT_TOUCH_PRESSED) {
      int lx, ly;
      touch_position(&lx, &ly);                  // landscape panel coordinates
      if (L_CFG_FLAGS & L_FLAG_ROT_ALT) l_touch(ly, LCD_WIDTH - 1 - lx);
      else                              l_touch(LCD_HEIGHT - 1 - ly, lx);
      l_touch_wait_up();   // (not "until RELEASED": a routine run by the tap may have seen the release already)
    }
  }
  if ((L.dirty || L.live) && L.active) l_render();
}

//------------------------------------------------------------------------------
// Sweep results, start
//------------------------------------------------------------------------------
bool dt_ui_draw(uint16_t redraw) {
  if (!L.active) return false;
  if (redraw & REDRAW_PLOT) {
    if (L.view == LV_TUNE) {
      dt_tune_read(&L.tune_swr, &L.tune_r, &L.tune_x);
      if (L.tune_swr < 50.0f && (!L.tune_best || L.tune_swr < L.tune_best)) L.tune_best = L.tune_swr;
      L.live = true;
    } else if (L.view == LV_CHECK || L.view == LV_CHART) {
      dt_analyze(&L.res);
      L.have = true;
      L.live = true;
    }
  }
  if (L.dirty || L.live) l_render();
  return true;
}

void dt_ui_enter(void) {
  L.active = true;
  l_rotate();
  l_go(LV_MENU, LM_CHECK);
}

void dt_ui_start(void) {
  dt_itu_apply(l_itu_load());
  dt_ui_enter();
  int b = (int)(L_CFG_BAND & 0x1F) - 1;
  if (b >= 0 && b < DT_BAND_COUNT && dt_band_cal_slot(b) >= 0) { l_open_band(b); l_go(LV_CHECK, 0); }
}
