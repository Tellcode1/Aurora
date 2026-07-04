CC=clang
CFLAGS=-g3
LFLAGS=-g3 -lvulkan -lSDL3

SRC=src/buffer.c src/device.c src/memory.c src/swapchain.c src/pipeline.c src/shader.c src/frame.c
SHADERS=shaders/test.vert.glsl shaders/test.frag.glsl
OBJ=$(patsubst src/%.c,build/%.o,$(SRC))
SPV=$(patsubst shaders/%.glsl,build/%.spv,$(SHADERS))

build/test: $(OBJ) build/testbed.o $(SPV) | build
	$(CC) $(LFLAGS) $(OBJ) build/testbed.o -o $@

build:
	mkdir -p build

build/%.o: src/%.c | build
	$(CC) -o $@ $(CFLAGS) -c $<

build/testbed.o: testbed.c | build
	$(CC) -o $@ $(CFLAGS) -c $<

build/%.spv: shaders/%.glsl
	glslangValidator -V $< -o $@

clean:
	rm -rf build/