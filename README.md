# Jigsaw

A jigsaw puzzle in the browser. The engine (cutting, piece groups, snapping,
hit-testing) is plain C23 compiled to WebAssembly with Emscripten; the page is a
thin canvas front end.

Live demo: https://jesper-olsen.github.io/jigsaw/

## Features

- Two piece shapes: **Classic** (modelled on a typical classic jigsaw cut) and **Irregular**
- Piece count slider, 4 to 300; only grids with near-square cells are offered
- Your own picture: file picker, drag and drop, or `index.html?img=<url>`
- Pieces snap and join into groups; sound on snap and on completion

## Build and run

Needs gcc 13+ or clang 19+ (C23) for the tests, and [Emscripten](https://emscripten.org) for the page.

```
sh build.sh                 # runs the tests, then builds jigsaw.js + jigsaw.wasm
python3 -m http.server      # open http://localhost:8000
```

`./cut ROWS COLS SEED [WIDTH HEIGHT] [classic|irregular] > cut.svg` writes a cut as SVG
and checks it (closed, non-self-crossing pieces that tile the board).

## Layout

| File | Role |
| --- | --- |
| `jigsaw.h`, `jigsaw.c` | Cutting: grid, seeded edge generation (two shapes), piece outlines, piece-count choices |
| `jigsaw_state.h`, `.c` | Piece groups: offsets, snap and merge on drop, stacking order |
| `jigsaw_hit.h`, `.c` | Which piece is under a point |
| `jigsaw_wasm.h`, `.c` | Flat C API for JavaScript; the typed-array contract is documented in the header |
| `jig_rng.h` | splitmix64 |
| `index.html` | The page: sprites, drawing, pointer input, sound, image loading |
| `cut.c` | Command-line cutter and checker |
| `*_test.c` | Tests |

The engine has no I/O and no rendering, so another front end can reuse it.
A puzzle is fully described by `(rows, cols, size, seed, style)`.

## Tests

`state_test`, `hit_test`, `grid_test`, `shape_test` and `wasm_test` are native programs run by
`build.sh`; they check invariants against brute-force oracles and fuzz random play.
`wasm_smoke.mjs` drives a real wasm build from node; it needs a wasi-sdk reactor build,
not the Emscripten output (see its header).

## Credits

The Irregular shape is adapted from [Draradech's jigsaw generator](https://github.com/Draradech/jigsaw) (CC0).
