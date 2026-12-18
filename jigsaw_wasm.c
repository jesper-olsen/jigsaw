// jigsaw_wasm.c - see jigsaw_wasm.h

#include "jigsaw_wasm.h"

#include "jigsaw_hit.h"

#include <math.h>
#include <stdlib.h>

static_assert(JW_OUTLINE_DOUBLES == JIG_OUTLINE_SEGS * 8, "outline layout");

struct JwGame {
    Puzzle *puzzle;
    JigState *state;
    bool order_dirty; // z changed since `order` was computed
    uint32_t *order;  // n_pieces
    double *offsets;  // 2 * n_pieces
    double outline[JW_OUTLINE_DOUBLES];
    double bounds[4];
};

uint32_t jw_outline_segments(void)
{
    return JIG_OUTLINE_SEGS;
}

JwGame *jw_new(uint32_t rows, uint32_t cols, double width, double height, uint32_t seed,
               uint32_t shape)
{
    if (shape != JW_SHAPE_IRREGULAR && shape != JW_SHAPE_CLASSIC)
        return nullptr;
    JwGame *g = calloc(1, sizeof *g);
    if (!g)
        return nullptr;
    g->puzzle = jig_create(rows, cols, width, height, seed,
                           shape == JW_SHAPE_CLASSIC ? JIG_STYLE_CLASSIC : JIG_STYLE_DEFAULT);
    g->state = g->puzzle ? jig_state_create(g->puzzle) : nullptr;
    if (!g->state) {
        jw_free(g);
        return nullptr;
    }
    const size_t n = g->state->n_pieces;
    g->order = malloc(n * sizeof *g->order);
    g->offsets = malloc(2 * n * sizeof *g->offsets);
    if (!g->order || !g->offsets) {
        jw_free(g);
        return nullptr;
    }
    g->order_dirty = true;
    return g;
}

void jw_free(JwGame *g)
{
    if (!g)
        return;
    jig_state_destroy(g->state);
    jig_destroy(g->puzzle);
    free(g->order);
    free(g->offsets);
    free(g);
}

// Not tied to a game, so it lives outside JwGame (wasm is single-threaded).
static uint32_t grid_data[2 * JW_MAX_GRID_CHOICES];

uint32_t jw_grid_choices(double aspect, uint32_t min_pieces, uint32_t max_pieces)
{
    JigGrid out[JW_MAX_GRID_CHOICES];
    const size_t n = jig_grid_choices(aspect, min_pieces, max_pieces, out, JW_MAX_GRID_CHOICES);
    for (size_t i = 0; i < n; i++) {
        grid_data[2 * i] = out[i].rows;
        grid_data[2 * i + 1] = out[i].cols;
    }
    return (uint32_t)n;
}

const uint32_t *jw_grid_choice_data(void)
{
    return grid_data;
}

uint32_t jw_piece_count(const JwGame *g) { return g->state->n_pieces; }
double jw_cell_w(const JwGame *g) { return g->puzzle->cell_w; }
double jw_cell_h(const JwGame *g) { return g->puzzle->cell_h; }
uint32_t jw_groups(const JwGame *g) { return g->state->n_groups; }
int jw_solved(const JwGame *g) { return jig_state_solved(g->state) ? 1 : 0; }

int jw_scatter(JwGame *g, uint32_t seed, double x, double y, double w, double h)
{
    if (!jig_state_scatter(g->state, seed, (Rect){x, y, w, h}))
        return 0;
    g->order_dirty = true;
    return 1;
}

const double *jw_outline(JwGame *g, uint32_t piece)
{
    if (piece >= g->state->n_pieces)
        return nullptr;
    Bezier o[JIG_OUTLINE_SEGS];
    jig_piece_outline(g->puzzle, piece / g->puzzle->cols, piece % g->puzzle->cols, o);
    double *d = g->outline;
    for (size_t s = 0; s < JIG_OUTLINE_SEGS; s++)
        for (int k = 0; k < 4; k++) {
            *d++ = o[s].p[k].x;
            *d++ = o[s].p[k].y;
        }
    return g->outline;
}

const double *jw_bounds(JwGame *g, uint32_t piece)
{
    if (piece >= g->state->n_pieces)
        return nullptr;
    const JigBounds *b = &g->state->bounds[piece];
    g->bounds[0] = b->x0;
    g->bounds[1] = b->y0;
    g->bounds[2] = b->x1;
    g->bounds[3] = b->y1;
    return g->bounds;
}

const double *jw_offsets(JwGame *g)
{
    for (uint32_t i = 0; i < g->state->n_pieces; i++) {
        const Vec2 o = jig_state_offset(g->state, i);
        g->offsets[2 * (size_t)i] = o.x;
        g->offsets[2 * (size_t)i + 1] = o.y;
    }
    return g->offsets;
}

const uint32_t *jw_draw_order(JwGame *g)
{
    if (g->order_dirty) {
        if (!jig_state_draw_order(g->state, g->order))
            return nullptr;
        g->order_dirty = false;
    }
    return g->order;
}

int32_t jw_pick(JwGame *g, double x, double y)
{
    const uint32_t p = jig_pick(g->state, (Vec2){x, y});
    return p == JIG_NO_PIECE ? -1 : (int32_t)p;
}

void jw_raise(JwGame *g, uint32_t piece)
{
    if (piece >= g->state->n_pieces)
        return;
    jig_state_raise(g->state, piece);
    g->order_dirty = true;
}

void jw_move(JwGame *g, uint32_t piece, double dx, double dy)
{
    if (piece >= g->state->n_pieces || !isfinite(dx) || !isfinite(dy))
        return;
    jig_state_move_group(g->state, piece, (Vec2){dx, dy});
}

uint32_t jw_drop(JwGame *g, uint32_t piece, double tol)
{
    if (piece >= g->state->n_pieces)
        return 0;
    const uint32_t merges = jig_state_drop(g->state, piece, tol);
    if (merges > 0)
        g->order_dirty = true; // a merged group takes the higher z
    return merges;
}
