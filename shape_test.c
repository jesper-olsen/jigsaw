// shape_test.c - what the piece shapes are, and that they stay valid.
//
//   cc -std=c2x -O2 -Wall -Wextra -o shape_test shape_test.c jigsaw.c -lm
//   ./shape_test        (exit status 0 = all passed)
//
// Spec tests look at single edges: smooth joins, and for the classic shape the exact
// proportions with variation switched off and the measured statistics with it on.
// The sweep cuts whole puzzles over the allowed parameter ranges and checks every
// piece for self-crossing and that the areas still add up.

#include "jigsaw.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks = 0, failures = 0;

#define CHECK(cond)                                                                    \
    do {                                                                               \
        checks++;                                                                      \
        if (!(cond)) {                                                                 \
            if (++failures <= 10)                                                      \
                fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
        }                                                                              \
    } while (0)

static bool near(double a, double b, double tol)
{
    return fabs(a - b) <= tol;
}

static Vec2 bez(const Bezier *b, double t)
{
    const double m = 1.0 - t;
    const double b0 = m * m * m, b1 = 3 * m * m * t, b2 = 3 * m * t * t, b3 = t * t * t;
    return (Vec2){b0 * b->p[0].x + b1 * b->p[1].x + b2 * b->p[2].x + b3 * b->p[3].x,
                  b0 * b->p[0].y + b1 * b->p[1].y + b2 * b->p[2].y + b3 * b->p[3].y};
}

// Segment layout of a classic edge: 0 shoulder, 1 fillet, 2 flare to the widest point of the
// head, 3 and 4 the head (cut at the apex), 5..7 the mirror image of 2..0.
// An irregular edge is 2 + 4 + 2 pieces of its three curves, its knob apex at the end of 3.
enum { SEG_SHOULDER = 0, SEG_FILLET = 1, SEG_FLARE = 2, SEG_HEAD_L = 3, SEG_HEAD_R = 4 };

// An edge in its own frame, in units of `unit` (the shorter cell side): x along the edge, y
// across it, signs chosen so that the knob points to +y whatever the tab/blank side.
typedef struct {
    Vec2 a, dir, nrm;
    double unit, flip, len; // len in units
} View;

static View view_of(const Edge *e, double unit)
{
    const Vec2 a = e->seg[0].p[0], b = e->seg[JIG_EDGE_SEGS - 1].p[3];
    const double len = hypot(b.x - a.x, b.y - a.y);
    const Vec2 dir = {(b.x - a.x) / len, (b.y - a.y) / len};
    View v = {a, dir, {-dir.y, dir.x}, unit, 1.0, len / unit};
    const Vec2 apex = e->seg[SEG_HEAD_L].p[3];
    v.flip = ((apex.x - a.x) * v.nrm.x + (apex.y - a.y) * v.nrm.y) < 0 ? -1.0 : 1.0;
    return v;
}

static Vec2 local(const View *v, Vec2 p)
{
    const double dx = p.x - v->a.x, dy = p.y - v->a.y;
    return (Vec2){(dx * v->dir.x + dy * v->dir.y) / v->unit, v->flip * (dx * v->nrm.x + dy * v->nrm.y) / v->unit};
}

// ---------------------------------------------------------------------------
// Joins are smooth: consecutive segments meet, with tangents pointing the same way

static void check_smooth(const Edge *e)
{
    for (size_t i = 0; i + 1 < JIG_EDGE_SEGS; i++) {
        const Vec2 in = {e->seg[i].p[3].x - e->seg[i].p[2].x, e->seg[i].p[3].y - e->seg[i].p[2].y};
        const Vec2 out = {e->seg[i + 1].p[1].x - e->seg[i + 1].p[0].x,
                          e->seg[i + 1].p[1].y - e->seg[i + 1].p[0].y};
        const double li = hypot(in.x, in.y), lo = hypot(out.x, out.y);
        CHECK(li > 0 && lo > 0);
        CHECK(fabs(in.x * out.y - in.y * out.x) <= 1e-9 * li * lo); // parallel...
        CHECK(in.x * out.x + in.y * out.y > 0);                      // ...and not reversed
        CHECK(e->seg[i].p[3].x == e->seg[i + 1].p[0].x && e->seg[i].p[3].y == e->seg[i + 1].p[0].y);
    }
}

static void test_smooth_joins(void)
{
    const JigStyle styles[] = {JIG_STYLE_DEFAULT, JIG_STYLE_CLASSIC};
    for (size_t k = 0; k < 2; k++)
        for (uint64_t seed = 1; seed <= 5; seed++) {
            Puzzle *p = jig_create(4, 5, 500, 400, seed, styles[k]);
            for (uint32_t r = 0; r <= p->rows; r++)
                for (uint32_t c = 0; c < p->cols; c++)
                    check_smooth(jig_h_edge(p, r, c));
            for (uint32_t r = 0; r < p->rows; r++)
                for (uint32_t c = 0; c <= p->cols; c++)
                    check_smooth(jig_v_edge(p, r, c));
            jig_destroy(p);
        }
}

// ---------------------------------------------------------------------------
// Classic with variation off: exact proportions

static constexpr int SAMPLES = 40; // per segment

static size_t sample_edge(const Edge *e, const View *v, Vec2 *out)
{
    size_t n = 0;
    for (size_t s = 0; s < JIG_EDGE_SEGS; s++)
        for (int k = 0; k <= SAMPLES; k++)
            out[n++] = local(v, bez(&e->seg[s], (double)k / SAMPLES));
    return n;
}

static double dist_to_polyline(Vec2 q, const Vec2 *p, size_t n)
{
    double best = INFINITY;
    for (size_t i = 0; i + 1 < n; i++) {
        const double ex = p[i + 1].x - p[i].x, ey = p[i + 1].y - p[i].y, l2 = ex * ex + ey * ey;
        double t = l2 > 0 ? ((q.x - p[i].x) * ex + (q.y - p[i].y) * ey) / l2 : 0;
        t = t < 0 ? 0 : (t > 1 ? 1 : t);
        best = fmin(best, hypot(q.x - (p[i].x + t * ex), q.y - (p[i].y + t * ey)));
    }
    return best;
}

static void test_classic_exact(void)
{
    static const struct {
        uint32_t rows, cols;
        double w, h, tab;
    } cfg[] = {{4, 5, 500, 400, 0.20}, {4, 5, 500, 400, 0.15}, {4, 5, 500, 400, 0.10},
               {3, 9, 1206, 300, 0.20}, {9, 3, 300, 1206, 0.18}};

    for (size_t k = 0; k < sizeof cfg / sizeof *cfg; k++) {
        JigStyle st = JIG_STYLE_CLASSIC;
        st.tab = cfg[k].tab;
        st.jitter = 0.0; // identical knobs, level shoulders
        Puzzle *p = jig_create(cfg[k].rows, cfg[k].cols, cfg[k].w, cfg[k].h, 3, st);
        const double unit = fmin(p->cell_w, p->cell_h), s = cfg[k].tab / 0.20;
        Vec2 first[JIG_EDGE_SEGS * (SAMPLES + 1)];
        bool have_first = false;

        for (uint32_t r = 1; r < p->rows; r++)
            for (uint32_t c = 0; c < p->cols; c++) {
                const Edge *e = jig_h_edge(p, r, c);
                const View v = view_of(e, unit);
                const double tol = 1e-9;

                // The measured proportions (cell sides), scaled by tab / 0.20.
                const Vec2 apex = local(&v, e->seg[SEG_HEAD_L].p[3]);
                CHECK(near(apex.y, 0.27 * s, tol) && near(apex.x, 0.5 * v.len, tol));
                const Vec2 wl = local(&v, e->seg[SEG_FLARE].p[3]), wr = local(&v, e->seg[5].p[0]);
                CHECK(near(wr.x - wl.x, 0.32 * s, tol) && near(wl.y, 0.18 * s, tol) && near(wr.y, 0.18 * s, tol));
                const Vec2 nl = local(&v, e->seg[SEG_FILLET].p[3]), nr = local(&v, e->seg[6].p[0]);
                CHECK(near(nr.x - nl.x, 0.23 * s, tol) && near(nl.y, 0.08 * s, tol) && near(nr.y, 0.08 * s, tol));
                const Vec2 sl = local(&v, e->seg[SEG_SHOULDER].p[3]), sr = local(&v, e->seg[7].p[0]);
                CHECK(near(sl.y, 0.0, tol) && near(sr.y, 0.0, tol));
                CHECK(near(sl.x, 0.5 * v.len - 0.205 * s, tol) && near(sr.x, 0.5 * v.len + 0.205 * s, tol));

                // The shoulders are straight along the baseline; the head is wider than the neck.
                for (int q = 0; q <= SAMPLES; q++) {
                    CHECK(near(local(&v, bez(&e->seg[SEG_SHOULDER], (double)q / SAMPLES)).y, 0.0, tol));
                    CHECK(near(local(&v, bez(&e->seg[7], (double)q / SAMPLES)).y, 0.0, tol));
                }
                CHECK(nr.x - nl.x < wr.x - wl.x);

                // Mirror symmetry about the middle of the edge.
                Vec2 pts[JIG_EDGE_SEGS * (SAMPLES + 1)];
                const size_t n = sample_edge(e, &v, pts);
                double worst = 0;
                for (size_t i = 0; i < n; i++)
                    worst = fmax(worst, dist_to_polyline((Vec2){v.len - pts[i].x, pts[i].y}, pts, n));
                CHECK(worst < 1e-3);

                // Every knob is the same: tab or blank is the only difference.
                if (!have_first && fabs(v.len - 1.0) < 1e-9) {
                    memcpy(first, pts, n * sizeof *pts);
                    have_first = true;
                } else if (have_first && fabs(v.len - 1.0) < 1e-9) {
                    bool same = true;
                    for (size_t i = 0; i < n; i++)
                        same &= near(first[i].x, pts[i].x, tol) && near(first[i].y, pts[i].y, tol);
                    CHECK(same);
                }
            }
        jig_destroy(p);
    }
}

// ---------------------------------------------------------------------------
// Classic with the default variation: the statistics measured on the reference

static void stats(const double *v, size_t n, double *mean, double *sd)
{
    double s = 0, q = 0;
    for (size_t i = 0; i < n; i++)
        s += v[i];
    *mean = s / (double)n;
    for (size_t i = 0; i < n; i++)
        q += (v[i] - *mean) * (v[i] - *mean);
    *sd = sqrt(q / (double)n);
}

static void test_classic_statistics(void)
{
    Puzzle *p = jig_create(40, 40, 4000, 4000, 11, JIG_STYLE_CLASSIC);
    const double unit = p->cell_w;
    const size_t cap = 2 * 39 * 40;
    double *tip = malloc(cap * sizeof *tip), *head = malloc(cap * sizeof *head), *shift = malloc(cap * sizeof *shift);
    double *level = malloc(cap * sizeof *level), *slope = malloc(cap * sizeof *slope);
    size_t n = 0;

    for (uint32_t r = 1; r < p->rows; r++)
        for (uint32_t c = 0; c < p->cols; c++) {
            const Edge *e = jig_h_edge(p, r, c);
            const View v = view_of(e, unit);
            const Vec2 apex = local(&v, e->seg[SEG_HEAD_L].p[3]);
            const Vec2 wl = local(&v, e->seg[SEG_FLARE].p[3]), wr = local(&v, e->seg[5].p[0]);
            const Vec2 sl = local(&v, e->seg[SEG_SHOULDER].p[3]);
            const Vec2 in = {e->seg[0].p[3].x - e->seg[0].p[2].x, e->seg[0].p[3].y - e->seg[0].p[2].y};
            tip[n] = apex.y - 0.5 * (sl.y + local(&v, e->seg[7].p[0]).y); // above the knob level
            head[n] = wr.x - wl.x;
            shift[n] = apex.x - 0.5 * v.len;
            level[n] = sl.y;
            slope[n] = v.flip * (in.x * v.nrm.x + in.y * v.nrm.y) / (in.x * v.dir.x + in.y * v.dir.y);
            n++;
        }
    double m, sd;
    // Uniform variation of half-width a has standard deviation a / sqrt(3).
    stats(tip, n, &m, &sd);
    CHECK(near(m, 0.27, 0.003) && sd > 0.0125 && sd < 0.0190);            // +-10% of 0.27
    stats(head, n, &m, &sd);
    CHECK(near(m, 0.32, 0.003) && sd > 0.0145 && sd < 0.0225);            // +-10% of 0.32
    stats(shift, n, &m, &sd);
    CHECK(near(m, 0.0, 0.002) && sd > 0.017 && sd < 0.0235);              // +-0.035
    stats(level, n, &m, &sd);
    CHECK(near(m, 0.0, 0.003) && sd > 0.036 && sd < 0.045);               // +-0.07
    stats(slope, n, &m, &sd);
    CHECK(near(m, 0.0, 0.012) && sd > 0.11 && sd < 0.145);                // +-0.22 (flat part of the ramp)
    free(tip); free(head); free(shift); free(level); free(slope);
    jig_destroy(p);
}

// ---------------------------------------------------------------------------
// Sweep: every piece stays a simple closed curve and the pieces still tile

static constexpr int POLY_STEPS = 8;
static constexpr size_t POLY_MAX = JIG_OUTLINE_SEGS * POLY_STEPS;

static double polygon_area(const Vec2 *v, size_t n)
{
    double s = 0;
    for (size_t i = 0; i < n; i++)
        s += v[i].x * v[(i + 1) % n].y - v[(i + 1) % n].x * v[i].y;
    return 0.5 * s;
}

static double cross(Vec2 o, Vec2 a, Vec2 b)
{
    return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x);
}

static bool simple(const Vec2 *v, size_t n)
{
    for (size_t i = 0; i < n; i++)
        for (size_t j = i + 2; j < n; j++) {
            if (i == 0 && j == n - 1)
                continue;
            const Vec2 a = v[i], b = v[(i + 1) % n], c = v[j], d = v[(j + 1) % n];
            if (cross(a, b, c) * cross(a, b, d) < 0 && cross(c, d, a) * cross(c, d, b) < 0)
                return false;
        }
    return true;
}

static void sweep_one(JigStyle st, uint32_t rows, uint32_t cols, double w, double h, uint64_t seed)
{
    static Vec2 poly[POLY_MAX];
    Bezier o[JIG_OUTLINE_SEGS];
    Puzzle *p = jig_create(rows, cols, w, h, seed, st);
    CHECK(p != nullptr);
    if (!p)
        return;
    double total = 0;
    bool all_simple = true, all_positive = true;
    for (uint32_t r = 0; r < p->rows; r++)
        for (uint32_t c = 0; c < p->cols; c++) {
            jig_piece_outline(p, r, c, o);
            size_t n = 0;
            for (size_t s = 0; s < JIG_OUTLINE_SEGS; s++)
                for (int k = 0; k < POLY_STEPS; k++)
                    poly[n++] = bez(&o[s], (double)k / POLY_STEPS);
            const double a = polygon_area(poly, n);
            total += a;
            all_positive &= a > 0;
            all_simple &= simple(poly, n);
        }
    CHECK(all_simple);
    CHECK(all_positive);
    CHECK(fabs(total - p->width * p->height) <= 1e-9 * p->width * p->height);
    jig_destroy(p);
}

static void test_sweep(void)
{
    static const struct {
        uint32_t rows, cols;
        double w, h;
    } grids[] = {{6, 9, 900, 600},   // square cells
                 {6, 9, 1206, 600},  // cells 1.34 : 1, the widest the grid chooser allows
                 {6, 9, 675, 600},   // cells 0.75 : 1, the narrowest
                 {3, 20, 2000, 300}, {20, 3, 300, 2000}, {2, 2, 200, 200}, {1, 5, 500, 100}};

    // Irregular: the whole tab range, at the largest jitter jig_create accepts for each.
    static const double itabs[] = {0.05, 0.10, 0.15, 0.20, 0.25};
    for (size_t g = 0; g < sizeof grids / sizeof *grids; g++)
        for (size_t t = 0; t < sizeof itabs / sizeof *itabs; t++)
            for (uint64_t seed = 1; seed <= 6; seed++) {
                JigStyle st = JIG_STYLE_DEFAULT;
                st.tab = itabs[t];
                st.jitter = itabs[t] > 0.20 ? 0.04 : 0.08;
                sweep_one(st, grids[g].rows, grids[g].cols, grids[g].w, grids[g].h, seed);
            }

    // Classic: tab 0.10 .. 0.20, from no variation to the largest accepted.
    static const double ctabs[] = {0.10, 0.15, 0.20};
    static const double cjits[] = {0.0, 0.02, 0.04, JIG_CLASSIC_MAX_JITTER};
    for (size_t g = 0; g < sizeof grids / sizeof *grids; g++)
        for (size_t t = 0; t < sizeof ctabs / sizeof *ctabs; t++)
            for (size_t j = 0; j < sizeof cjits / sizeof *cjits; j++)
                for (uint64_t seed = 1; seed <= 12; seed++) {
                    JigStyle st = JIG_STYLE_CLASSIC;
                    st.tab = ctabs[t];
                    st.jitter = cjits[j];
                    sweep_one(st, grids[g].rows, grids[g].cols, grids[g].w, grids[g].h, seed);
                }
}

// ---------------------------------------------------------------------------

static bool same_edges(const Puzzle *a, const Puzzle *b)
{
    for (uint32_t r = 1; r < a->rows; r++)
        for (uint32_t c = 0; c < a->cols; c++) {
            const Edge *ea = jig_h_edge(a, r, c), *eb = jig_h_edge(b, r, c);
            for (size_t s = 0; s < JIG_EDGE_SEGS; s++)
                for (int k = 0; k < 4; k++)
                    if (ea->seg[s].p[k].x != eb->seg[s].p[k].x || ea->seg[s].p[k].y != eb->seg[s].p[k].y)
                        return false;
        }
    return true;
}

static void test_api(void)
{
    CHECK(JIG_STYLE_DEFAULT.shape == JIG_SHAPE_IRREGULAR && JIG_STYLE_CLASSIC.shape == JIG_SHAPE_CLASSIC);
    JigStyle bad = JIG_STYLE_CLASSIC;
    bad.shape = (JigShape)7;
    CHECK(jig_create(3, 3, 300, 300, 1, bad) == nullptr);

    // Parameter limits: beyond them knobs fold over or collide.
    struct { JigShape shape; double tab, jitter; bool ok; } lim[] = {
        {JIG_SHAPE_IRREGULAR, 0.20, 0.08, true},  {JIG_SHAPE_IRREGULAR, 0.20, 0.09, false},
        {JIG_SHAPE_IRREGULAR, 0.05, 0.08, true},  {JIG_SHAPE_IRREGULAR, 0.05, 0.10, false},
        {JIG_SHAPE_IRREGULAR, 0.25, 0.04, true},  {JIG_SHAPE_IRREGULAR, 0.25, 0.05, false},
        {JIG_SHAPE_IRREGULAR, 0.21, 0.05, false}, {JIG_SHAPE_IRREGULAR, 0.20, -0.01, false},
        {JIG_SHAPE_CLASSIC, 0.20, 0.04, true},    {JIG_SHAPE_CLASSIC, 0.20, 0.0, true},
        {JIG_SHAPE_CLASSIC, 0.20, 0.045, true},   {JIG_SHAPE_CLASSIC, 0.20, 0.05, false},
        {JIG_SHAPE_CLASSIC, 0.10, 0.04, true},    {JIG_SHAPE_CLASSIC, 0.09, 0.0, false},
        {JIG_SHAPE_CLASSIC, 0.21, 0.0, false},    {JIG_SHAPE_CLASSIC, 0.25, 0.0, false},
        {JIG_SHAPE_CLASSIC, 0.20, -0.01, false}};
    for (size_t i = 0; i < sizeof lim / sizeof *lim; i++) {
        const JigStyle st = {.tab = lim[i].tab, .jitter = lim[i].jitter, .shape = lim[i].shape};
        Puzzle *q = jig_create(3, 3, 300, 300, 1, st);
        CHECK((q != nullptr) == lim[i].ok);
        jig_destroy(q);
    }

    // Same arguments, same cut; the shape and the variation change the cut.
    Puzzle *a = jig_create(4, 4, 400, 400, 9, JIG_STYLE_CLASSIC), *b = jig_create(4, 4, 400, 400, 9, JIG_STYLE_CLASSIC);
    JigStyle calm = JIG_STYLE_CLASSIC;
    calm.jitter = 0.0;
    Puzzle *c = jig_create(4, 4, 400, 400, 9, calm), *d = jig_create(4, 4, 400, 400, 9, JIG_STYLE_DEFAULT);
    CHECK(same_edges(a, b));
    CHECK(!same_edges(a, c));
    CHECK(!same_edges(a, d));
    jig_destroy(a); jig_destroy(b); jig_destroy(c); jig_destroy(d);

    // Border edges are straight in both shapes.
    const JigStyle both[] = {JIG_STYLE_DEFAULT, JIG_STYLE_CLASSIC};
    for (size_t k = 0; k < 2; k++) {
        Puzzle *p = jig_create(3, 4, 400, 300, 2, both[k]);
        bool straight = true;
        for (uint32_t col = 0; col < p->cols; col++) {
            const Edge *top = jig_h_edge(p, 0, col), *bottom = jig_h_edge(p, p->rows, col);
            for (size_t s = 0; s < JIG_EDGE_SEGS; s++)
                for (int q = 0; q < 4; q++)
                    straight &= top->seg[s].p[q].y == 0.0 && bottom->seg[s].p[q].y == p->height;
        }
        CHECK(straight);
        jig_destroy(p);
    }
}

int main(void)
{
    test_smooth_joins();
    test_classic_exact();
    test_classic_statistics();
    test_sweep();
    test_api();

    fprintf(stderr, "%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
