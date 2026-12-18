// jigsaw_hit.h - hit-testing: which piece is under a point. Pure logic.
//
// Shapes include the knobs. The outline is approximated by 12 straight chords per
// Bezier segment (an edge has 8), which keeps the error well under 0.5% of a cell
// side - checked in hit_test.c. A point exactly on an outline is unspecified: it
// may belong to either neighbour.

#ifndef JIGSAW_HIT_H
#define JIGSAW_HIT_H

#include "jigsaw_state.h"

// Is `pt` inside the shape of `piece`, in the piece's own solved coordinates
// (i.e. with any group offset already subtracted)? False if `piece` is out of
// range.
bool jig_piece_contains(const Puzzle *p, uint32_t piece, Vec2 pt);

// The piece under `pt`, given in current board coordinates: the piece whose
// shape, translated by its group's offset, contains `pt`. Where shapes overlap,
// the one in the group with the highest z wins. Returns JIG_NO_PIECE if there
// is none. O(n_pieces) cheap box tests plus a few exact tests; non-const only
// because union-find compresses paths.
//
// Typical use on pointer-down: p = jig_pick(s, pt); if (p != JIG_NO_PIECE)
// jig_state_raise(s, p), then start dragging p's group.
uint32_t jig_pick(JigState *s, Vec2 pt);

#endif
