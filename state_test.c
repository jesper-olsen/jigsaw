// state_test.c - tests for jigsaw_state: scripted cases, then a fuzz that checks
// invariants against brute-force oracles that do not share code with the module.
//
//   cc -std=c2x -O2 -Wall -Wextra -o state_test state_test.c jigsaw_state.c jigsaw.c -lm
//   ./state_test        (exit status 0 = all passed)

#include "jig_rng.h"
#include "jigsaw_state.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static int checks = 0, failures = 0;

#define CHECK(cond)                                                                    \
    do {                                                                               \
        checks++;                                                                      \
        if (!(cond)) {                                                                 \
            if (++failures <= 10)                                                      \
                fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
        }                                                                              \
    } while (0)

static double dist(Vec2 a, Vec2 b)
{
    return hypot(a.x - b.x, a.y - b.y);
}

// Move piece's whole group so that its offset becomes `target` (up to rounding).
static void place(JigState *s, uint32_t piece, Vec2 target)
{
    const Vec2 cur = jig_state_offset(s, piece);
    jig_state_move_group(s, piece, (Vec2){target.x - cur.x, target.y - cur.y});
}

static JigState *make(Puzzle **out, uint32_t rows, uint32_t cols, uint64_t seed)
{
    Puzzle *p = jig_create(rows, cols, 100.0 * cols, 100.0 * rows, seed, JIG_STYLE_DEFAULT);
    JigState *s = p ? jig_state_create(p) : nullptr;
    if (!s) {
        fprintf(stderr, "setup failed\n");
        exit(2);
    }
    *out = p;
    return s;
}

static void done(Puzzle *p, JigState *s)
{
    jig_state_destroy(s);
    jig_destroy(p);
}

// ---------------------------------------------------------------------------
// Scripted cases

static void test_basics(void)
{
    Puzzle *p;
    JigState *s = make(&p, 4, 5, 1);
    CHECK(s->n_pieces == 20 && s->n_groups == 20 && !jig_state_solved(s));
    for (uint32_t i = 0; i < 20; i++)
        CHECK(jig_state_find(s, i) == i && jig_state_offset(s, i).x == 0.0);

    CHECK(!jig_state_scatter(s, 1, (Rect){0, 0, 0, 100})); // empty area
    CHECK(!jig_state_scatter(s, 1, (Rect){0, 0, NAN, 100}));
    CHECK(jig_state_scatter(s, 1, (Rect){-50, -50, 1000, 800}));
    CHECK(s->n_groups == 20);
    for (uint32_t r = 0; r < 4; r++)
        for (uint32_t c = 0; c < 5; c++) {
            const Vec2 o = jig_state_offset(s, r * 5 + c);
            const double x = c * p->cell_w + o.x, y = r * p->cell_h + o.y; // cell origin now
            const double e = 1e-9; // x/y are recomputed from offsets, so allow rounding
            CHECK(x >= -50 - e && x + p->cell_w <= 950 + e && y >= -50 - e && y + p->cell_h <= 750 + e);
        }
    done(p, s);

    p = jig_create(1, 1, 50, 50, 0, JIG_STYLE_DEFAULT); // a single piece is already solved
    s = jig_state_create(p);
    CHECK(jig_state_solved(s));
    done(p, s);
}

static void test_scatter_deterministic(void)
{
    Puzzle *p;
    JigState *a = make(&p, 3, 3, 1);
    JigState *b = jig_state_create(p);
    jig_state_scatter(a, 77, (Rect){0, 0, 900, 900});
    jig_state_scatter(b, 77, (Rect){0, 0, 900, 900});
    bool same = true;
    for (uint32_t i = 0; i < 9; i++)
        same &= jig_state_offset(a, i).x == jig_state_offset(b, i).x &&
                jig_state_offset(a, i).y == jig_state_offset(b, i).y;
    CHECK(same);
    jig_state_scatter(b, 78, (Rect){0, 0, 900, 900});
    CHECK(jig_state_offset(a, 0).x != jig_state_offset(b, 0).x);
    jig_state_destroy(b);
    done(p, a);
}

static void test_snap_and_reject(void)
{
    const double tol = 10.0;
    Puzzle *p;
    JigState *s = make(&p, 1, 2, 1); // pieces 0 | 1
    jig_state_scatter(s, 7, (Rect){0, 0, 1000, 1000});

    // Too far: rejected.
    place(s, 0, (Vec2){300, 200});
    place(s, 1, (Vec2){300 + 1.01 * tol, 200});
    CHECK(jig_state_drop(s, 1, tol) == 0 && s->n_groups == 2);

    // Just inside: accepted, and the dropped piece snaps onto the stationary one.
    place(s, 1, (Vec2){300 + 0.99 * tol, 200});
    const Vec2 stay = jig_state_offset(s, 0);
    CHECK(jig_state_drop(s, 1, tol) == 1 && jig_state_solved(s));
    CHECK(jig_state_offset(s, 1).x == stay.x && jig_state_offset(s, 1).y == stay.y);
    CHECK(jig_state_offset(s, 0).x == stay.x && jig_state_offset(s, 0).y == stay.y);

    // Dropping again is a no-op.
    CHECK(jig_state_drop(s, 0, tol) == 0);
    done(p, s);

    // Fresh pieces sit exactly aligned: zero tolerance still joins them, bad ones never do.
    s = make(&p, 1, 2, 1);
    CHECK(jig_state_drop(s, 0, 0.0) == 1);
    done(p, s);
    s = make(&p, 1, 2, 1);
    CHECK(jig_state_drop(s, 0, -1.0) == 0);
    CHECK(jig_state_drop(s, 0, NAN) == 0);
    CHECK(s->n_groups == 2);
    done(p, s);
}

static void test_only_adjacent_pieces_join(void)
{
    const double tol = 10.0;
    Puzzle *p;
    JigState *s = make(&p, 1, 3, 1); // 0 | 1 | 2
    jig_state_scatter(s, 3, (Rect){0, 0, 2000, 2000});
    const Vec2 o = {500, 400};
    place(s, 0, o);
    place(s, 2, (Vec2){o.x + 0.2 * tol, o.y});
    place(s, 1, (Vec2){1500, 1500});

    CHECK(jig_state_drop(s, 0, tol) == 0); // 0 and 2 are aligned but not adjacent
    CHECK(jig_state_drop(s, 2, tol) == 0);
    CHECK(s->n_groups == 3);

    // Piece 1 lands between them: one drop joins both (cascade).
    place(s, 1, (Vec2){o.x + 0.1 * tol, o.y});
    CHECK(jig_state_drop(s, 1, tol) == 2 && jig_state_solved(s));
    done(p, s);
}

static void test_full_solve(void)
{
    const double tol = 12.0;
    Puzzle *p;
    JigState *s = make(&p, 8, 8, 5);
    jig_state_scatter(s, 99, (Rect){-500, -500, 2000, 2000});
    JigRng rng = {.state = 1234};

    const Vec2 home = jig_state_offset(s, 0);
    for (uint32_t i = 1; i < 64; i++) {
        if (jig_state_find(s, i) == jig_state_find(s, 0))
            continue;
        const double nx = jig_rng_uniform(&rng, -0.5 * tol, 0.5 * tol);
        const double ny = jig_rng_uniform(&rng, -0.5 * tol, 0.5 * tol);
        place(s, i, (Vec2){home.x + nx, home.y + ny});
        CHECK(jig_state_drop(s, i, tol) >= 1);
        CHECK(jig_state_offset(s, 0).x == home.x); // the stationary group never moved
    }
    CHECK(jig_state_solved(s));
    for (uint32_t i = 0; i < 64; i++)
        CHECK(jig_state_offset(s, i).x == home.x && jig_state_offset(s, i).y == home.y);
    done(p, s);
}

static void test_draw_order(void)
{
    Puzzle *p;
    JigState *s = make(&p, 3, 3, 1);
    uint32_t order[9];

    CHECK(jig_state_draw_order(s, order));
    for (uint32_t i = 0; i < 9; i++)
        CHECK(order[i] == i); // initially row-major, last piece on top

    jig_state_raise(s, 4);
    CHECK(jig_state_draw_order(s, order));
    static const uint32_t a[9] = {0, 1, 2, 3, 5, 6, 7, 8, 4};
    for (uint32_t i = 0; i < 9; i++)
        CHECK(order[i] == a[i]);

    jig_state_raise(s, 0);
    CHECK(jig_state_draw_order(s, order));
    static const uint32_t b[9] = {1, 2, 3, 5, 6, 7, 8, 4, 0};
    for (uint32_t i = 0; i < 9; i++)
        CHECK(order[i] == b[i]);

    // Fresh pieces are all aligned, so one drop joins everything into a single
    // group; its pieces then come out in index order.
    CHECK(jig_state_drop(s, 8, 1.0) == 8 && jig_state_solved(s));
    CHECK(jig_state_draw_order(s, order));
    for (uint32_t i = 0; i < 9; i++)
        CHECK(order[i] == i);
    done(p, s);
}

// Draw order against an independent oracle: insertion sort on (z, index).
static void test_draw_order_fuzz(void)
{
    const double tol = 15.0;
    for (uint64_t seed = 1; seed <= 10; seed++) {
        JigRng rng = {.state = seed * 6151};
        Puzzle *p;
        JigState *s = make(&p, 4, 4, seed);
        jig_state_scatter(s, seed, (Rect){0, 0, 800, 800});
        uint32_t order[16], want[16];

        for (int step = 0; step < 300; step++) {
            const uint32_t i = jig_rng_next(&rng) % 16;
            if (jig_rng_next(&rng) & 1) {
                jig_state_raise(s, i);
            } else {
                const uint32_t r = i / 4, c = i % 4;
                const uint32_t nb = c + 1 < 4 ? i + 1 : (r + 1 < 4 ? i + 4 : i - 1);
                const Vec2 t = jig_state_offset(s, nb);
                place(s, i, (Vec2){t.x + jig_rng_uniform(&rng, -tol, tol),
                                   t.y + jig_rng_uniform(&rng, -tol, tol)});
                jig_state_drop(s, i, tol);
            }

            for (uint32_t k = 0; k < 16; k++) { // insertion sort of 0..15 by (z, index)
                uint32_t j = k;
                want[k] = k;
                while (j > 0 && jig_state_z(s, want[j - 1]) > jig_state_z(s, want[j])) {
                    const uint32_t t = want[j];
                    want[j] = want[j - 1];
                    want[j - 1] = t;
                    j--;
                }
            }
            CHECK(jig_state_draw_order(s, order));
            for (uint32_t k = 0; k < 16; k++)
                CHECK(order[k] == want[k]);
        }
        done(p, s);
    }
}

// ---------------------------------------------------------------------------
// Fuzz, with independent oracles

static uint32_t nb_of(const Puzzle *p, uint32_t i, int dir) // 0..3 = up, down, left, right
{
    const uint32_t r = i / p->cols, c = i % p->cols;
    switch (dir) {
    case 0: return r > 0 ? i - p->cols : UINT32_MAX;
    case 1: return r + 1 < p->rows ? i + p->cols : UINT32_MAX;
    case 2: return c > 0 ? i - 1 : UINT32_MAX;
    default: return c + 1 < p->cols ? i + 1 : UINT32_MAX;
    }
}

// Union-find structure agrees with the member cycles and the counters.
static bool structure_ok(JigState *s)
{
    uint32_t roots = 0, total = 0;
    for (uint32_t i = 0; i < s->n_pieces; i++) {
        if (jig_state_find(s, i) != i)
            continue;
        roots++;
        uint32_t count = 0, m = i;
        do {
            if (jig_state_find(s, m) != i || ++count > s->n_pieces)
                return false;
            m = s->next[m];
        } while (m != i);
        if (count != s->size[i])
            return false;
        total += count;
    }
    return roots == s->n_groups && total == s->n_pieces;
}

// After a drop, nothing adjacent to the group is still within tol of it.
// Scans every piece instead of walking the member cycle.
static bool closed_under_tol(JigState *s, uint32_t piece, double tol)
{
    const uint32_t g = jig_state_find(s, piece);
    for (uint32_t i = 0; i < s->n_pieces; i++) {
        if (jig_state_find(s, i) != g)
            continue;
        for (int dir = 0; dir < 4; dir++) {
            const uint32_t nb = nb_of(s->puzzle, i, dir);
            if (nb == UINT32_MAX || jig_state_find(s, nb) == g)
                continue;
            if (dist(jig_state_offset(s, i), jig_state_offset(s, nb)) <= tol)
                return false;
        }
    }
    return true;
}

static void test_fuzz(void)
{
    const double tol = 15.0;
    for (uint64_t seed = 1; seed <= 30; seed++) {
        JigRng rng = {.state = seed * 7919};
        const uint32_t rows = 2 + jig_rng_next(&rng) % 5, cols = 2 + jig_rng_next(&rng) % 6;
        Puzzle *p;
        JigState *s = make(&p, rows, cols, seed);
        const Rect area = {0, 0, 1500, 1500};
        jig_state_scatter(s, seed, area);
        const uint32_t n = s->n_pieces;
        bool *joined = malloc(n * 4 * sizeof *joined); // adjacency pair -> same group?
        if (!joined)
            exit(2);

        for (int step = 0; step < 2000; step++) {
            const uint32_t i = jig_rng_next(&rng) % n;
            if (jig_rng_next(&rng) & 1) {
                place(s, i, (Vec2){jig_rng_uniform(&rng, 0, area.w), jig_rng_uniform(&rng, 0, area.h)});
            } else {
                uint32_t nb;
                do
                    nb = nb_of(p, i, (int)(jig_rng_next(&rng) % 4));
                while (nb == UINT32_MAX);
                const Vec2 t = jig_state_offset(s, nb);
                const double nx = jig_rng_uniform(&rng, -2 * tol, 2 * tol);
                const double ny = jig_rng_uniform(&rng, -2 * tol, 2 * tol);
                place(s, i, (Vec2){t.x + nx, t.y + ny});
            }

            const uint32_t groups_before = s->n_groups;
            for (uint32_t a = 0; a < n; a++)
                for (int dir = 0; dir < 4; dir++) {
                    const uint32_t b = nb_of(p, a, dir);
                    joined[a * 4 + dir] =
                        b != UINT32_MAX && jig_state_find(s, a) == jig_state_find(s, b);
                }

            const uint32_t merges = jig_state_drop(s, i, tol);

            CHECK(merges == groups_before - s->n_groups);
            CHECK(structure_ok(s));
            CHECK(closed_under_tol(s, i, tol));
            for (uint32_t a = 0; a < n; a++) // groups only ever grow
                for (int dir = 0; dir < 4; dir++) {
                    const uint32_t b = nb_of(p, a, dir);
                    if (joined[a * 4 + dir])
                        CHECK(jig_state_find(s, a) == jig_state_find(s, b));
                }
        }
        free(joined);
        done(p, s);
    }
}

int main(void)
{
    test_basics();
    test_scatter_deterministic();
    test_snap_and_reject();
    test_only_adjacent_pieces_join();
    test_full_solve();
    test_draw_order();
    test_draw_order_fuzz();
    test_fuzz();

    fprintf(stderr, "%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
