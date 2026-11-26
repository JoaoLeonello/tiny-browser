CXXFLAGS ?= -std=c++17 -Wall -Wextra -O2
SDL_CFLAGS := $(shell pkg-config --cflags sdl2 SDL2_ttf)
LIBS := $(shell pkg-config --libs sdl2 SDL2_ttf openssl)
SSL_LIBS := $(shell pkg-config --libs openssl)

CORE := build/net.o build/html.o build/css.o

all: tiny-browser

tiny-browser: $(CORE) build/layout.o build/main.o
	$(CXX) $(CXXFLAGS) -o $@ $^ $(LIBS)

build/main.o: CPPFLAGS += $(SDL_CFLAGS)

build/%.o: src/%.cpp src/browser.h | build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c -o $@ $<

build/test: tests/test.cpp $(CORE) src/browser.h | build
	$(CXX) $(CXXFLAGS) -o $@ tests/test.cpp $(CORE) $(SSL_LIBS)

test: build/test
	./build/test

build:
	mkdir -p build

clean:
	rm -rf build tiny-browser

.PHONY: all test clean
