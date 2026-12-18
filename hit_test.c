// hit_test.c - tests for jigsaw_hit (and the stacking order in jigsaw_state).
//
//   cc -std=c2x -O2 -Wall -Wextra -o hit_test hit_test.c jigsaw_hit.c jigsaw_state.c jigsaw.c -lm
//   ./hit_test        (exit status 0 = all passed)
//
// How jig_piece_contains is validated, independently of the code under test:
//   partition - on a fresh puzzle every random point lies in exactly one piece
//   knobs     - a point just inside each knob's tip belongs to the piece that
//               owns the knob, not to the neighbour it pokes into
//   accuracy  - points a hair either side of the true Bezier land on opposite
//               sides of the shape (0.5% of a cell side)
// jig_pick is then checked against a brute-force oracle (no bounding boxes).

#include "jig_rng.h"
#include "jigsaw_hit.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static int checks = 0, failures = 0;

// The whole suite runs once per piece shape.
static JigStyle style_under_test;

#define CHECK(cond)                                                                    \
    do {                                                                               \
        checks++;                                                                      \
        if (!(cond)) {                                                                 \
            if (++failures <= 10)                                                      \
                fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
        }                                                                              \
    } while (0)

static Vec2 bez(const Bezier *b, double t)
{
    const double m = 1.0 - t;
    const double b0 = m * m * m, b1 = 3 * m * m * t, b2 = 3 * m * t * t, b3 = t * t * t;
    return (Vec2){b0 * b->p[0].x + b1 * b->p[1].x + b2 * b->p[2].x + b3 * b->p[3].x,
                  b0 * b->p[0].y + b1 * b->p[1].y + b2 * b->p[2].y + b3 * b->p[3].y};
}

static Vec2 cell_center(const Puzzle *p, uint32_t piece)
{
    return (Vec2){(piece % p->cols + 0.5) * p->cell_w, (piece / p->cols + 0.5) * p->cell_h};
}

// Move piece's group so that its offset becomes `target` (up to rounding).
static void place(JigState *s, uint32_t piece, Vec2 target)
{
    const Vec2 cur = jig_state_offset(s, piece);
    jig_state_move_group(s, piece, (Vec2){target.x - cur.x, target.y - cur.y});
}

// Move piece's group so that the piece's cell centre lands on `where`.
static void center_at(JigState *s, uint32_t piece, Vec2 where)
{
    const Vec2 c = cell_center(s->puzzle, piece);
    place(s, piece, (Vec2){where.x - c.x, where.y - c.y});
}

static Vec2 center_now(JigState *s, uint32_t piece)
{
    const Vec2 c = cell_center(s->puzzle, piece), o = jig_state_offset(s, piece);
    return (Vec2){c.x + o.x, c.y + o.y};
}

static JigState *make(Puzzle **out, uint32_t rows, uint32_t cols, double w, double h, uint64_t seed)
{
    Puzzle *p = jig_create(rows, cols, w, h, seed, style_under_test);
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
// Shape tests on a fresh (solved-position) puzzle

static void test_basics(void)
{
    Puzzle *p;
    JigState *s = make(&p, 3, 3, 300, 300, 1);

    for (uint32_t i = 0; i < 9; i++) {
        for (uint32_t j = 0; j < 9; j++)
            CHECK(jig_piece_contains(p, j, cell_center(p, i)) == (i == j));
        CHECK(jig_pick(s, cell_center(p, i)) == i);
    }
    CHECK(!jig_piece_contains(p, 9, (Vec2){150, 150})); // out of range
    CHECK(!jig_piece_contains(p, UINT32_MAX, (Vec2){150, 150}));

    // Outside the board nothing is hit.
    CHECK(jig_pick(s, (Vec2){-5, 150}) == JIG_NO_PIECE);
    CHECK(jig_pick(s, (Vec2){150, 305}) == JIG_NO_PIECE);
    CHECK(jig_pick(s, (Vec2){305, -5}) == JIG_NO_PIECE);
    CHECK(jig_pick(s, (Vec2){1e9, -1e9}) == JIG_NO_PIECE);
    done(p, s);
}

static void test_partition(void)
{
    static const struct {
        uint32_t rows, cols;
        double w, h;
    } cfg[] = {{5, 7, 700, 500}, {1, 4, 400, 100}, {4, 1, 100, 400}, {6, 6, 600, 600}};

    for (size_t k = 0; k < sizeof cfg / sizeof *cfg; k++)
        for (uint64_t seed = 1; seed <= 3; seed++) {
            Puzzle *p;
            JigState *s = make(&p, cfg[k].rows, cfg[k].cols, cfg[k].w, cfg[k].h, seed);
            JigRng rng = {.state = seed * 31 + k};

            for (int n = 0; n < 6000; n++) {
                const Vec2 pt = {jig_rng_uniform(&rng, 0, cfg[k].w),
                                 jig_rng_uniform(&rng, 0, cfg[k].h)};
                uint32_t owners = 0, owner = JIG_NO_PIECE;
                for (uint32_t i = 0; i < s->n_pieces; i++)
                    if (jig_piece_contains(p, i, pt)) {
                        owners++;
                        owner = i;
                    }
                CHECK(owners == 1); // the pieces tile the board
                if (owners == 1) {
                    CHECK(jig_pick(s, pt) == owner);
                    const JigBounds *b = &s->bounds[owner]; // boxes never clip a shape
                    CHECK(pt.x >= b->x0 && pt.x <= b->x1 && pt.y >= b->y0 && pt.y <= b->y1);
                }
            }
            done(p, s);
        }
}

// Probe just inside a knob's tip, and check which piece owns it.
static void check_knob(JigState *s, const Edge *e, Vec2 nrm, uint32_t owner_if_pos,
                       uint32_t owner_if_neg)
{
    const Puzzle *p = s->puzzle;
    const Vec2 a = e->seg[0].p[0];
    const Vec2 apex = e->seg[JIG_EDGE_SEGS / 2 - 1].p[3]; // middle of the edge: the knob's tip
    const double across = (apex.x - a.x) * nrm.x + (apex.y - a.y) * nrm.y;
    const Vec2 base = {apex.x - across * nrm.x, apex.y - across * nrm.y};
    const Vec2 probe = {apex.x + (base.x - apex.x) * 0.15, apex.y + (base.y - apex.y) * 0.15};

    const uint32_t owner = across > 0 ? owner_if_pos : owner_if_neg;
    const uint32_t other = across > 0 ? owner_if_neg : owner_if_pos;
    CHECK(jig_piece_contains(p, owner, probe));
    CHECK(!jig_piece_contains(p, other, probe));
    CHECK(jig_pick(s, probe) == owner);
}

static void test_knob_ownership(void)
{
    for (uint64_t seed = 1; seed <= 5; seed++) {
        Puzzle *p;
        JigState *s = make(&p, 6, 8, 800, 600, seed);

        // Horizontal edge (r, c), normal (0, 1) = down. A tip below the line belongs
        // to the piece above it; a tip above the line, to the piece below.
        for (uint32_t r = 1; r < p->rows; r++)
            for (uint32_t c = 0; c < p->cols; c++)
                check_knob(s, jig_h_edge(p, r, c), (Vec2){0, 1}, (r - 1) * p->cols + c,
                           r * p->cols + c);

        // Vertical edge (r, c), normal (-1, 0) = left. A tip left of the line belongs
        // to the piece on the right; a tip right of the line, to the piece on the left.
        for (uint32_t r = 0; r < p->rows; r++)
            for (uint32_t c = 1; c < p->cols; c++)
                check_knob(s, jig_v_edge(p, r, c), (Vec2){-1, 0}, r * p->cols + c,
                           r * p->cols + c - 1);
        done(p, s);
    }
}

// The flattened polygon must hug the true curve: a point a hair inside the
// Bezier is in the piece, a hair outside is not. (The partition and knob tests
// cannot see flattening error, because shared edges flatten identically.)
static void test_outline_accuracy(void)
{
    Puzzle *p;
    JigState *s = make(&p, 3, 4, 400, 300, 9);
    const double delta = 0.005 * fmin(p->cell_w, p->cell_h);
    Bezier o[JIG_OUTLINE_SEGS];

    for (uint32_t piece = 0; piece < s->n_pieces; piece++) {
        jig_piece_outline(p, piece / p->cols, piece % p->cols, o);
        for (size_t i = 0; i < JIG_OUTLINE_SEGS; i++)
            for (int k = 1; k <= 9; k++) {
                const double t = k / 10.0, m = 1.0 - t;
                const Bezier *b = &o[i];
                const Vec2 pt = bez(b, t);
                const Vec2 d = { // tangent (up to a factor 3)
                    m * m * (b->p[1].x - b->p[0].x) + 2 * m * t * (b->p[2].x - b->p[1].x) +
                        t * t * (b->p[3].x - b->p[2].x),
                    m * m * (b->p[1].y - b->p[0].y) + 2 * m * t * (b->p[2].y - b->p[1].y) +
                        t * t * (b->p[3].y - b->p[2].y)};
                const double len = hypot(d.x, d.y);
                if (len == 0.0)
                    continue;
                // Outlines run clockwise on screen (y down), so the inside is to the
                // right of the direction of travel: (dx, dy) -> (-dy, dx).
                const Vec2 in = {-d.y / len, d.x / len};
                CHECK(jig_piece_contains(p, piece, (Vec2){pt.x + delta * in.x, pt.y + delta * in.y}));
                CHECK(!jig_piece_contains(p, piece, (Vec2){pt.x - delta * in.x, pt.y - delta * in.y}));
            }
    }
    done(p, s);
}

// ---------------------------------------------------------------------------
// Offsets and stacking

static void test_offsets_and_stacking(void)
{
    const double tol = 10.0;
    Puzzle *p;
    JigState *s = make(&p, 1, 3, 300, 100, 1); // pieces 0 | 1 | 2
    jig_state_scatter(s, 5, (Rect){0, 0, 3000, 3000});

    // Pieces 0 and 2 stacked on the same spot: the higher z wins, raise flips it.
    const Vec2 P = {1000, 1000};
    center_at(s, 0, P);
    center_at(s, 2, P);
    center_at(s, 1, (Vec2){5000, 5000});
    CHECK(jig_state_z(s, 0) == 1 && jig_state_z(s, 1) == 2 && jig_state_z(s, 2) == 3);
    CHECK(jig_pick(s, P) == 2);
    jig_state_raise(s, 0);
    CHECK(jig_state_z(s, 0) == 4 && jig_pick(s, P) == 0);
    jig_state_raise(s, 2);
    CHECK(jig_pick(s, P) == 2);
    jig_state_raise(s, 2); // already on top: still on top
    CHECK(jig_pick(s, P) == 2);
    CHECK(jig_pick(s, center_now(s, 1)) == 1);
    CHECK(jig_pick(s, (Vec2){9000, 9000}) == JIG_NO_PIECE);

    // Moving a group moves what is hit.
    jig_state_move_group(s, 2, (Vec2){100, 0});
    CHECK(jig_pick(s, P) == 0);
    CHECK(jig_pick(s, (Vec2){P.x + 100, P.y}) == 2);
    done(p, s);

    // Merging: offsets apply per group, and the merged group keeps the higher z.
    s = make(&p, 1, 3, 300, 100, 1);
    jig_state_scatter(s, 5, (Rect){0, 0, 3000, 3000});
    const Vec2 O = {1000, 1000};
    place(s, 0, O);
    place(s, 1, (Vec2){O.x + 3, O.y + 2});
    place(s, 2, (Vec2){5000, 5000});
    jig_state_raise(s, 0); // z: piece 0 = 4, piece 1 = 2
    CHECK(jig_state_drop(s, 1, tol) == 1);
    CHECK(jig_state_z(s, 0) == 4 && jig_state_z(s, 1) == 4);
    CHECK(jig_pick(s, center_now(s, 1)) == 1);
    CHECK(jig_pick(s, center_now(s, 0)) == 0);
    CHECK(jig_pick(s, cell_center(p, 1)) == JIG_NO_PIECE); // its solved spot is empty now

    // Scatter resets the stacking.
    jig_state_scatter(s, 6, (Rect){0, 0, 3000, 3000});
    CHECK(jig_state_z(s, 0) == 1 && jig_state_z(s, 1) == 2 && jig_state_z(s, 2) == 3);
    done(p, s);
}

// ---------------------------------------------------------------------------
// Fuzz against a brute-force oracle

static uint32_t oracle_pick(JigState *s, Vec2 pt)
{
    uint32_t best = JIG_NO_PIECE;
    uint64_t best_z = 0;
    for (uint32_t i = 0; i < s->n_pieces; i++) {
        const Vec2 o = jig_state_offset(s, i);
        if (!jig_piece_contains(s->puzzle, i, (Vec2){pt.x - o.x, pt.y - o.y}))
            continue;
        const uint64_t z = jig_state_z(s, i);
        if (best == JIG_NO_PIECE || z > best_z) {
            best = i;
            best_z = z;
        }
    }
    return best;
}

// Group z values are distinct, positive, and not beyond z_last.
static bool z_ok(JigState *s)
{
    for (uint32_t i = 0; i < s->n_pieces; i++) {
        if (jig_state_find(s, i) != i)
            continue;
        if (s->z[i] == 0 || s->z[i] > s->z_last)
            return false;
        for (uint32_t j = i + 1; j < s->n_pieces; j++)
            if (jig_state_find(s, j) == j && s->z[j] == s->z[i])
                return false;
    }
    return true;
}

static void test_fuzz(void)
{
    const double tol = 15.0;
    for (uint64_t seed = 1; seed <= 20; seed++) {
        JigRng rng = {.state = seed * 104729};
        const uint32_t rows = 2 + jig_rng_next(&rng) % 4, cols = 2 + jig_rng_next(&rng) % 5;
        Puzzle *p;
        JigState *s = make(&p, rows, cols, 100.0 * cols, 100.0 * rows, seed);
        const Rect area = {0, 0, 140.0 * cols, 140.0 * rows}; // crowded: lots of overlap
        jig_state_scatter(s, seed, area);

        for (int step = 0; step < 150; step++) {
            const uint32_t i = jig_rng_next(&rng) % s->n_pieces;
            switch (jig_rng_next(&rng) % 3) {
            case 0:
                jig_state_move_group(s, i, (Vec2){jig_rng_uniform(&rng, -100, 100),
                                                  jig_rng_uniform(&rng, -100, 100)});
                break;
            case 1:
                jig_state_raise(s, i);
                break;
            default: { // bring a piece next to a grid neighbour and drop it
                const uint32_t r = i / cols, c = i % cols;
                uint32_t nb = i;
                switch (jig_rng_next(&rng) % 4) {
                case 0: nb = r > 0 ? i - cols : i + cols; break;
                case 1: nb = r + 1 < rows ? i + cols : i - cols; break;
                case 2: nb = c > 0 ? i - 1 : i + 1; break;
                default: nb = c + 1 < cols ? i + 1 : i - 1; break;
                }
                const Vec2 t = jig_state_offset(s, nb);
                place(s, i, (Vec2){t.x + jig_rng_uniform(&rng, -2 * tol, 2 * tol),
                                   t.y + jig_rng_uniform(&rng, -2 * tol, 2 * tol)});
                jig_state_drop(s, i, tol);
                break;
            }
            }
            CHECK(z_ok(s));

            for (int q = 0; q < 12; q++) {
                Vec2 pt;
                if (q < 6) { // anywhere near the play area
                    pt = (Vec2){jig_rng_uniform(&rng, -50, area.w + 50),
                                jig_rng_uniform(&rng, -50, area.h + 50)};
                } else { // somewhere that certainly is on a piece
                    pt = center_now(s, jig_rng_next(&rng) % s->n_pieces);
                }
                CHECK(jig_pick(s, pt) == oracle_pick(s, pt));
            }
        }
        done(p, s);
    }
}

int main(void)
{
    const JigStyle styles[] = {JIG_STYLE_DEFAULT, JIG_STYLE_CLASSIC};
    for (size_t i = 0; i < sizeof styles / sizeof *styles; i++) {
        style_under_test = styles[i];
        test_basics();
        test_partition();
        test_knob_ownership();
        test_outline_accuracy();
        test_offsets_and_stacking();
        test_fuzz();
    }

    fprintf(stderr, "%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
