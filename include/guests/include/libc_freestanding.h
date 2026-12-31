/* ── Freestanding libc stubs ──────────────────────────────────────── */

#define memset __builtin_memset
#define memcpy __builtin_memcpy
#define memmove __builtin_memmove
// #define memcmp __builtin_memcmp

/* math.h constants without pulling the libc <math.h> (freestanding). Guests
 * formerly got these transitively from deps/printf; provide them here so a
 * lib-linked guest that doesn't unity-include printf.c still compiles. */
#ifndef INFINITY
#define INFINITY (__builtin_inff())
#endif
#ifndef NAN
#define NAN (__builtin_nanf(""))
#endif

/* static inline so the header carries no external definitions: it can be
 * unity-included by one guest TU (vy_os) OR compiled into several separate
 * objects of the SDK static lib without multiple-definition clashes. Unused
 * ones are DCE-dropped per TU. */
static inline int memcmp(const void* a, const void* b, unsigned long n){
  const unsigned char* p = (const unsigned char*)a;
  const unsigned char* q = (const unsigned char*)b;
  for(unsigned long i = 0; i < n; i++){
    if(p[i] != q[i]) return p[i] < q[i] ? -1 : 1;
  }
  return 0;
}

static inline char* strcpy(char* dest, const char* src) {
  char* ptr = dest;
  while ((*dest++ = *src++));
  return ptr;
}

static inline char* strchr(const char* s, int c) {
  while (*s != (char)c) if (!*s++) return 0; // Reached end without finding it
  return (char*)s;
}

static inline int strcmp(const char* s1, const char* s2) {
  while (*s1 && (*s1 == *s2)) s1++, s2++;
  return *(unsigned char*)s1 - *(unsigned char*)s2;
}

static inline unsigned long strlen(const char* s){
  unsigned long n = 0;
  while(s[n]) n++;
  return n;
}

static inline int isfinite(double x) {
  return (x - x) == 0;
}

/* Math used by the bouncing-balls section (Newton-Raphson is plenty for
 * game-loop precision; static so the guest doesn't pull in libm). */
float sqrtf(float x);
static inline float fminf(float a, float b){ return a < b ? a : b; }
