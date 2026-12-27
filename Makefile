APP   := build/VoxelGame.app
BIN   := $(APP)/Contents/MacOS/VoxelGame
FLAGS := -std=c++20 -O3 -flto -mcpu=apple-m1 -mmacosx-version-min=14.0 -Wall -Wextra -Wno-unused-parameter
LIBS  := -framework Cocoa -framework Metal -framework MetalKit -framework QuartzCore \
         -framework ImageIO -framework UniformTypeIdentifiers

CORE  := $(patsubst src/%.cpp,build/obj/%.o,$(wildcard src/core/*.cpp))
MAC   := $(patsubst src/%.mm,build/obj/%.o,$(wildcard src/mac/*.mm))

.PHONY: all run test clean
all: $(BIN)

run: all
	open $(APP)

$(BIN): $(CORE) $(MAC) src/mac/Info.plist shaders/world.metal
	@mkdir -p $(APP)/Contents/MacOS $(APP)/Contents/Resources
	cp src/mac/Info.plist $(APP)/Contents/
	cp shaders/world.metal $(APP)/Contents/Resources/
	clang++ $(FLAGS) $(CORE) $(MAC) $(LIBS) -o $@
	codesign --force --sign - $(APP)

build/obj/%.o: src/%.cpp
	@mkdir -p $(@D)
	clang++ $(FLAGS) -MMD -c $< -o $@

build/obj/%.o: src/%.mm
	@mkdir -p $(@D)
	clang++ $(FLAGS) -fobjc-arc -MMD -c $< -o $@

build/test: tests/test_core.cpp $(CORE)
	clang++ $(FLAGS) $^ -o $@

test: build/test
	./build/test

clean:
	rm -rf build

-include $(CORE:.o=.d) $(MAC:.o=.d)
