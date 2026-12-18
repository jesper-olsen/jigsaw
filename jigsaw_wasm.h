// jigsaw_wasm.h - flat C API over the jigsaw core, meant to be called from
// JavaScript (emscripten) but plain C, so it is tested natively.
//
// Conventions
//   - A game is an opaque handle (JwGame *, a number in JS). `g` must be a live
//     handle from jw_new; piece indices are row * cols + col.
//   - Nothing is parsed from text. Functions that return data return a pointer
//     into the wasm heap; JS reads it through a typed-array view. Each pointer
//     stays valid until the next call of the same function (outline, bounds) or
//     until the next call that changes the game (offsets, draw order), and until
//     jw_free. After ANY call, re-read the heap views (Module.HEAPF64 etc.):
//     with memory growth enabled, old views can be detached.
//   - Calls with an out-of-range piece, or a non-finite move, do nothing.
//   - Coordinates are board units; y grows downwards.
//
// Typical JS flow
//   g = jw_new(rows, cols, W, H, seed, JW_SHAPE_CLASSIC);  jw_scatter(g, seed, 0, 0, areaW, areaH);
//   once:       for each piece: jw_outline / jw_bounds -> clip the image into a sprite
//   each frame: offsets = jw_offsets(g); order = jw_draw_order(g);
//               draw order[0], order[1], ... (bottom first) at offsets[2*p], offsets[2*p+1]
//   pointer down: p = jw_pick(g, x, y); if (p >= 0) { jw_raise(g, p); start dragging }
//   pointer move: jw_move(g, p, dx, dy)
//   pointer up:   jw_drop(g, p, tol); if (jw_solved(g)) ...

#ifndef JIGSAW_WASM_H
#define JIGSAW_WASM_H

#include "jigsaw.h"

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#define JW_API EMSCRIPTEN_KEEPALIVE
#else
#define JW_API
#endif

typedef struct JwGame JwGame;

// Doubles in a piece outline: JIG_OUTLINE_SEGS (32) Beziers x 4 points x 2
// coordinates. Ask jw_outline_segments() rather than hard-coding it.
static constexpr uint32_t JW_OUTLINE_DOUBLES = 256;

// Piece shapes for jw_new: the JigShape values.
static constexpr uint32_t JW_SHAPE_IRREGULAR = JIG_SHAPE_IRREGULAR;
static constexpr uint32_t JW_SHAPE_CLASSIC = JIG_SHAPE_CLASSIC;

JW_API uint32_t jw_outline_segments(void); // Beziers per piece outline (32)

// New game, pieces at their solved positions but not joined (call jw_scatter).
// `shape` is JW_SHAPE_IRREGULAR (0) or JW_SHAPE_CLASSIC (1). Returns nullptr on
// invalid arguments (rows, cols in 1..JIG_MAX_DIM, positive finite size, unknown
// shape) or allocation failure. The seed fixes the cut.
JW_API JwGame *jw_new(uint32_t rows, uint32_t cols, double width, double height, uint32_t seed,
                      uint32_t shape);
JW_API void jw_free(JwGame *g); // accepts nullptr

// Piece-count choices for a board with width/height ratio `aspect` (see
// jig_grid_choices): returns how many choices there are (0 if none), ascending by
// piece count, at most JW_MAX_GRID_CHOICES. They stay readable through
// jw_grid_choice_data until the next call of jw_grid_choices; no game needed.
static constexpr uint32_t JW_MAX_GRID_CHOICES = 256;
JW_API uint32_t jw_grid_choices(double aspect, uint32_t min_pieces, uint32_t max_pieces);
// The choices as uint32 pairs (rows, cols), one pair per choice.
JW_API const uint32_t *jw_grid_choice_data(void);

JW_API uint32_t jw_piece_count(const JwGame *g);
JW_API double jw_cell_w(const JwGame *g);
JW_API double jw_cell_h(const JwGame *g);
JW_API uint32_t jw_groups(const JwGame *g); // groups left; 1 = solved
JW_API int jw_solved(const JwGame *g);

// New game layout: every piece alone, its grid cell inside the rectangle
// (x, y, w, h), stacking reset. Returns 1, or 0 (nothing changed) if the
// rectangle is not finite with positive w and h.
JW_API int jw_scatter(JwGame *g, uint32_t seed, double x, double y, double w, double h);

// The piece's outline at its solved position, jw_outline_segments() cubic
// Beziers (JW_OUTLINE_DOUBLES doubles), clockwise, as (x0,y0, x1,y1, x2,y2,
// x3,y3) each, where a segment's start equals the previous segment's end. Canvas:
//   moveTo(d[0], d[1]); for k in 0..segments-1: bezierCurveTo(d[8k+2], d[8k+3],
//                                        d[8k+4], d[8k+5], d[8k+6], d[8k+7])
// nullptr if piece is out of range.
JW_API const double *jw_outline(JwGame *g, uint32_t piece);

// Box around the piece's whole outline, solved position: (x0, y0, x1, y1).
// Slightly loose (it bounds the control points). nullptr if out of range.
JW_API const double *jw_bounds(JwGame *g, uint32_t piece);

// Current offset of every piece, 2 doubles each: (dx, dy), indexed by piece.
// Add it to the solved outline to get where the piece is drawn.
JW_API const double *jw_offsets(JwGame *g);

// Every piece, bottom of the stack first; draw in this order. piece_count
// entries. nullptr only on allocation failure.
JW_API const uint32_t *jw_draw_order(JwGame *g);

// Topmost piece under (x, y), or -1.
JW_API int32_t jw_pick(JwGame *g, double x, double y);

JW_API void jw_raise(JwGame *g, uint32_t piece);                // group to the top
JW_API void jw_move(JwGame *g, uint32_t piece, double dx, double dy); // move its group

// Release: snap and join groups within `tol` board units. Returns the number
// of joins (0 if tol is negative or NaN).
JW_API uint32_t jw_drop(JwGame *g, uint32_t piece, double tol);

#endif
