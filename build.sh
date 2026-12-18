 cc -std=c2x -O2 -Wall -Wextra -o cut cut.c jigsaw.c -lm
./cut 5 10 42 >out.svg

cc -std=c2x -O2 -Wall -Wextra -o state_test state_test.c jigsaw_state.c jigsaw.c -lm
./state_test

cc -std=c2x -O2 -Wall -Wextra -o hit_test hit_test.c jigsaw_hit.c jigsaw_state.c jigsaw.c -lm
./hit_test

cc -std=c2x -O2 -Wall -Wextra -o wasm_test wasm_test.c jigsaw_hit.c jigsaw_state.c jigsaw.c -lm
./wasm_test

emcc -std=c2x -O2 -Wall -Wextra jigsaw_wasm.c jigsaw_state.c jigsaw_hit.c jigsaw.c -o jigsaw.js \
  -sMODULARIZE=1 -sEXPORT_NAME=createJigsawModule -sALLOW_MEMORY_GROWTH=1 \
  -sEXPORTED_RUNTIME_METHODS=HEAPF64,HEAPU32

cc -std=c2x -O2 -Wall -Wextra -o grid_test grid_test.c jigsaw.c -lm
./grid_test

cc -std=c2x -O2 -Wall -Wextra -o shape_test shape_test.c jigsaw.c -lm
./shape_test
