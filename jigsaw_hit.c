// jigsaw_hit.c - see jigsaw_hit.h

#include "jigsaw_hit.h"

static constexpr int FLATTEN_STEPS = 12; // per Bezier; edges are made of short ones
static constexpr size_t POLY_MAX = JIG_OUTLINE_SEGS * FLATTEN_STEPS;

static size_t flatten(const Bezier seg[static JIG_OUTLINE_SEGS], Vec2 out[static POLY_MAX])
{
    size_t n = 0;
    for (size_t s = 0; s < JIG_OUTLINE_SEGS; s++) {
        const Vec2 *q = seg[s].p;
        for (int k = 0; k < FLATTEN_STEPS; k++) { // end point belongs to the next segment
            const double t = (double)k / FLATTEN_STEPS, m = 1.0 - t;
            const double b0 = m * m * m, b1 = 3 * m * m * t, b2 = 3 * m * t * t, b3 = t * t * t;
            out[n++] = (Vec2){b0 * q[0].x + b1 * q[1].x + b2 * q[2].x + b3 * q[3].x,
                              b0 * q[0].y + b1 * q[1].y + b2 * q[2].y + b3 * q[3].y};
        }
    }
    return n;
}

bool jig_piece_contains(const Puzzle *p, uint32_t piece, Vec2 pt)
{
    if (piece >= p->rows * p->cols)
        return false;

    Bezier outline[JIG_OUTLINE_SEGS];
    Vec2 poly[POLY_MAX];
    jig_piece_outline(p, piece / p->cols, piece % p->cols, outline);
    const size_t n = flatten(outline, poly);

    // Even-odd crossing test: count edges that a ray from pt towards +x crosses.
    bool inside = false;
    for (size_t i = 0, j = n - 1; i < n; j = i++) {
        const Vec2 a = poly[i], b = poly[j];
        if ((a.y > pt.y) != (b.y > pt.y) &&
            pt.x < (b.x - a.x) * (pt.y - a.y) / (b.y - a.y) + a.x)
            inside = !inside;
    }
    return inside;
}

uint32_t jig_pick(JigState *s, Vec2 pt)
{
    uint32_t best = JIG_NO_PIECE;
    uint64_t best_z = 0;

    for (uint32_t i = 0; i < s->n_pieces; i++) {
        const uint32_t g = jig_state_find(s, i);
        if (best != JIG_NO_PIECE && s->z[g] <= best_z)
            continue; // cannot beat the current best (and ties keep the lower index)

        const Vec2 q = {pt.x - s->off[g].x, pt.y - s->off[g].y}; // into solved coordinates
        const JigBounds *b = &s->bounds[i];
        if (q.x < b->x0 || q.x > b->x1 || q.y < b->y0 || q.y > b->y1)
            continue;
        if (!jig_piece_contains(s->puzzle, i, q))
            continue;

        best = i;
        best_z = s->z[g];
    }
    return best;
}
