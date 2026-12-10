/*
 * Copyright (c) 2019-2020, Dmitry (DiSlord) dislordlive@gmail.com
 * Based on TAKAHASHI Tomohiro (TTRFTECH) edy555@gmail.com
 * All rights reserved.
 *
 * This is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3, or (at your option)
 * any later version.
 *
 * The software is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with GNU Radio; see the file COPYING.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street,
 * Boston, MA 02110-1301, USA.
 */
#include "ch.h"
#include "hal.h"
#include "nanovna.h"
#include <string.h>
#include <stddef.h>

#ifdef __DT_LITE__
// DipStick Lite saves the header and the three S11 error terms (Ed, Es, Er):
// it never measures S21 through (THRU, ISOLN), so Et and Ex are always 1 and 0
// after its calibration, and loading a slot sets them so again. The checksum
// word follows the saved part in flash. The struct in RAM keeps all five terms.
#define PROP_SAVE_LEN  offsetof(properties_t, _cal_data[CAL_THRU])
_Static_assert(PROP_SAVE_LEN % sizeof(uint32_t) == 0, "the checksum after the saved part must be aligned");
_Static_assert(PROP_SAVE_LEN + sizeof(uint32_t) <= SAVE_PROP_CONFIG_SIZE, "calibration must fit its flash slot");
#define PROP_CHECKSUM(p) (*(const uint32_t *)((const uint8_t *)(p) + PROP_SAVE_LEN))
#else
_Static_assert(sizeof(properties_t) <= SAVE_PROP_CONFIG_SIZE, "calibration must fit its flash slot");
#endif

// Where the calibration area starts, as an absolute linker symbol: the linker
// script checks that its flash regions agree (the two are set separately)
#define DT_STR_(x) #x
#define DT_STR(x)  DT_STR_(x)
__asm__(".global __dt_save_area\n\t.equ __dt_save_area, " DT_STR(SAVE_PROP_CONFIG_ADDR));

uint16_t lastsaveid = 0;
#if SAVEAREA_MAX >= 8
#error "Increase checksum_ok type for save more cache slots"
#endif

// properties CRC check cache (max 8 slots)
static uint8_t checksum_ok = 0;

static uint32_t calibration_slot_area(int id) {
  return SAVE_PROP_CONFIG_ADDR + id * SAVE_PROP_CONFIG_SIZE;
}

static uint32_t checksum(const void *start, size_t len) {
  uint32_t *p = (uint32_t*)start;
  uint32_t value = 0;
  // align by sizeof(uint32_t)
  len = (len + sizeof(uint32_t)-1)/sizeof(uint32_t);
  while (len-- > 0)
    value = __ROR(value, 31) + *p++;
  return value;
}

int config_save(void) {
  // Apply magic word and calculate checksum
  config.magic = CONFIG_MAGIC;
  config.checksum = checksum(&config, sizeof config - sizeof config.checksum);

  // write to flash
  flash_program_half_word_buffer((uint16_t*)SAVE_CONFIG_ADDR, (uint16_t*)&config, sizeof(config_t));
  return 0;
}

int config_recall(void) {
  const config_t *src = (const config_t*)SAVE_CONFIG_ADDR;

  if (src->magic != CONFIG_MAGIC || checksum(src, sizeof *src - sizeof src->checksum) != src->checksum)
    return -1;
  // duplicated saved data onto sram to be able to modify marker/trace
  memcpy(&config, src, sizeof(config_t));
  return 0;
}

#ifdef __DT_LITE__
int caldata_save(uint32_t id) {
  if (id >= SAVEAREA_MAX)
    return -1;
  current_props.magic = PROPERTIES_MAGIC;
  // The checksum goes in the word after the saved part (Et's first word in RAM)
  // for the one flash write, then that word is put back
  uint32_t *ck = (uint32_t *)((uint8_t *)&current_props + PROP_SAVE_LEN), keep = *ck;
  *ck = checksum(&current_props, PROP_SAVE_LEN);
  uint16_t *dst = (uint16_t*)calibration_slot_area(id);
  flash_program_half_word_buffer(dst, (uint16_t*)&current_props, PROP_SAVE_LEN + sizeof(uint32_t));
  *ck = keep;
  lastsaveid = id;
  return 0;
}

bool caldata_verify(uint32_t id) {
  if (id >= SAVEAREA_MAX)
    return false;
  const void *src = (const void *)calibration_slot_area(id);
  return memcmp(src, &current_props, PROP_SAVE_LEN) == 0 && PROP_CHECKSUM(src) == checksum(&current_props, PROP_SAVE_LEN);
}

const properties_t * get_properties(uint32_t id) {
  if (id >= SAVEAREA_MAX)
    return NULL;
  // The saved part only: header and S11 terms (Et and Ex aren't in flash)
  properties_t *src = (properties_t*)calibration_slot_area(id);
  if (checksum_ok&(1<<id))
    return src;
  if (src->magic != PROPERTIES_MAGIC || checksum(src, PROP_SAVE_LEN) != PROP_CHECKSUM(src))
    return NULL;
  checksum_ok|=1<<id;
  return src;
}

int caldata_recall(uint32_t id) {
  lastsaveid = NO_SAVE_SLOT;
  if (id == NO_SAVE_SLOT)
    return 0;
  const properties_t *src = get_properties(id);
  if (src == NULL)
    return 1;
  lastsaveid = id;
  memcpy(&current_props, src, PROP_SAVE_LEN);
  // S21 through terms as Lite's calibration leaves them: Et = 1, Ex = 0
  for (int i = 0; i < SWEEP_POINTS_MAX; i++) {
    current_props._cal_data[CAL_THRU][i][0] = 1.0f; current_props._cal_data[CAL_THRU][i][1] = 0.0f;
    current_props._cal_data[CAL_ISOLN][i][0] = 0.0f; current_props._cal_data[CAL_ISOLN][i][1] = 0.0f;
  }
  current_props._cal_status &= ~(CALSTAT_THRU | CALSTAT_ISOLN | CALSTAT_ET | CALSTAT_ENHANCED_RESPONSE);
  return 0;
}
#else
int caldata_save(uint32_t id) {
  if (id >= SAVEAREA_MAX)
    return -1;

  // Apply magic word and calculate checksum
  current_props.magic = PROPERTIES_MAGIC;
  current_props.checksum = checksum(&current_props, sizeof current_props - sizeof current_props.checksum);

  // write to flash
  uint16_t *dst = (uint16_t*)calibration_slot_area(id);
  flash_program_half_word_buffer(dst, (uint16_t*)&current_props, sizeof(properties_t));

  lastsaveid = id;
  return 0;
}

// DipStick: read a slot back after saving. False if flash does not hold what was
// written (on H4s whose chip reports 128 KB, the upper flash is not guaranteed)
bool caldata_verify(uint32_t id) {
  if (id >= SAVEAREA_MAX)
    return false;
  return memcmp((const void *)calibration_slot_area(id), &current_props, sizeof(properties_t)) == 0;
}

const properties_t * get_properties(uint32_t id) {
  if (id >= SAVEAREA_MAX)
    return NULL;
  // point to saved area on the flash memory
  properties_t *src = (properties_t*)calibration_slot_area(id);
  // Check crc cache mask (made it only 1 time)
  if (checksum_ok&(1<<id))
    return src;
  if (src->magic != PROPERTIES_MAGIC || checksum(src, sizeof *src - sizeof src->checksum) != src->checksum)
    return NULL;
  checksum_ok|=1<<id;
  return src;
}

int caldata_recall(uint32_t id) {
  lastsaveid = NO_SAVE_SLOT;
  if (id == NO_SAVE_SLOT)
    return 0;
  // point to saved area on the flash memory
  const properties_t *src = get_properties(id);
  if (src == NULL){
//  load_default_properties();
    return 1;
  }
  // active configuration points to save data on flash memory
  lastsaveid = id;
  // duplicated saved data onto sram to be able to modify marker/trace
  memcpy(&current_props, src, sizeof(properties_t));
  return 0;
}
#endif  // __DT_LITE__

void clear_all_config_prop_data(void) {
  lastsaveid = NO_SAVE_SLOT;
  checksum_ok = 0;
  // unlock and erase flash pages
  flash_erase_pages(SAVE_PROP_CONFIG_ADDR, SAVE_FULL_AREA_SIZE);
}

