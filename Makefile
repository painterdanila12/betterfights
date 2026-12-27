UNAME := $(shell uname)
FLAGS := -std=c++20 -O3 -Wall -Wextra -Wno-unused-parameter
ifeq ($(UNAME),Darwin)
CXX   := clang++
FLAGS += -flto -mcpu=apple-m1 -mmacosx-version-min=14.0
else
FLAGS += -pthread
endif

APP   := build/BetterFights.app
BIN   := $(APP)/Contents/MacOS/BetterFights
LIBS  := -framework Cocoa -framework Metal -framework MetalKit -framework QuartzCore \
         -framework CoreText -framework AVFAudio -framework ImageIO -framework UniformTypeIdentifiers

CORE  := $(patsubst src/%.cpp,build/obj/%.o,$(wildcard src/core/*.cpp))
SERVE := build/obj/server/server.o build/obj/server/bots.o
MAC   := $(patsubst src/%.cpp,build/obj/%.o,$(wildcard src/mac/*.cpp)) \
         $(patsubst src/%.mm,build/obj/%.o,$(wildcard src/mac/*.mm))
TESTS := build/test_core build/test_match

.PHONY: all run server tests test release clean
ifeq ($(UNAME),Darwin)
all: $(BIN) server
else
all: server
endif

run: all
	open $(APP)

server: build/betterfights-server
tests: $(TESTS)

$(BIN): $(CORE) $(SERVE) $(MAC) src/mac/Info.plist shaders/world.metal LICENSE
	@mkdir -p $(APP)/Contents/MacOS $(APP)/Contents/Resources
	cp src/mac/Info.plist $(APP)/Contents/
	cp shaders/world.metal LICENSE $(APP)/Contents/Resources/
	$(CXX) $(FLAGS) $(CORE) $(SERVE) $(MAC) $(LIBS) -o $@
	codesign --force --sign - $(APP)

build/betterfights-server: $(CORE) $(SERVE) build/obj/server/main.o
	$(CXX) $(FLAGS) $^ -o $@

build/obj/%.o: src/%.cpp
	@mkdir -p $(@D)
	$(CXX) $(FLAGS) -MMD -c $< -o $@

build/obj/%.o: src/%.mm
	@mkdir -p $(@D)
	$(CXX) $(FLAGS) -fobjc-arc -MMD -c $< -o $@

build/test_%: tests/test_%.cpp $(CORE) $(SERVE)
	$(CXX) $(FLAGS) $^ -o $@

test: tests
	./build/test_core
	./build/test_match

# Архив приложения для релиза на GitHub.
release: all
	rm -f build/BetterFights.zip
	ditto -c -k --keepParent $(APP) build/BetterFights.zip

clean:
	rm -rf build

-include $(CORE:.o=.d) $(SERVE:.o=.d) $(MAC:.o=.d) build/obj/server/main.d
