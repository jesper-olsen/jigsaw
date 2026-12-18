// jigsaw_state.h - piece/group state for a puzzle: where pieces are, which
// pieces are joined, and snap-and-merge on drop. Pure logic, no rendering.
//
// Model
//   A piece's outline (jig_piece_outline) lives in board coordinates at its
//   solved position. Where the piece currently *is* is that outline translated
//   by its group's offset. Every group has exactly one offset, shared by all
//   its members, so pieces in a group can never drift relative to each other
//   (their relative placement is the solved one by construction).
//
//     - move_group  is O(1): it changes one offset.
//     - two groups are "aligned" when their offsets are equal; a drop merges
//       groups whose offsets are within a tolerance, and snaps the dropped
//       group onto the one it joins, making the offsets exactly equal.
//
//   Stacking: every group has a unique z; larger is on top. Initially piece i
//   has z = i + 1 (row-major, last piece on top). raise() puts a group on top
//   of everything. A merged group keeps the higher z of the two. Moving and
//   dropping never change z; raising on pick-up is the caller's job.
//
//   Pieces are indexed row * cols + col. Only grid-adjacent pieces can join.
//   No rotation yet.

#ifndef JIGSAW_STATE_H
#define JIGSAW_STATE_H

#include "jigsaw.h"

static constexpr uint32_t JIG_NO_PIECE = UINT32_MAX;

typedef struct {
    double x, y, w, h;
} Rect;

// Axis-aligned box, inclusive.
typedef struct {
    double x0, y0, x1, y1;
} JigBounds;

typedef struct {
    const Puzzle *puzzle; // not owned; must outlive the state
    uint32_t n_pieces;
    uint32_t n_groups;
    uint64_t z_last; // last z handed out
    // Per piece. size[], off[] and z[] are only meaningful at group roots.
    uint32_t *parent; // union-find
    uint32_t *next;   // circular list of the members of each group
    uint32_t *size;
    Vec2 *off;
    uint64_t *z;
    // Per piece, in solved coordinates: a box containing the whole outline
    // (including knobs). Fixed for the life of the state; used by jig_pick.
    JigBounds *bounds;
} JigState;

// All pieces start as singleton groups at offset (0, 0), i.e. at their solved
// positions but not joined. Returns nullptr on allocation failure.
[[nodiscard]] JigState *jig_state_create(const Puzzle *p);
void jig_state_destroy(JigState *s);

// New game: every piece becomes a singleton group (stacking reset as at
// creation), placed at a random position such that its grid cell (ignoring
// knobs) lies inside `area`. Returns false, changing nothing, if `area` is not
// finite with positive width and height.
bool jig_state_scatter(JigState *s, uint64_t seed, Rect area);

// Group root of a piece (compresses paths, hence non-const). piece < n_pieces.
uint32_t jig_state_find(JigState *s, uint32_t piece);

// Translation to apply to the piece's solved outline to get where it is now.
Vec2 jig_state_offset(JigState *s, uint32_t piece);

// Move the whole group the piece belongs to. Never merges anything.
void jig_state_move_group(JigState *s, uint32_t piece, Vec2 delta);

// Stacking order of the piece's group (larger = higher), and bringing it to
// the top.
uint64_t jig_state_z(JigState *s, uint32_t piece);
void jig_state_raise(JigState *s, uint32_t piece);

// Fills order[0 .. n_pieces) with every piece, bottom of the stack first: sorted
// by group z, then by piece index (pieces of one group never overlap, so their
// relative order is immaterial but kept deterministic). Draw in this order.
// Returns false, leaving `order` untouched, on allocation failure.
bool jig_state_draw_order(JigState *s, uint32_t *order);

// Call when the player releases a piece. Joins the piece's group to every
// grid-adjacent group whose offset is within `tol` (Euclidean, board units) of
// it, nearest first, repeating while the grown group still has a neighbour in
// range. The dropped group snaps onto the group it joins. Returns the number
// of merges; 0 if `tol` is negative or NaN.
uint32_t jig_state_drop(JigState *s, uint32_t piece, double tol);

static inline bool jig_state_solved(const JigState *s)
{
    return s->n_groups == 1;
}

#endif
