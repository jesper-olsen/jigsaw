// jigsaw.c - see jigsaw.h

#include "jigsaw.h"

#include "jig_rng.h"

#include <math.h>
#include <stdlib.h>

// ---------------------------------------------------------------------------
// Edge generation

static Vec2 lerp(Vec2 a, Vec2 b, double t)
{
    return (Vec2){a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
}

static Bezier straight(Vec2 a, Vec2 b)
{
    return (Bezier){.p = {a, lerp(a, b, 1.0 / 3.0), lerp(a, b, 2.0 / 3.0), b}};
}

// A cubic cut at t = 1/2 (de Casteljau): the two halves trace exactly the same curve.
static void split_half(const Bezier *b, Bezier *first, Bezier *second)
{
    const Vec2 p01 = lerp(b->p[0], b->p[1], 0.5);
    const Vec2 p12 = lerp(b->p[1], b->p[2], 0.5);
    const Vec2 p23 = lerp(b->p[2], b->p[3], 0.5);
    const Vec2 p012 = lerp(p01, p12, 0.5);
    const Vec2 p123 = lerp(p12, p23, 0.5);
    const Vec2 mid = lerp(p012, p123, 0.5);
    *first = (Bezier){.p = {b->p[0], p01, p012, mid}};
    *second = (Bezier){.p = {mid, p123, p23, b->p[3]}};
}

static Bezier reverse_bezier(Bezier b)
{
    return (Bezier){.p = {b.p[3], b.p[2], b.p[1], b.p[0]}};
}

static_assert(JIG_EDGE_SEGS == 8, "the edge generators below lay out exactly 8 segments");

// Border edge: collinear segments, so every edge has the same shape.
static Edge make_flat_edge(Vec2 a, Vec2 b)
{
    Vec2 q[JIG_EDGE_SEGS + 1];
    q[0] = a;
    q[JIG_EDGE_SEGS] = b;
    for (size_t i = 1; i < JIG_EDGE_SEGS; i++)
        q[i] = lerp(a, b, (double)i / (double)JIG_EDGE_SEGS);
    Edge e;
    for (size_t i = 0; i < JIG_EDGE_SEGS; i++)
        e.seg[i] = straight(q[i], q[i + 1]);
    return e;
}

// Local frame of an edge: `along` runs from a towards b, `across` is measured
// along the normal, flipped by `side` (+1/-1) to choose tab vs. blank.
typedef struct {
    Vec2 origin, dir, nrm;
    double side;
} Frame;

static Vec2 frame_pt(const Frame *f, double along, double across)
{
    const double w = f->side * across;
    return (Vec2){f->origin.x + f->dir.x * along + f->nrm.x * w,
                  f->origin.y + f->dir.y * along + f->nrm.y * w};
}

static Frame make_frame(Vec2 a, Vec2 b, double *len, JigRng *rng)
{
    *len = hypot(b.x - a.x, b.y - a.y);
    const Vec2 dir = {(b.x - a.x) / *len, (b.y - a.y) / *len};
    return (Frame){
        .origin = a,
        .dir = dir,
        .nrm = {-dir.y, dir.x},
        .side = (jig_rng_next(rng) >> 63) ? 1.0 : -1.0,
    };
}

// Irregular interior edge. All knob dimensions are in units of `unit` (the
// shorter cell side) so knobs stay round on non-square cells. Endpoints are
// copied from a and b verbatim, never recomputed. Three cubics, stored as 2 + 4 + 2
// exact pieces.
static Edge make_irregular_edge(Vec2 a, Vec2 b, double unit, JigStyle st, JigRng *rng)
{
    double len;
    const Frame f = make_frame(a, b, &len, rng);

    const double u = unit;
    const double t = 0.5 * st.tab;
    const double j = st.jitter;
    const double ja = jig_rng_uniform(rng, -j, j); // shoulder near the start
    const double jb = jig_rng_uniform(rng, -j, j); // knob shift along the edge
    const double jc = jig_rng_uniform(rng, -j, j); // knob shift across the edge
    const double jd = jig_rng_uniform(rng, -j, j); // neck lean
    const double je = jig_rng_uniform(rng, -j, j); // shoulder near the end

    const double mid = 0.5 * len;
    const Vec2 p1 = frame_pt(&f, 0.2 * len, u * ja);
    const Vec2 p2 = frame_pt(&f, mid + u * (jb + jd), u * (-t + jc));
    const Vec2 p3 = frame_pt(&f, mid + u * (-t + jb), u * (t + jc));
    const Vec2 p4 = frame_pt(&f, mid + u * (-2 * t + jb - jd), u * (3 * t + jc));
    const Vec2 p5 = frame_pt(&f, mid + u * (2 * t + jb - jd), u * (3 * t + jc));
    const Vec2 p6 = frame_pt(&f, mid + u * (t + jb), u * (t + jc));
    const Vec2 p7 = p2;
    const Vec2 p8 = frame_pt(&f, 0.8 * len, u * je);

    const Bezier whole[3] = {
        {.p = {a, p1, p2, p3}},
        {.p = {p3, p4, p5, p6}},
        {.p = {p6, p7, p8, b}},
    };
    Edge e;
    Bezier knob[2];
    split_half(&whole[0], &e.seg[0], &e.seg[1]);
    split_half(&whole[1], &knob[0], &knob[1]); // the knob curve in quarters
    split_half(&knob[0], &e.seg[2], &e.seg[3]);
    split_half(&knob[1], &e.seg[4], &e.seg[5]);
    split_half(&whole[2], &e.seg[6], &e.seg[7]);
    return e;
}

// Classic interior edge. Measured on a reference screenshot of a classic puzzle
// (25 pieces, ~50 knobs); lengths are in units of the cell side, `tab` / 0.20 and
// `jitter` / 0.04 scale the size and the variation (both 1 = as measured):
//
//   knob   tip 0.27 above the shoulders; head 0.32 wide, flat-topped, widest 0.09
//          below the tip; neck 0.23 wide, 0.08 up; broad fillets into the shoulders
//   varies knob size +-10%, position along the edge +-0.035, shoulder heights
//          +-0.07, how the edge leaves each corner (+-0.05) and arrives at the knob
//          (slope +-0.22) - this is what makes the edges bow and slope
//
// Eight cubics: shoulder, fillet, neck-to-head flare (left), the head in two halves,
// and the mirror image. Every join except the two corners has matching tangents.
static Bezier to_board(const Frame *f, double unit, const Bezier *c)
{
    Bezier out;
    for (int i = 0; i < 4; i++)
        out.p[i] = frame_pt(f, c->p[i].x * unit, c->p[i].y * unit);
    return out;
}

static Edge make_classic_edge(Vec2 a, Vec2 b, double unit, JigStyle st, JigRng *rng)
{
    double len;
    const Frame f = make_frame(a, b, &len, rng);

    const double s = st.tab / 0.20;     // knob scale
    const double v = st.jitter / 0.04;  // variation scale
    const double L = len / unit;        // edge length in cell sides

    // Fixed draw order: part of the seed contract.
    const double f_tip = 1.0 + jig_rng_uniform(rng, -0.10 * v, 0.10 * v);
    const double f_head = 1.0 + jig_rng_uniform(rng, -0.10 * v, 0.10 * v);
    const double f_neck = 1.0 + jig_rng_uniform(rng, -0.07 * v, 0.07 * v);
    const double shift = jig_rng_uniform(rng, -0.035 * v, 0.035 * v);
    const double lvl_l = jig_rng_uniform(rng, -0.07 * v, 0.07 * v);
    const double lvl_r = jig_rng_uniform(rng, -0.07 * v, 0.07 * v);
    const double slope_l = jig_rng_uniform(rng, -0.22 * v, 0.22 * v);
    const double tilt_l = jig_rng_uniform(rng, -0.05 * v, 0.05 * v);
    const double slope_r = jig_rng_uniform(rng, -0.22 * v, 0.22 * v);
    const double tilt_r = jig_rng_uniform(rng, -0.05 * v, 0.05 * v);

    const double tip = 0.27 * s * f_tip;
    const double hw = 0.16 * s * f_head;       // head half-width
    const double nw = 0.115 * s * f_neck;      // neck half-width
    const double bh = 0.205 * s * f_head;      // half-width where the fillets meet the shoulders
    const double hh = 0.18 * s;                // height of the widest part of the head
    const double hn = 0.08 * s;                // height of the narrowest part of the neck
    const double xk = 0.5 * L + shift;         // knob axis
    const double level[2] = {lvl_l, lvl_r};    // shoulder heights, left and right
    const double lvl_k = 0.5 * (level[0] + level[1]);
    const double slope[2] = {slope_l, slope_r}, tilt[2] = {tilt_l, tilt_r};

    Bezier cub[2][3];
    Vec2 wide[2];
    for (int h = 0; h < 2; h++) { // 0: left of the knob, 1: right
        const double sign = h == 0 ? -1.0 : 1.0, dx = h == 0 ? 1.0 : -1.0; // dx: travel towards the knob
        const Vec2 c0 = {h == 0 ? 0.0 : L, 0.0};
        const Vec2 sh = {xk + sign * bh, level[h]};
        const Vec2 nk = {xk + sign * nw, lvl_k + hn};
        const Vec2 wd = {xk + sign * hw, lvl_k + hh};
        const Vec2 d_in = {dx, dx * slope[h]}; // direction of travel where the shoulder meets the fillet
        cub[h][0] = (Bezier){.p = {c0,
                                   {c0.x + (sh.x - c0.x) * 0.40, tilt[h]},
                                   {sh.x - 0.12 * s * d_in.x, sh.y - 0.12 * s * d_in.y},
                                   sh}};
        cub[h][1] = (Bezier){.p = {sh,
                                   {sh.x + 0.05 * s * d_in.x, sh.y + 0.05 * s * d_in.y},
                                   {nk.x, nk.y - 0.045 * s},
                                   nk}};
        cub[h][2] = (Bezier){.p = {nk, {nk.x, nk.y + 0.04 * s}, {wd.x, wd.y - 0.04 * s}, wd}};
        wide[h] = wd;
    }

    // The head: one cubic with vertical tangents at both ends whose apex is `tip`
    // above the knob level, cut in two at the apex.
    const double k = 4.0 / 3.0 * (tip - hh);
    const Bezier head = {.p = {wide[0], {wide[0].x, wide[0].y + k}, {wide[1].x, wide[1].y + k}, wide[1]}};
    Bezier head_l, head_r;
    split_half(&head, &head_l, &head_r);

    const Bezier canon[JIG_EDGE_SEGS] = {
        cub[0][0], cub[0][1], cub[0][2], head_l, head_r,
        reverse_bezier(cub[1][2]), reverse_bezier(cub[1][1]), reverse_bezier(cub[1][0]),
    };
    Edge e;
    for (size_t i = 0; i < JIG_EDGE_SEGS; i++)
        e.seg[i] = to_board(&f, unit, &canon[i]);
    e.seg[0].p[0] = a;                      // endpoints verbatim
    e.seg[JIG_EDGE_SEGS - 1].p[3] = b;
    return e;
}

// ---------------------------------------------------------------------------
// Puzzle

static Vec2 grid_pt(const Puzzle *p, uint32_t r, uint32_t c)
{
    // The last row/col are pinned to the exact board size.
    return (Vec2){c == p->cols ? p->width : c * p->cell_w,
                  r == p->rows ? p->height : r * p->cell_h};
}

// Largest jitter for which pieces were never seen to cross themselves (sweeps of
// 6 grids x 24..60 seeds per setting, with margin; see shape_test.c). Past these
// limits knobs start to fold over or collide.
static double max_jitter(JigStyle st)
{
    if (st.shape == JIG_SHAPE_CLASSIC)
        return JIG_CLASSIC_MAX_JITTER;
    return st.tab > 0.20 ? 0.04 : 0.08;
}

Puzzle *jig_create(uint32_t rows, uint32_t cols, double width, double height,
                   uint64_t seed, JigStyle style)
{
    if (rows == 0 || cols == 0 || rows > JIG_MAX_DIM || cols > JIG_MAX_DIM)
        return nullptr;
    if (!isfinite(width) || !isfinite(height) || !(width > 0.0) || !(height > 0.0))
        return nullptr;
    if (!(style.tab > 0.0 && style.tab <= 0.25))
        return nullptr;
    if (style.shape != JIG_SHAPE_IRREGULAR && style.shape != JIG_SHAPE_CLASSIC)
        return nullptr;
    if (style.shape == JIG_SHAPE_CLASSIC && !(style.tab >= 0.10 && style.tab <= 0.20))
        return nullptr;
    if (!(style.jitter >= 0.0 && style.jitter <= max_jitter(style)))
        return nullptr;

    Puzzle *p = calloc(1, sizeof *p);
    if (!p)
        return nullptr;
    p->rows = rows;
    p->cols = cols;
    p->width = width;
    p->height = height;
    p->cell_w = width / cols;
    p->cell_h = height / rows;
    p->seed = seed;
    p->style = style;
    p->h = calloc((size_t)(rows + 1) * cols, sizeof(Edge));
    p->v = calloc((size_t)rows * (cols + 1), sizeof(Edge));
    if (!p->h || !p->v) {
        jig_destroy(p);
        return nullptr;
    }

    // Generation order (h-edges row-major, then v-edges row-major) is part of
    // the seed contract: changing it changes every cut.
    JigRng rng = {.state = seed};
    const double unit = fmin(p->cell_w, p->cell_h);
    Edge (*const make_edge)(Vec2, Vec2, double, JigStyle, JigRng *) =
        style.shape == JIG_SHAPE_CLASSIC ? make_classic_edge : make_irregular_edge;

    for (uint32_t r = 0; r <= rows; r++) {
        for (uint32_t c = 0; c < cols; c++) {
            const Vec2 a = grid_pt(p, r, c), b = grid_pt(p, r, c + 1);
            const bool border = (r == 0 || r == rows);
            p->h[(size_t)r * cols + c] =
                border ? make_flat_edge(a, b) : make_edge(a, b, unit, style, &rng);
        }
    }
    for (uint32_t r = 0; r < rows; r++) {
        for (uint32_t c = 0; c <= cols; c++) {
            const Vec2 a = grid_pt(p, r, c), b = grid_pt(p, r + 1, c);
            const bool border = (c == 0 || c == cols);
            p->v[(size_t)r * (cols + 1) + c] =
                border ? make_flat_edge(a, b) : make_edge(a, b, unit, style, &rng);
        }
    }
    return p;
}

void jig_destroy(Puzzle *p)
{
    if (!p)
        return;
    free(p->h);
    free(p->v);
    free(p);
}

// ---------------------------------------------------------------------------
// Piece outline

static Bezier reversed(Bezier b)
{
    return reverse_bezier(b);
}

static size_t append_edge(Bezier *out, size_t n, const Edge *e, bool backwards)
{
    for (size_t i = 0; i < JIG_EDGE_SEGS; i++)
        out[n++] = backwards ? reversed(e->seg[JIG_EDGE_SEGS - 1 - i]) : e->seg[i];
    return n;
}

size_t jig_piece_outline(const Puzzle *p, uint32_t row, uint32_t col,
                         Bezier out[static JIG_OUTLINE_SEGS])
{
    if (row >= p->rows || col >= p->cols)
        return 0;

    size_t n = 0;
    n = append_edge(out, n, jig_h_edge(p, row, col), false);     // top,    left -> right
    n = append_edge(out, n, jig_v_edge(p, row, col + 1), false); // right,  top -> bottom
    n = append_edge(out, n, jig_h_edge(p, row + 1, col), true);  // bottom, right -> left
    n = append_edge(out, n, jig_v_edge(p, row, col), true);      // left,   bottom -> top
    return n;
}

// ---------------------------------------------------------------------------
// Piece-count choices

static constexpr double CELL_ASPECT_MIN = 0.75;
static constexpr double CELL_ASPECT_MAX = 1.34;

typedef struct {
    uint32_t count, rows, cols;
    double score; // |log(cell aspect)|: 0 = square cells
} GridCand;

// Lists the candidates into dst (or just counts them when dst is null). For each
// `rows` only a window of `cols` around rows * aspect can have near-square cells;
// the window is widened by one on each side and every candidate is then tested
// with the exact predicate.
static size_t collect_grids(double aspect, uint32_t min_pieces, uint32_t max_pieces, GridCand *dst)
{
    size_t n = 0;
    for (uint32_t rows = 1; rows <= JIG_MAX_DIM; rows++) {
        const double mid = rows * aspect;
        const double lo_d = floor(mid / CELL_ASPECT_MAX) - 1.0;
        const double hi_d = ceil(mid / CELL_ASPECT_MIN) + 1.0;
        if (lo_d > (double)JIG_MAX_DIM)
            break; // mid only grows with rows: nothing fits from here on
        const uint32_t lo = lo_d < 1.0 ? 1u : (uint32_t)lo_d;
        const uint32_t hi = hi_d > (double)JIG_MAX_DIM ? JIG_MAX_DIM : (uint32_t)hi_d;
        for (uint32_t cols = lo; cols <= hi; cols++) {
            const double cell = mid / cols; // (width / cols) / (height / rows)
            if (!(cell >= CELL_ASPECT_MIN && cell <= CELL_ASPECT_MAX))
                continue;
            const uint64_t count = (uint64_t)rows * cols;
            if (count < min_pieces || count > max_pieces)
                continue;
            if (dst)
                dst[n] = (GridCand){.count = (uint32_t)count, .rows = rows, .cols = cols,
                                    .score = fabs(log(cell))};
            n++;
        }
    }
    return n;
}

static int cmp_grid(const void *pa, const void *pb)
{
    const GridCand *a = pa, *b = pb;
    if (a->count != b->count)
        return a->count < b->count ? -1 : 1;
    if (a->score != b->score)
        return a->score < b->score ? -1 : 1;
    if (a->rows != b->rows)
        return a->rows < b->rows ? -1 : 1;
    return 0;
}

size_t jig_grid_choices(double aspect, uint32_t min_pieces, uint32_t max_pieces, JigGrid *out,
                        size_t cap)
{
    if (!out || cap == 0 || !isfinite(aspect) || !(aspect > 0.0) || min_pieces == 0 ||
        min_pieces > max_pieces)
        return 0;

    const size_t total = collect_grids(aspect, min_pieces, max_pieces, nullptr);
    if (total == 0)
        return 0;
    GridCand *c = malloc(total * sizeof *c);
    if (!c)
        return 0;
    collect_grids(aspect, min_pieces, max_pieces, c);
    qsort(c, total, sizeof *c, cmp_grid);

    size_t n = 0;
    for (size_t i = 0; i < total && n < cap; i++) {
        if (i > 0 && c[i].count == c[i - 1].count)
            continue; // same count again: the squarest one came first
        out[n++] = (JigGrid){.rows = c[i].rows, .cols = c[i].cols};
    }
    free(c);
    return n;
}
