// jigsaw_state.c - see jigsaw_state.h

#include "jigsaw_state.h"

#include "jig_rng.h"

#include <assert.h>
#include <math.h>
#include <stdlib.h>

static void reset_groups(JigState *s)
{
    for (uint32_t i = 0; i < s->n_pieces; i++) {
        s->parent[i] = i;
        s->next[i] = i; // a one-element cycle
        s->size[i] = 1;
        s->off[i] = (Vec2){0.0, 0.0};
        s->z[i] = (uint64_t)i + 1;
    }
    s->n_groups = s->n_pieces;
    s->z_last = s->n_pieces;
}

// Boxes in solved coordinates. A Bezier lies inside the hull of its control
// points, so the control-point box is a safe (slightly loose) bound.
static void compute_bounds(JigState *s)
{
    const Puzzle *p = s->puzzle;
    Bezier o[JIG_OUTLINE_SEGS];
    for (uint32_t r = 0; r < p->rows; r++)
        for (uint32_t c = 0; c < p->cols; c++) {
            jig_piece_outline(p, r, c, o);
            JigBounds b = {o[0].p[0].x, o[0].p[0].y, o[0].p[0].x, o[0].p[0].y};
            for (size_t i = 0; i < JIG_OUTLINE_SEGS; i++)
                for (int k = 0; k < 4; k++) {
                    b.x0 = fmin(b.x0, o[i].p[k].x);
                    b.y0 = fmin(b.y0, o[i].p[k].y);
                    b.x1 = fmax(b.x1, o[i].p[k].x);
                    b.y1 = fmax(b.y1, o[i].p[k].y);
                }
            s->bounds[(size_t)r * p->cols + c] = b;
        }
}

JigState *jig_state_create(const Puzzle *p)
{
    if (!p)
        return nullptr;
    JigState *s = calloc(1, sizeof *s);
    if (!s)
        return nullptr;

    s->puzzle = p;
    s->n_pieces = p->rows * p->cols; // <= JIG_MAX_DIM^2, fits in uint32_t
    s->parent = malloc(s->n_pieces * sizeof *s->parent);
    s->next = malloc(s->n_pieces * sizeof *s->next);
    s->size = malloc(s->n_pieces * sizeof *s->size);
    s->off = malloc(s->n_pieces * sizeof *s->off);
    s->z = malloc(s->n_pieces * sizeof *s->z);
    s->bounds = malloc(s->n_pieces * sizeof *s->bounds);
    if (!s->parent || !s->next || !s->size || !s->off || !s->z || !s->bounds) {
        jig_state_destroy(s);
        return nullptr;
    }
    reset_groups(s);
    compute_bounds(s);
    return s;
}

void jig_state_destroy(JigState *s)
{
    if (!s)
        return;
    free(s->parent);
    free(s->next);
    free(s->size);
    free(s->off);
    free(s->z);
    free(s->bounds);
    free(s);
}

bool jig_state_scatter(JigState *s, uint64_t seed, Rect area)
{
    if (!isfinite(area.x) || !isfinite(area.y) || !isfinite(area.w) || !isfinite(area.h) ||
        !(area.w > 0.0) || !(area.h > 0.0))
        return false;

    reset_groups(s);

    const Puzzle *p = s->puzzle;
    const double range_x = fmax(0.0, area.w - p->cell_w);
    const double range_y = fmax(0.0, area.h - p->cell_h);
    JigRng rng = {.state = seed};

    // Draw order (x then y, pieces row-major) is part of the seed contract.
    for (uint32_t r = 0; r < p->rows; r++)
        for (uint32_t c = 0; c < p->cols; c++) {
            const double tx = area.x + jig_rng_uniform(&rng, 0.0, range_x);
            const double ty = area.y + jig_rng_uniform(&rng, 0.0, range_y);
            s->off[(size_t)r * p->cols + c] = (Vec2){tx - c * p->cell_w, ty - r * p->cell_h};
        }
    return true;
}

uint32_t jig_state_find(JigState *s, uint32_t piece)
{
    assert(piece < s->n_pieces);
    while (s->parent[piece] != piece) { // path halving
        s->parent[piece] = s->parent[s->parent[piece]];
        piece = s->parent[piece];
    }
    return piece;
}

Vec2 jig_state_offset(JigState *s, uint32_t piece)
{
    return s->off[jig_state_find(s, piece)];
}

void jig_state_move_group(JigState *s, uint32_t piece, Vec2 delta)
{
    Vec2 *o = &s->off[jig_state_find(s, piece)];
    o->x += delta.x;
    o->y += delta.y;
}

uint64_t jig_state_z(JigState *s, uint32_t piece)
{
    return s->z[jig_state_find(s, piece)];
}

void jig_state_raise(JigState *s, uint32_t piece)
{
    s->z[jig_state_find(s, piece)] = ++s->z_last;
}

typedef struct {
    uint64_t z;
    uint32_t piece;
} ZKey;

static int cmp_zkey(const void *pa, const void *pb)
{
    const ZKey *a = pa, *b = pb;
    if (a->z != b->z)
        return a->z < b->z ? -1 : 1;
    if (a->piece != b->piece)
        return a->piece < b->piece ? -1 : 1;
    return 0;
}

bool jig_state_draw_order(JigState *s, uint32_t *order)
{
    ZKey *k = malloc(s->n_pieces * sizeof *k);
    if (!k)
        return false;
    for (uint32_t i = 0; i < s->n_pieces; i++)
        k[i] = (ZKey){.z = jig_state_z(s, i), .piece = i};
    qsort(k, s->n_pieces, sizeof *k, cmp_zkey);
    for (uint32_t i = 0; i < s->n_pieces; i++)
        order[i] = k[i].piece;
    free(k);
    return true;
}

// Join two distinct group roots; the merged group gets offset `off`.
static void merge(JigState *s, uint32_t a, uint32_t b, Vec2 off)
{
    if (s->size[a] < s->size[b]) {
        const uint32_t t = a;
        a = b;
        b = t;
    }
    s->parent[b] = a;
    s->size[a] += s->size[b];
    s->off[a] = off;
    if (s->z[b] > s->z[a])
        s->z[a] = s->z[b]; // the merged group keeps the higher position

    // Swapping one `next` from each of two disjoint cycles splices them into one.
    const uint32_t t = s->next[a];
    s->next[a] = s->next[b];
    s->next[b] = t;

    s->n_groups--;
}

// Grid neighbours of piece i: up, down, left, right. JIG_NO_PIECE where the piece
// is on the border.
static void neighbours(const JigState *s, uint32_t i, uint32_t out[static 4])
{
    const uint32_t cols = s->puzzle->cols, rows = s->puzzle->rows;
    const uint32_t r = i / cols, c = i % cols;
    out[0] = r > 0 ? i - cols : JIG_NO_PIECE;
    out[1] = r + 1 < rows ? i + cols : JIG_NO_PIECE;
    out[2] = c > 0 ? i - 1 : JIG_NO_PIECE;
    out[3] = c + 1 < cols ? i + 1 : JIG_NO_PIECE;
}

uint32_t jig_state_drop(JigState *s, uint32_t piece, double tol)
{
    if (!(tol >= 0.0))
        return 0; // negative or NaN
    const double tol2 = tol * tol;

    uint32_t merges = 0;
    for (;;) {
        const uint32_t g = jig_state_find(s, piece);
        const Vec2 og = s->off[g];

        // Nearest foreign group, within tol, that touches any member of g.
        uint32_t best = JIG_NO_PIECE;
        double best_d2 = INFINITY;
        uint32_t m = g;
        do {
            uint32_t nb[4];
            neighbours(s, m, nb);
            for (int k = 0; k < 4; k++) {
                if (nb[k] == JIG_NO_PIECE)
                    continue;
                const uint32_t o = jig_state_find(s, nb[k]);
                if (o == g)
                    continue;
                const double dx = s->off[o].x - og.x, dy = s->off[o].y - og.y;
                const double d2 = dx * dx + dy * dy;
                if (d2 <= tol2 && d2 < best_d2) {
                    best_d2 = d2;
                    best = o;
                }
            }
            m = s->next[m];
        } while (m != g);

        if (best == JIG_NO_PIECE)
            return merges;
        merge(s, g, best, s->off[best]); // dropped group snaps onto `best`
        merges++;
    }
}
