/*
 * PC test for data_storage.c (calibration slots and config in flash).
 * The real data_storage.c is compiled against a fake flash mapped at the
 * STM32's own flash address, so the slot addresses are the firmware's.
 *   gcc -O1 -w -Istub -I../.. -I../../vna_modules -o storage_test storage_test.c -lm
 * Build with -DNANOVNA_F303 to test the H4 layout.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include "ch.h"
#include "nanovna.h"

RTC_TypeDef fake_rtc;
config_t config;
properties_t current_props;

static uint8_t *flash;
static int erases, writes;
void flash_erase_pages(uint32_t page_address, uint32_t size) {
  uint32_t end = page_address + size;
  for (; page_address < end; page_address += FLASH_PAGESIZE) { memset((void *)(uintptr_t)page_address, 0xff, FLASH_PAGESIZE); erases++; }
}
void flash_program_half_word_buffer(uint16_t *dst, uint16_t *data, uint16_t size) {
  flash_erase_pages((uint32_t)(uintptr_t)dst, size);
  memcpy(dst, data, size);
  writes++;
}

#include "../../data_storage.c"
// The part of a slot that is saved (the checksum word follows it)
#ifdef PROP_SAVE_LEN
#define SAVE_PROP_LEN_TEST PROP_SAVE_LEN
#else
#define SAVE_PROP_LEN_TEST offsetof(properties_t, checksum)
#endif

static int fails;
static void expect(const char *what, int ok) { printf("  %s %s\n", ok ? "ok  " : "FAIL", what); if (!ok) fails++; }

static void fill_props(int seed) {
  memset(&current_props, 0, sizeof current_props);
  current_props._frequency0 = 1000000 + seed;
  current_props._frequency1 = 30000000 + seed;
  current_props._sweep_points = SWEEP_POINTS_MAX;
  for (int t = 0; t < CAL_TYPE_COUNT; t++)
    for (int i = 0; i < SWEEP_POINTS_MAX; i++) {
      current_props._cal_data[t][i][0] = seed + t + i * 0.001f;
      current_props._cal_data[t][i][1] = -seed - t - i * 0.002f;
    }
}

int main(void) {
  flash = mmap((void *)FLASH_START_ADDRESS, FLASH_TOTAL_SIZE, PROT_READ | PROT_WRITE,
               MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
  if (flash != (void *)FLASH_START_ADDRESS) { printf("can't map the fake flash at 0x%08x\n", FLASH_START_ADDRESS); return 2; }
  memset(flash, 0xff, FLASH_TOTAL_SIZE);
  printf("Layout: %d slots of %d bytes at 0x%08x, config at 0x%08x, properties_t %u bytes\n",
         SAVEAREA_MAX, SAVE_PROP_CONFIG_SIZE, SAVE_PROP_CONFIG_ADDR, SAVE_CONFIG_ADDR, (unsigned)sizeof(properties_t));

  printf("1. Layout\n");
  expect("calibration area ends at the config page", SAVE_PROP_CONFIG_ADDR + SAVEAREA_MAX * SAVE_PROP_CONFIG_SIZE + DT_RESULTS_SIZE == SAVE_CONFIG_ADDR);
  expect("config page is the last page of flash", SAVE_CONFIG_ADDR + SAVE_CONFIG_SIZE == FLASH_START_ADDRESS + FLASH_TOTAL_SIZE);
  expect("slots are page aligned", SAVE_PROP_CONFIG_ADDR % FLASH_PAGESIZE == 0 && SAVE_PROP_CONFIG_SIZE % FLASH_PAGESIZE == 0);

#ifdef PROPERTIES_MAGIC_OLD
  printf("1b. Upgrade: a calibration saved by an older build is refused\n");
  // An old build's slot where a new slot now starts: that build's magic and a
  // checksum that build would accept (over the whole struct, at its end), so
  // only the magic tells it apart
  static const uint32_t old_magic[] = PROPERTIES_MAGIC_OLD;
  for (unsigned k = 0; k < sizeof old_magic / sizeof old_magic[0]; k++) {
    fill_props(7);
    current_props.magic = old_magic[k];
    current_props.checksum = checksum(&current_props, sizeof current_props - sizeof current_props.checksum);
    memcpy((void *)(uintptr_t)SAVE_PROP_CONFIG_ADDR, &current_props, sizeof current_props);
    // and one that would pass this build's checksum test too
    uint8_t *s1 = (uint8_t *)(uintptr_t)(SAVE_PROP_CONFIG_ADDR + SAVE_PROP_CONFIG_SIZE);
    memset(s1, 0xff, SAVE_PROP_CONFIG_SIZE);
    memcpy(s1, &current_props, SAVE_PROP_LEN_TEST);
    *(uint32_t *)(s1 + SAVE_PROP_LEN_TEST) = checksum(s1, SAVE_PROP_LEN_TEST);
    checksum_ok = 0;
    char m[80];
    snprintf(m, sizeof m, "magic %08x: reads as empty and doesn't load", old_magic[k]);
    expect(m, get_properties(0) == NULL && caldata_recall(0) != 0 && get_properties(1) == NULL);
  }
  memset(flash, 0xff, FLASH_TOTAL_SIZE);
#endif

  printf("2. Empty flash\n");
  int empty = 1;
  for (int id = 0; id < SAVEAREA_MAX; id++) if (get_properties(id)) empty = 0;
  expect("no slot reads as valid", empty);
  expect("loading an empty slot fails", caldata_recall(0) != 0);
  expect("config_recall fails on empty flash", config_recall() != 0);

  printf("3. Save, verify and load every slot\n");
  for (int id = 0; id < SAVEAREA_MAX; id++) {
    fill_props(id * 10);
    char m[64];
    snprintf(m, sizeof m, "slot %d saved", id); expect(m, caldata_save(id) == 0);
    snprintf(m, sizeof m, "slot %d reads back the same", id); expect(m, caldata_verify(id));
  }
  for (int id = 0; id < SAVEAREA_MAX; id++) {
    memset(&current_props, 0, sizeof current_props);
    char m[64];
    snprintf(m, sizeof m, "slot %d loads", id);
    expect(m, caldata_recall(id) == 0 && current_props._frequency0 == (freq_t)(1000000 + id * 10) &&
              current_props._cal_data[CAL_LOAD][5][0] == (float)(id * 10 + CAL_LOAD) + 5 * 0.001f);
  }
  expect("a slot past the end is refused", caldata_save(SAVEAREA_MAX) != 0 && get_properties(SAVEAREA_MAX) == NULL);
  expect("a slot fits its flash area", SAVE_PROP_LEN_TEST + sizeof(uint32_t) <= SAVE_PROP_CONFIG_SIZE);
#ifdef __DT_LITE__
  printf("3b. Lite saves the S11 terms only\n");
  fill_props(3);
  current_props._cal_status = CALSTAT_APPLY | CALSTAT_ES | CALSTAT_ER | CALSTAT_ET | CALSTAT_THRU;
  float thru0 = current_props._cal_data[CAL_THRU][0][0];
  caldata_save(2);
  expect("saving leaves the S21 terms in RAM as they were", current_props._cal_data[CAL_THRU][0][0] == thru0);
  expect("read-back check passes", caldata_verify(2));
  uint8_t *s2 = (uint8_t *)(uintptr_t)(SAVE_PROP_CONFIG_ADDR + 2 * SAVE_PROP_CONFIG_SIZE);
  int blank = 1;
  for (unsigned i = SAVE_PROP_LEN_TEST + 4; i < SAVE_PROP_CONFIG_SIZE; i++) blank &= s2[i] == 0xff;
  expect("nothing written after the S11 terms and checksum", blank);
  current_props._cal_data[CAL_LOAD][9][1] += 1.0f;
  expect("read-back check catches a changed S11 term", !caldata_verify(2));
  memset(&current_props, 0x5a, sizeof current_props);
  int ok = caldata_recall(2) == 0, s21 = 1, s11 = 1;
  for (int i = 0; i < SWEEP_POINTS_MAX; i++) {
    s21 &= current_props._cal_data[CAL_THRU][i][0] == 1.0f && current_props._cal_data[CAL_THRU][i][1] == 0.0f &&
           current_props._cal_data[CAL_ISOLN][i][0] == 0.0f && current_props._cal_data[CAL_ISOLN][i][1] == 0.0f;
    s11 &= current_props._cal_data[CAL_SHORT][i][0] == (float)(3 + CAL_SHORT) + i * 0.001f;
  }
  expect("loading restores the S11 terms", ok && s11);
  expect("and sets Et = 1, Ex = 0 (as after Lite's calibration)", s21);
  expect("and clears the S21 calibration flags", (current_props._cal_status & (CALSTAT_THRU | CALSTAT_ET)) == 0 &&
                                                (current_props._cal_status & CALSTAT_APPLY));
#endif

  printf("4. Corruption\n");
  uint8_t *p = (uint8_t *)(uintptr_t)(SAVE_PROP_CONFIG_ADDR + 1 * SAVE_PROP_CONFIG_SIZE);
  p[100] ^= 0x40;
  checksum_ok = 0;
  expect("a flipped bit makes the slot invalid", get_properties(1) == NULL);
  expect("the other slots stay valid", get_properties(0) != NULL && (SAVEAREA_MAX < 3 || get_properties(2) != NULL));
  uint32_t *magic = (uint32_t *)(uintptr_t)(SAVE_PROP_CONFIG_ADDR);
  *magic ^= 1;
  checksum_ok = 0;
  expect("a wrong magic makes the slot invalid", get_properties(0) == NULL);

  printf("5. Config\n");
  memset(&config, 0, sizeof config);
  config._xtal_freq = 26000000;
  config_save();
  memset(&config, 0, sizeof config);
  expect("config saves and loads", config_recall() == 0 && config._xtal_freq == 26000000);
  expect("saving config leaves the slots alone", get_properties(SAVEAREA_MAX - 1) != NULL);

  printf("6. Erase all\n");
  clear_all_config_prop_data();
  empty = 1;
  for (int id = 0; id < SAVEAREA_MAX; id++) if (get_properties(id)) empty = 0;
  expect("every slot is gone", empty);
  expect("the config page is erased too (clear_all_config_prop_data)", config_recall() != 0);

  printf("\n%s: %d failure(s)\n", fails ? "FAILED" : "ALL PASSED", fails);
  return fails != 0;
}
