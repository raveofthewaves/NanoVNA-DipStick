/*
 * Screenshot fingerprints for the simulators.
 *
 * Every screenshot's pixels are hashed (FNV-1a, 64 bit). With --check FILE the
 * run fails if any screenshot differs from the fingerprint stored in FILE: a
 * refactor that should not change the screen proves it. --update FILE rewrites
 * FILE after a change that is meant to change the screen (look at the
 * screenshots first). Without either option nothing is compared.
 */
#pragma once
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#define GOLDEN_MAX 128
static struct { char name[48]; uint64_t hash; } golden_got[GOLDEN_MAX];
static int golden_n;

static uint64_t golden_hash(const void *p, size_t n) {
  const uint8_t *b = p;
  uint64_t h = 0xcbf29ce484222325ULL;
  while (n--) { h ^= *b++; h *= 0x100000001b3ULL; }
  return h;
}

// Call from shot(): name as the screenshot file has it (01_menu)
static void golden_add(const char *name, const void *pixels, size_t n) {
  if (golden_n >= GOLDEN_MAX) return;
  snprintf(golden_got[golden_n].name, sizeof golden_got[0].name, "%s", name);
  golden_got[golden_n++].hash = golden_hash(pixels, n);
}

// Call at the end of main(): returns the number of differences (0 if not checking)
static int golden_finish(int argc, char **argv) {
  const char *file = NULL;
  int update = 0;
  for (int i = 1; i + 1 < argc; i++) {
    if (!strcmp(argv[i], "--check")) file = argv[i + 1];
    if (!strcmp(argv[i], "--update")) { file = argv[i + 1]; update = 1; }
  }
  if (!file) return 0;
  if (update) {
    FILE *f = fopen(file, "w");
    if (!f) { printf("golden: can't write %s\n", file); return 1; }
    for (int i = 0; i < golden_n; i++) fprintf(f, "%s %016llx\n", golden_got[i].name, (unsigned long long)golden_got[i].hash);
    fclose(f);
    printf("golden: wrote %d fingerprints to %s\n", golden_n, file);
    return 0;
  }
  FILE *f = fopen(file, "r");
  if (!f) { printf("golden: can't read %s\n", file); return 1; }
  int bad = 0, seen = 0;
  char name[64]; unsigned long long h;
  while (fscanf(f, "%63s %llx", name, &h) == 2) {
    seen++;
    int found = 0;
    for (int i = 0; i < golden_n; i++) {
      if (strcmp(golden_got[i].name, name)) continue;
      found = 1;
      if (golden_got[i].hash != h) { printf("  FAIL screen changed: %s\n", name); bad++; }
    }
    if (!found) { printf("  FAIL screen missing: %s\n", name); bad++; }
  }
  fclose(f);
  if (seen != golden_n) { printf("  FAIL %d screenshots, %d fingerprints\n", golden_n, seen); bad++; }
  printf("golden: %d screenshots compared, %d different\n", golden_n, bad);
  return bad;
}
