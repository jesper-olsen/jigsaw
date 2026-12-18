// cut.c - validate a jigsaw cut and dump it as SVG.
//
//   cc -std=c2x -O2 -Wall -Wextra -o cut cut.c jigsaw.c -lm
//   ./cut ROWS COLS SEED [WIDTH HEIGHT] [classic|irregular] > cut.svg
//
// SVG goes to stdout, check results to stderr. Exit status 1 if a check failed
// (the SVG is still written so you can see what went wrong).
//
// Checks, for every piece:
//   closed - each outline segment starts exactly where the previous one ends
//   simple - the flattened outline does not cross itself
// and for the whole puzzle:
//   area   - piece areas sum to width * height (no gaps, no overlaps)

#include "jigsaw.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static constexpr int FLATTEN_STEPS = 12; // per Bezier; edges are made of short ones
static constexpr size_t POLY_MAX = JIG_OUTLINE_SEGS * FLATTEN_STEPS;
static constexpr int MAX_REPORTED = 10;

static size_t flatten(const Bezier seg[static JIG_OUTLINE_SEGS], Vec2 out[static POLY_MAX])
{
    size_t n = 0;
    for (size_t s = 0; s < JIG_OUTLINE_SEGS; s++) {
        const Vec2 *q = seg[s].p;
        for (int k = 0; k < FLATTEN_STEPS; k++) { // end point belongs to next segment
            const double t = (double)k / FLATTEN_STEPS, m = 1.0 - t;
            const double b0 = m * m * m, b1 = 3 * m * m * t, b2 = 3 * m * t * t, b3 = t * t * t;
            out[n++] = (Vec2){b0 * q[0].x + b1 * q[1].x + b2 * q[2].x + b3 * q[3].x,
                              b0 * q[0].y + b1 * q[1].y + b2 * q[2].y + b3 * q[3].y};
        }
    }
    return n;
}

static double area(const Vec2 *v, size_t n) // shoelace; > 0 for clockwise on screen
{
    double s = 0;
    for (size_t i = 0; i < n; i++) {
        const Vec2 a = v[i], b = v[(i + 1) % n];
        s += a.x * b.y - b.x * a.y;
    }
    return 0.5 * s;
}

static double cross(Vec2 o, Vec2 a, Vec2 b)
{
    return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x);
}

static bool crosses(Vec2 a, Vec2 b, Vec2 c, Vec2 d) // proper crossing only
{
    return cross(a, b, c) * cross(a, b, d) < 0 && cross(c, d, a) * cross(c, d, b) < 0;
}

static bool is_simple(const Vec2 *v, size_t n)
{
    for (size_t i = 0; i < n; i++)
        for (size_t j = i + 2; j < n; j++) {
            if (i == 0 && j == n - 1)
                continue; // adjacent across the wrap-around
            if (crosses(v[i], v[(i + 1) % n], v[j], v[(j + 1) % n]))
                return false;
        }
    return true;
}

static bool is_closed(const Bezier *o, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        const Vec2 end = o[i].p[3], next = o[(i + 1) % n].p[0];
        if (end.x != next.x || end.y != next.y)
            return false;
    }
    return true;
}

static int check(const Puzzle *p)
{
    int failures = 0, reported = 0;
    double total = 0;
    Bezier outline[JIG_OUTLINE_SEGS];
    Vec2 poly[POLY_MAX];

    for (uint32_t r = 0; r < p->rows; r++)
        for (uint32_t c = 0; c < p->cols; c++) {
            const size_t ns = jig_piece_outline(p, r, c, outline);
            const size_t np = flatten(outline, poly);
            const double a = area(poly, np);
            total += a;

            const char *what = nullptr;
            if (ns != JIG_OUTLINE_SEGS || !is_closed(outline, ns))
                what = "outline not closed";
            else if (!(a > 0))
                what = "non-positive area";
            else if (!is_simple(poly, np))
                what = "self-intersecting";

            if (what) {
                failures++;
                if (reported++ < MAX_REPORTED)
                    fprintf(stderr, "FAIL piece (%u,%u): %s\n", r, c, what);
            }
        }

    const double want = p->width * p->height;
    const double err = fabs(total - want) / want;
    if (err > 1e-9) {
        failures++;
        fprintf(stderr, "FAIL area: sum %.9f, want %.9f (rel err %.2e)\n", total, want, err);
    }
    fprintf(stderr, "%u x %u = %u pieces, %s, seed %llu: %s (area rel err %.1e)\n", p->rows,
            p->cols, p->rows * p->cols,
            p->style.shape == JIG_SHAPE_CLASSIC ? "classic" : "irregular",
            (unsigned long long)p->seed, failures ? "FAILED" : "ok", err);
    return failures;
}

static void write_svg(FILE *f, const Puzzle *p)
{
    const double big = fmax(p->width, p->height);
    const double m = 0.01 * big;
    fprintf(f,
            "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"%.3f %.3f %.3f %.3f\" "
            "width=\"%.0f\" height=\"%.0f\">\n",
            -m, -m, p->width + 2 * m, p->height + 2 * m, p->width, p->height);
    fprintf(f, "<g stroke=\"#222\" stroke-width=\"%.3f\" stroke-linejoin=\"round\">\n",
            0.002 * big);

    Bezier o[JIG_OUTLINE_SEGS];
    for (uint32_t r = 0; r < p->rows; r++)
        for (uint32_t c = 0; c < p->cols; c++) {
            const size_t n = jig_piece_outline(p, r, c, o);
            const int hue = (int)fmod((double)(r * p->cols + c) * 137.508, 360.0);
            fprintf(f, "<path fill=\"hsl(%d,55%%,80%%)\" d=\"M%.3f %.3f", hue, o[0].p[0].x,
                    o[0].p[0].y);
            for (size_t i = 0; i < n; i++)
                fprintf(f, " C%.3f %.3f %.3f %.3f %.3f %.3f", o[i].p[1].x, o[i].p[1].y,
                        o[i].p[2].x, o[i].p[2].y, o[i].p[3].x, o[i].p[3].y);
            fputs("Z\"/>\n", f);
        }
    fputs("</g>\n</svg>\n", f);
}

static bool parse_u64(const char *s, uint64_t *out)
{
    char *end;
    errno = 0;
    const unsigned long long v = strtoull(s, &end, 10);
    if (errno || end == s || *end || s[0] == '-')
        return false;
    *out = v;
    return true;
}

static bool parse_pos(const char *s, double *out)
{
    char *end;
    errno = 0;
    const double v = strtod(s, &end);
    if (errno || end == s || *end || !isfinite(v) || !(v > 0))
        return false;
    *out = v;
    return true;
}

int main(int argc, char **argv)
{
    uint64_t rows, cols, seed;
    double w = 800, h = 600;
    JigStyle style = JIG_STYLE_DEFAULT;

    // ROWS COLS SEED, then optionally WIDTH HEIGHT, then optionally a shape name.
    const bool has_size = argc == 6 || argc == 7;
    const bool has_shape = argc == 5 || argc == 7;
    bool ok = argc >= 4 && argc <= 7 && parse_u64(argv[1], &rows) && parse_u64(argv[2], &cols) &&
              parse_u64(argv[3], &seed) && rows <= UINT32_MAX && cols <= UINT32_MAX;
    if (ok && has_size)
        ok = parse_pos(argv[4], &w) && parse_pos(argv[5], &h);
    if (ok && has_shape) {
        const char *name = argv[argc - 1];
        if (!strcmp(name, "classic"))
            style = JIG_STYLE_CLASSIC;
        else if (strcmp(name, "irregular"))
            ok = false;
    }
    if (!ok) {
        fprintf(stderr, "usage: %s ROWS COLS SEED [WIDTH HEIGHT] [classic|irregular] > cut.svg\n", argv[0]);
        return 2;
    }

    Puzzle *p = jig_create((uint32_t)rows, (uint32_t)cols, w, h, seed, style);
    if (!p) {
        fprintf(stderr, "invalid parameters (rows/cols must be 1..%u)\n", JIG_MAX_DIM);
        return 2;
    }

    const int failures = check(p);
    write_svg(stdout, p);
    jig_destroy(p);
    return failures ? 1 : 0;
}
