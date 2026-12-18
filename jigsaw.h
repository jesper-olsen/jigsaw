// jigsaw.h - jigsaw cutting core: data model and piece outline generation.
//
// No rendering, no UI, no I/O. A puzzle is a rows x cols grid. Every grid line
// segment ("edge") is generated exactly once, as 8 cubic Beziers in a canonical
// direction (horizontal edges: left -> right, vertical edges: top -> bottom).
// The two pieces sharing an edge both use that one curve - one traverses it
// forwards, the other reversed - so neighbouring pieces fit by construction.
// Border edges are straight.
//
// Coordinates: y grows downwards (screen convention). Piece outlines are
// returned clockwise on screen.
//
// Two shapes (JigShape). The irregular one is a 3-curve parameterisation adapted
// from Draradech's public domain jigsaw generator (stored as 2 + 4 + 2 exact
// pieces); the classic one is described at JIG_SHAPE_CLASSIC. Same (rows, cols,
// size, seed, style) => same cut.

#ifndef JIGSAW_H
#define JIGSAW_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    double x, y;
} Vec2;

// Cubic Bezier: p[0] start, p[1] and p[2] control points, p[3] end.
typedef struct {
    Vec2 p[4];
} Bezier;

static constexpr size_t JIG_EDGE_SEGS = 8;
static constexpr size_t JIG_OUTLINE_SEGS = 4 * JIG_EDGE_SEGS;
static constexpr uint32_t JIG_MAX_DIM = 1024; // sanity limit on rows and cols

typedef struct {
    Bezier seg[JIG_EDGE_SEGS];
} Edge;

typedef enum {
    // Wavy edges and knobs that differ from piece to piece (the original look).
    JIG_SHAPE_IRREGULAR = 0,
    // The classic jigsaw cut: broad flat-topped knobs on a short neck, shoulders that
    // slope and bow into the knob, corners that are not quite square. Proportions
    // and variation were measured on a reference screenshot of a classic puzzle.
    JIG_SHAPE_CLASSIC = 1,
} JigShape;

typedef struct {
    double tab;    // knob size relative to the shorter cell side; 0.20 is normal.
                   // Irregular: (0, 0.25]. Classic: [0.10, 0.20] (larger knobs collide near the corners)
    double jitter; // random variation. Irregular: at most 0.08, or 0.04 when tab > 0.20.
                   // Classic: 0.04 is the variation measured on the reference; 0 makes every
                   // knob identical and the shoulders level; at most JIG_CLASSIC_MAX_JITTER (0.045).
                   // Beyond these limits knobs start to fold over: jig_create returns nullptr.
    JigShape shape;
} JigStyle;

#define JIG_STYLE_DEFAULT ((JigStyle){.tab = 0.20, .jitter = 0.04, .shape = JIG_SHAPE_IRREGULAR})
#define JIG_STYLE_CLASSIC ((JigStyle){.tab = 0.20, .jitter = 0.04, .shape = JIG_SHAPE_CLASSIC})
static constexpr double JIG_CLASSIC_MAX_JITTER = 0.045;

typedef struct {
    uint32_t rows, cols;
    double width, height;   // board size
    double cell_w, cell_h;  // width / cols, height / rows
    uint64_t seed;
    JigStyle style;
    Edge *h; // (rows + 1) x cols, left -> right. Row 0 and row `rows` are borders.
    Edge *v; // rows x (cols + 1), top -> bottom. Col 0 and col `cols` are borders.
} Puzzle;

// Returns nullptr on invalid arguments or allocation failure.
[[nodiscard]] Puzzle *jig_create(uint32_t rows, uint32_t cols, double width,
                                 double height, uint64_t seed, JigStyle style);
void jig_destroy(Puzzle *p);

// Edge between grid points; r in [0, rows], c in [0, cols) for h-edges, and
// r in [0, rows), c in [0, cols] for v-edges. No bounds checking.
static inline const Edge *jig_h_edge(const Puzzle *p, uint32_t r, uint32_t c)
{
    return &p->h[(size_t)r * p->cols + c];
}

static inline const Edge *jig_v_edge(const Puzzle *p, uint32_t r, uint32_t c)
{
    return &p->v[(size_t)r * (p->cols + 1) + c];
}

// Closed clockwise outline of piece (row, col) as JIG_OUTLINE_SEGS cubic
// Beziers: top, right, bottom, left. Each segment starts exactly where the
// previous one ends. Returns the number of segments written, 0 if (row, col)
// is out of range.
size_t jig_piece_outline(const Puzzle *p, uint32_t row, uint32_t col,
                         Bezier out[static JIG_OUTLINE_SEGS]);

// ---------------------------------------------------------------------------
// Piece-count choices

typedef struct {
    uint32_t rows, cols;
} JigGrid;

// Which grids make a good puzzle for a board with width/height ratio `aspect`?
// Every (rows, cols) whose cells are close to square - cell width/height between
// 0.75 and 1.34, i.e. up to 4:3 either way - with min_pieces <= rows * cols <=
// max_pieces. Not every piece count is possible (a prime count is only ever a
// 1 x N strip), so a UI offers these as the steps of a slider. Where a count can
// be made several ways, the grid with the squarest cells is kept.
//
// Written to `out` in ascending piece count, at most `cap` entries; returns how
// many. Returns 0 for a non-positive or non-finite aspect, min_pieces == 0,
// min_pieces > max_pieces, or allocation failure.
size_t jig_grid_choices(double aspect, uint32_t min_pieces, uint32_t max_pieces, JigGrid *out,
                        size_t cap);

#endif
