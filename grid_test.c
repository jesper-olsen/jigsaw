// grid_test.c - tests for jig_grid_choices.
//
//   cc -std=c2x -O2 -Wall -Wextra -o grid_test grid_test.c jigsaw.c -lm
//   ./grid_test        (exit status 0 = all passed)
//
// The oracle looks at every (rows, cols) pair up to JIG_MAX_DIM, so it also
// checks that the function's search window around rows * aspect misses nothing.

#include "jigsaw.h"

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

static constexpr size_t CAP = 4096;

static double cell_aspect(double aspect, uint32_t rows, uint32_t cols)
{
    return aspect * (double)rows / (double)cols;
}

static bool near_square(double cell)
{
    return cell >= 0.75 && cell <= 1.34;
}

// For every count in [min, max], the squarest grid, found by trying everything.
static size_t oracle(double aspect, uint32_t min, uint32_t max, JigGrid *out)
{
    size_t n = 0;
    for (uint32_t count = min; count <= max; count++) {
        bool found = false;
        JigGrid best = {0, 0};
        double best_score = 0;
        for (uint32_t rows = 1; rows <= JIG_MAX_DIM && rows <= count; rows++) {
            if (count % rows)
                continue;
            const uint32_t cols = count / rows;
            if (cols > JIG_MAX_DIM)
                continue;
            const double cell = cell_aspect(aspect, rows, cols);
            if (!near_square(cell))
                continue;
            const double score = fabs(log(cell));
            if (!found || score < best_score || (score == best_score && rows < best.rows)) {
                found = true;
                best = (JigGrid){rows, cols};
                best_score = score;
            }
        }
        if (found)
            out[n++] = best;
    }
    return n;
}

static void test_against_oracle(void)
{
    static const double aspects[] = {1.0,  1.5,   4.0 / 3, 16.0 / 9, 3.0 / 4, 2.0 / 3, 9.0 / 16,
                                     2.0,  3.0,   1.0 / 3, 0.9,      1.1,     2.39,    0.5,
                                     0.123, 7.77, 1.3333,  1.7777};
    static JigGrid got[CAP], want[CAP];
    static const struct {
        uint32_t min, max;
    } ranges[] = {{4, 300}, {1, 60}, {50, 120}, {200, 1000}};

    for (size_t a = 0; a < sizeof aspects / sizeof *aspects; a++)
        for (size_t r = 0; r < sizeof ranges / sizeof *ranges; r++) {
            const size_t ng = jig_grid_choices(aspects[a], ranges[r].min, ranges[r].max, got, CAP);
            const size_t nw = oracle(aspects[a], ranges[r].min, ranges[r].max, want);
            CHECK(ng == nw);
            bool same = ng == nw;
            for (size_t i = 0; same && i < ng; i++)
                same = got[i].rows == want[i].rows && got[i].cols == want[i].cols;
            CHECK(same);
        }
}

static void test_properties(void)
{
    static JigGrid out[CAP];
    for (double aspect = 0.2; aspect < 6.0; aspect *= 1.13) {
        const size_t n = jig_grid_choices(aspect, 4, 300, out, CAP);
        CHECK(n > 0);
        uint32_t prev = 0;
        for (size_t i = 0; i < n; i++) {
            const uint32_t count = out[i].rows * out[i].cols;
            CHECK(count >= 4 && count <= 300);
            CHECK(count > prev); // strictly ascending: one entry per count
            CHECK(near_square(cell_aspect(aspect, out[i].rows, out[i].cols)));
            CHECK(out[i].rows >= 1 && out[i].cols >= 1);
            prev = count;
        }
    }
}

static void test_known_values(void)
{
    static JigGrid out[CAP];

    // Square board: 4, 9, 12 (3x4), 16, 20, ...
    size_t n = jig_grid_choices(1.0, 4, 30, out, CAP);
    static const uint32_t squares[] = {4, 9, 12, 16, 20, 25, 30};
    CHECK(n == 7);
    for (size_t i = 0; i < n && i < 7; i++)
        CHECK(out[i].rows * out[i].cols == squares[i]);
    CHECK(out[0].rows == 2 && out[0].cols == 2);
    CHECK(out[2].rows * out[2].cols == 12);

    // 3:2 board has a 6x9 option with square cells.
    n = jig_grid_choices(1.5, 54, 54, out, CAP);
    CHECK(n == 1 && out[0].rows == 6 && out[0].cols == 9);

    // A wide strip works as a single row; a prime count is a strip only.
    n = jig_grid_choices(7.0, 7, 7, out, CAP);
    CHECK(n == 1 && out[0].rows == 1 && out[0].cols == 7);
    n = jig_grid_choices(1.0, 7, 7, out, CAP);
    CHECK(n == 0);
    n = jig_grid_choices(1.0, 13, 13, out, CAP);
    CHECK(n == 0);
}

static void test_limits_and_errors(void)
{
    static JigGrid out[CAP];

    // cap truncates to the smallest counts.
    const size_t full = jig_grid_choices(1.5, 4, 300, out, CAP);
    JigGrid first3[3];
    CHECK(jig_grid_choices(1.5, 4, 300, first3, 3) == 3);
    for (int i = 0; i < 3; i++)
        CHECK(first3[i].rows == out[i].rows && first3[i].cols == out[i].cols);
    CHECK(full > 3);

    CHECK(jig_grid_choices(NAN, 4, 300, out, CAP) == 0);
    CHECK(jig_grid_choices(INFINITY, 4, 300, out, CAP) == 0);
    CHECK(jig_grid_choices(0.0, 4, 300, out, CAP) == 0);
    CHECK(jig_grid_choices(-1.5, 4, 300, out, CAP) == 0);
    CHECK(jig_grid_choices(1.5, 0, 300, out, CAP) == 0);   // min_pieces == 0
    CHECK(jig_grid_choices(1.5, 300, 4, out, CAP) == 0);   // min > max
    CHECK(jig_grid_choices(1.5, 4, 300, nullptr, CAP) == 0);
    CHECK(jig_grid_choices(1.5, 4, 300, out, 0) == 0);
    CHECK(jig_grid_choices(5000.0, 4, 300, out, CAP) == 0); // no grid can be that wide
    CHECK(jig_grid_choices(1.5, 4, UINT32_MAX, out, CAP) > 0); // huge max is fine
}

int main(void)
{
    test_against_oracle();
    test_properties();
    test_known_values();
    test_limits_and_errors();

    fprintf(stderr, "%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
