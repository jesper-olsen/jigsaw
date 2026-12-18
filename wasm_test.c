// wasm_test.c - native tests for the export layer (jigsaw_wasm), exercised the
// way JavaScript will use it. White-box: includes jigsaw_wasm.c so the tests can
// compare against the state the handle wraps.
//
//   cc -std=c2x -O2 -Wall -Wextra -o wasm_test wasm_test.c jigsaw_hit.c jigsaw_state.c jigsaw.c -lm
//   ./wasm_test        (exit status 0 = all passed)

#include "jigsaw_wasm.c"

#include "jig_rng.h"

#include <stdio.h>
#include <stdlib.h>

static int checks = 0, failures = 0;

// The whole suite runs once per piece shape.
static uint32_t shape_under_test = JW_SHAPE_IRREGULAR;
static JigStyle style_under_test(void)
{
    return shape_under_test == JW_SHAPE_CLASSIC ? JIG_STYLE_CLASSIC : JIG_STYLE_DEFAULT;
}

#define CHECK(cond)                                                                    \
    do {                                                                               \
        checks++;                                                                      \
        if (!(cond)) {                                                                 \
            if (++failures <= 10)                                                      \
                fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
        }                                                                              \
    } while (0)

static JwGame *must_new(uint32_t rows, uint32_t cols, double w, double h, uint32_t seed)
{
    JwGame *g = jw_new(rows, cols, w, h, seed, shape_under_test);
    if (!g) {
        fprintf(stderr, "setup failed\n");
        exit(2);
    }
    return g;
}

static Vec2 cell_center(const JwGame *g, uint32_t piece)
{
    return (Vec2){(piece % g->puzzle->cols + 0.5) * g->puzzle->cell_w,
                  (piece / g->puzzle->cols + 0.5) * g->puzzle->cell_h};
}

// ---------------------------------------------------------------------------

static void test_lifecycle_and_guards(void)
{
    CHECK(jw_new(0, 4, 400, 300, 1, shape_under_test) == nullptr);
    CHECK(jw_new(3, 0, 400, 300, 1, shape_under_test) == nullptr);
    CHECK(jw_new(3, 4, -1, 300, 1, shape_under_test) == nullptr);
    CHECK(jw_new(3, 4, NAN, 300, 1, shape_under_test) == nullptr);
    CHECK(jw_new(JIG_MAX_DIM + 1, 4, 400, 300, 1, shape_under_test) == nullptr);
    CHECK(jw_new(3, 4, 400, 300, 1, 2) == nullptr); // unknown shape
    CHECK(jw_new(3, 4, 400, 300, 1, UINT32_MAX) == nullptr);
    CHECK(jw_outline_segments() == JIG_OUTLINE_SEGS && JW_OUTLINE_DOUBLES == 8 * JIG_OUTLINE_SEGS);
    jw_free(nullptr);

    JwGame *g = must_new(3, 4, 400, 300, 7);
    CHECK(jw_piece_count(g) == 12 && jw_cell_w(g) == 100.0 && jw_cell_h(g) == 100.0);
    CHECK(jw_groups(g) == 12 && !jw_solved(g));

    CHECK(jw_outline(g, 12) == nullptr && jw_outline(g, UINT32_MAX) == nullptr);
    CHECK(jw_bounds(g, 12) == nullptr && jw_bounds(g, UINT32_MAX) == nullptr);
    CHECK(jw_pick(g, 1e9, 1e9) == -1 && jw_pick(g, NAN, 5) == -1);
    CHECK(jw_pick(g, 150, 150) == 5); // fresh: solved positions

    CHECK(jw_scatter(g, 1, 0, 0, 0, 100) == 0 && jw_scatter(g, 1, 0, 0, NAN, 100) == 0);
    CHECK(jw_scatter(g, 1, 0, 0, 800, 600) == 1);

    // Bad calls change nothing.
    const double before = jw_offsets(g)[2 * 3];
    const uint32_t order_before = jw_draw_order(g)[11];
    jw_move(g, 12, 5, 5);
    jw_move(g, UINT32_MAX, 5, 5);
    jw_move(g, 3, NAN, 5);
    jw_move(g, 3, 5, INFINITY);
    jw_raise(g, 12);
    jw_raise(g, UINT32_MAX);
    CHECK(jw_drop(g, 12, 10) == 0 && jw_drop(g, UINT32_MAX, 10) == 0);
    CHECK(jw_offsets(g)[2 * 3] == before);
    CHECK(jw_draw_order(g)[11] == order_before);
    CHECK(jw_groups(g) == 12);
    jw_free(g);
}

static void test_outline_and_bounds(void)
{
    JwGame *g = must_new(3, 4, 400, 300, 7);
    Puzzle *q = jig_create(3, 4, 400, 300, 7, style_under_test()); // independent copy
    Bezier want[JIG_OUTLINE_SEGS];

    for (uint32_t i = 0; i < 12; i++) {
        const double *d = jw_outline(g, i);
        jig_piece_outline(q, i / 4, i % 4, want);
        bool same = d != nullptr;
        for (size_t s = 0; same && s < JIG_OUTLINE_SEGS; s++)
            for (int k = 0; k < 4; k++)
                same &= d[8 * s + 2 * k] == want[s].p[k].x && d[8 * s + 2 * k + 1] == want[s].p[k].y;
        CHECK(same);

        // Each segment starts where the previous ends, all the way round.
        for (size_t s = 0; s < JIG_OUTLINE_SEGS; s++) {
            const size_t nx = (s + 1) % JIG_OUTLINE_SEGS;
            CHECK(d[8 * s + 6] == d[8 * nx] && d[8 * s + 7] == d[8 * nx + 1]);
        }

        // Bounds are exactly the box of the control points.
        double x0 = d[0], y0 = d[1], x1 = d[0], y1 = d[1];
        for (size_t k = 0; k < JW_OUTLINE_DOUBLES; k += 2) {
            x0 = fmin(x0, d[k]);
            x1 = fmax(x1, d[k]);
            y0 = fmin(y0, d[k + 1]);
            y1 = fmax(y1, d[k + 1]);
        }
        const double *b = jw_bounds(g, i);
        CHECK(b[0] == x0 && b[1] == y0 && b[2] == x1 && b[3] == y1);
    }
    jig_destroy(q);
    jw_free(g);
}

static void test_scatter_and_offsets(void)
{
    JwGame *g = must_new(4, 5, 500, 400, 3);
    Puzzle *q = jig_create(4, 5, 500, 400, 3, style_under_test());
    JigState *ref = jig_state_create(q);

    // Same arguments to the core give the same layout (catches swapped arguments).
    CHECK(jw_scatter(g, 42, 10, 20, 900, 700) == 1);
    CHECK(jig_state_scatter(ref, 42, (Rect){10, 20, 900, 700}));
    const double *o = jw_offsets(g);
    for (uint32_t i = 0; i < 20; i++) {
        const Vec2 r = jig_state_offset(ref, i);
        CHECK(o[2 * i] == r.x && o[2 * i + 1] == r.y);
    }

    // Moving a group shows up for every piece of it, and only for those.
    jw_move(g, 7, 13, -4);
    jig_state_move_group(ref, 7, (Vec2){13, -4});
    o = jw_offsets(g);
    for (uint32_t i = 0; i < 20; i++) {
        const Vec2 r = jig_state_offset(ref, i);
        CHECK(o[2 * i] == r.x && o[2 * i + 1] == r.y);
    }

    jig_state_destroy(ref);
    jig_destroy(q);
    jw_free(g);
}

static void test_grid_choices(void)
{
    JigGrid want[JW_MAX_GRID_CHOICES];
    static const double aspects[] = {1.0, 1.5, 16.0 / 9, 0.75, 3.0};
    for (size_t a = 0; a < sizeof aspects / sizeof *aspects; a++) {
        const uint32_t n = jw_grid_choices(aspects[a], 4, 300);
        const size_t nw = jig_grid_choices(aspects[a], 4, 300, want, JW_MAX_GRID_CHOICES);
        CHECK(n == nw && n > 0 && n <= JW_MAX_GRID_CHOICES);
        const uint32_t *d = jw_grid_choice_data();
        bool same = n == nw;
        for (uint32_t i = 0; same && i < n; i++)
            same = d[2 * i] == want[i].rows && d[2 * i + 1] == want[i].cols;
        CHECK(same);
    }
    CHECK(jw_grid_choices(NAN, 4, 300) == 0);
    CHECK(jw_grid_choices(1.5, 300, 4) == 0);
    // Truncated to the capacity, smallest counts first.
    const uint32_t n = jw_grid_choices(1.5, 1, 1000000);
    CHECK(n == JW_MAX_GRID_CHOICES);
}

// ---------------------------------------------------------------------------
// Draw order: cache vs. oracle, and "what you see on top is what you pick"

static bool is_permutation_sorted_by_z(JwGame *g, const uint32_t *order)
{
    const uint32_t n = jw_piece_count(g);
    bool *seen = calloc(n, sizeof *seen);
    if (!seen)
        exit(2);
    bool ok = true;
    for (uint32_t k = 0; k < n && ok; k++) {
        ok = order[k] < n && !seen[order[k]];
        if (ok) {
            seen[order[k]] = true;
            if (k > 0) {
                const uint64_t za = jig_state_z(g->state, order[k - 1]);
                const uint64_t zb = jig_state_z(g->state, order[k]);
                ok = za < zb || (za == zb && order[k - 1] < order[k]);
            }
        }
    }
    free(seen);
    return ok;
}

// Topmost piece containing pt, found by walking the draw order from the top.
static int32_t top_by_draw_order(JwGame *g, Vec2 pt)
{
    const uint32_t *order = jw_draw_order(g);
    const double *off = jw_offsets(g);
    for (uint32_t k = jw_piece_count(g); k-- > 0;) {
        const uint32_t p = order[k];
        if (jig_piece_contains(g->puzzle, p, (Vec2){pt.x - off[2 * p], pt.y - off[2 * p + 1]}))
            return (int32_t)p;
    }
    return -1;
}

static void test_draw_order_fuzz(void)
{
    const double tol = 15.0;
    for (uint32_t seed = 1; seed <= 15; seed++) {
        JigRng rng = {.state = seed * 2713};
        const uint32_t rows = 2 + jig_rng_next(&rng) % 4, cols = 2 + jig_rng_next(&rng) % 5;
        JwGame *g = must_new(rows, cols, 100.0 * cols, 100.0 * rows, seed);
        const double aw = 140.0 * cols, ah = 140.0 * rows; // crowded: lots of overlap
        jw_scatter(g, seed, 0, 0, aw, ah);
        const uint32_t n = jw_piece_count(g);

        for (int step = 0; step < 120; step++) {
            (void)jw_draw_order(g); // populate the cache, so a missed invalidation shows up
            const uint32_t i = jig_rng_next(&rng) % n;
            switch (jig_rng_next(&rng) % 4) {
            case 0:
                jw_move(g, i, jig_rng_uniform(&rng, -80, 80), jig_rng_uniform(&rng, -80, 80));
                break;
            case 1:
                jw_raise(g, i);
                break;
            case 2: {
                const uint32_t r = i / cols, c = i % cols;
                const uint32_t nb = c + 1 < cols ? i + 1 : (r + 1 < rows ? i + cols : i - 1);
                const double *o = jw_offsets(g);
                const double tx = o[2 * nb] + jig_rng_uniform(&rng, -2 * tol, 2 * tol);
                const double ty = o[2 * nb + 1] + jig_rng_uniform(&rng, -2 * tol, 2 * tol);
                jw_move(g, i, tx - o[2 * i], ty - o[2 * i + 1]);
                jw_drop(g, i, tol);
                break;
            }
            default:
                if (jig_rng_next(&rng) % 8 == 0)
                    jw_scatter(g, seed + (uint32_t)step, 0, 0, aw, ah);
                break;
            }

            const uint32_t *order = jw_draw_order(g);
            CHECK(order && is_permutation_sorted_by_z(g, order));

            for (int q = 0; q < 8; q++) {
                const uint32_t pc = jig_rng_next(&rng) % n;
                const double *o = jw_offsets(g);
                const Vec2 c = cell_center(g, pc);
                const Vec2 pt = q < 4 ? (Vec2){jig_rng_uniform(&rng, -20, aw + 20),
                                                jig_rng_uniform(&rng, -20, ah + 20)}
                                      : (Vec2){c.x + o[2 * pc], c.y + o[2 * pc + 1]};
                CHECK(jw_pick(g, pt.x, pt.y) == top_by_draw_order(g, pt));
            }
        }
        jw_free(g);
    }
}

// ---------------------------------------------------------------------------
// A bot that plays a whole game through the API only, like the page will.

static void test_play_through(void)
{
    const double tol = 12.0;
    const uint32_t rows = 6, cols = 8, n = rows * cols;
    JwGame *g = must_new(rows, cols, 800, 600, 3);
    JigRng rng = {.state = 99};
    CHECK(jw_scatter(g, 11, 0, 0, 1300, 1000));

    int iterations = 0;
    while (!jw_solved(g) && iterations++ < 20 * (int)n) {
        // Press somewhere that certainly is on a piece; the topmost one there is grabbed.
        const uint32_t pc = jig_rng_next(&rng) % n;
        const double *o = jw_offsets(g);
        const Vec2 c = cell_center(g, pc);
        const int32_t j = jw_pick(g, c.x + o[2 * pc], c.y + o[2 * pc + 1]);
        CHECK(j >= 0);
        if (j < 0)
            break;

        jw_raise(g, (uint32_t)j);
        const uint32_t top = jw_draw_order(g)[n - 1];
        CHECK(jig_state_find(g->state, top) == jig_state_find(g->state, (uint32_t)j));

        // Carry the group to a grid-neighbour that belongs to another group.
        const uint32_t root = jig_state_find(g->state, (uint32_t)j);
        uint32_t from = JIG_NO_PIECE, onto = JIG_NO_PIECE;
        for (uint32_t m = 0; m < n && onto == JIG_NO_PIECE; m++) {
            if (jig_state_find(g->state, m) != root)
                continue;
            const uint32_t r = m / cols, cc = m % cols;
            const uint32_t nbs[4] = {r > 0 ? m - cols : JIG_NO_PIECE,
                                     r + 1 < rows ? m + cols : JIG_NO_PIECE,
                                     cc > 0 ? m - 1 : JIG_NO_PIECE,
                                     cc + 1 < cols ? m + 1 : JIG_NO_PIECE};
            for (int k = 0; k < 4; k++)
                if (nbs[k] != JIG_NO_PIECE && jig_state_find(g->state, nbs[k]) != root) {
                    from = m;
                    onto = nbs[k];
                    break;
                }
        }
        if (onto == JIG_NO_PIECE)
            break; // no foreign neighbour: must already be solved

        o = jw_offsets(g);
        const double nx = jig_rng_uniform(&rng, -0.5 * tol, 0.5 * tol);
        const double ny = jig_rng_uniform(&rng, -0.5 * tol, 0.5 * tol);
        const uint32_t before = jw_groups(g);
        jw_move(g, from, o[2 * onto] + nx - o[2 * from], o[2 * onto + 1] + ny - o[2 * from + 1]);
        const uint32_t joins = jw_drop(g, from, tol);
        CHECK(joins >= 1 && jw_groups(g) == before - joins);
    }

    CHECK(jw_solved(g) && jw_groups(g) == 1);
    const double *o = jw_offsets(g);
    for (uint32_t i = 1; i < n; i++)
        CHECK(o[2 * i] == o[0] && o[2 * i + 1] == o[1]);
    jw_free(g);
}

int main(void)
{
    for (uint32_t shape = 0; shape < 2; shape++) {
        shape_under_test = shape;
        test_lifecycle_and_guards();
        test_grid_choices();
        test_outline_and_bounds();
        test_scatter_and_offsets();
        test_draw_order_fuzz();
        test_play_through();
    }

    fprintf(stderr, "%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
