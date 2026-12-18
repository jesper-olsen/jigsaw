// jig_rng.h - splitmix64. Tiny, fully deterministic, good enough for shape
// jitter and shuffling. Internal to the jigsaw modules.

#ifndef JIG_RNG_H
#define JIG_RNG_H

#include <stdint.h>

typedef struct {
    uint64_t state;
} JigRng;

static inline uint64_t jig_rng_next(JigRng *r)
{
    uint64_t z = (r->state += 0x9e3779b97f4a7c15u);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9u;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebu;
    return z ^ (z >> 31);
}

// Uniform in [lo, hi).
static inline double jig_rng_uniform(JigRng *r, double lo, double hi)
{
    const double u = (double)(jig_rng_next(r) >> 11) * 0x1.0p-53; // [0, 1)
    return lo + (hi - lo) * u;
}

#endif
