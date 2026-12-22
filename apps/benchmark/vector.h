/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The AltiVec tests' two halves (vector.c, vector-altivec.c). All of it fits in a G4's first-level cache of 32 KB. */
#ifndef G4_BENCH_VECTOR_H
#define G4_BENCH_VECTOR_H
#include <stdint.h>

enum { PIXELS = 1024, FLOATS = 2048, WIDE = 64, MOVES = 16, SOUNDS = 1024, TAPS = 16, POINTS = 512, LETTERS = 8192 };

void blend_altivec(uint32_t *o, const uint32_t *s, const uint32_t *d);
void saxpy_altivec(float *o, const float *x, const float *y, float a);
uint32_t sad_altivec(const unsigned char *cur, const unsigned char *ref);
void fir_altivec(int32_t *o, const int16_t *s, const int16_t *k);
void transform_altivec(float *o, const float *p, const float *m);
uint32_t search_altivec(const unsigned char *s, unsigned char c);
#endif
