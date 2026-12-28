# Standalone release target. Python is not used to build or run this CLI.
CXX ?= g++
DEPS ?= build/deps
BIN := build/native/rigboop
# Ubuntu 26.04 builds libcrypto with the jitter entropy provider.
JITTER := $(wildcard /usr/lib/x86_64-linux-gnu/libjitterentropy.a)
DUCK := https://github.com/duckdb/duckdb/releases/download/v1.5.6/static-libs-linux-amd64.zip
JSON := https://raw.githubusercontent.com/nlohmann/json/v3.12.0/single_include/nlohmann/json.hpp
.PHONY: native test-native
native: $(BIN)

$(DEPS)/duckdb.h:
	@test "$$(uname -sm)" = "Linux x86_64"
	mkdir -p $(DEPS)
	curl --fail --location --retry 3 -o $(DEPS)/static.zip "$(DUCK)"
	echo 'ab3d1d33951b8cb8bdcae740d8e06adf66bfb7ee880a3f7052d7a35088e16d2d  $(DEPS)/static.zip' | sha256sum -c -
	unzip -oq $(DEPS)/static.zip -d $(DEPS)

$(DEPS)/json.hpp:
	mkdir -p $(DEPS)
	curl --fail --location --retry 3 -o $@.tmp "$(JSON)"
	echo 'aaf127c04cb31c406e5b04a63f1ae89369fccde6d8fa7cdda1ed4f32dfc5de63  $@.tmp' | sha256sum -c -
	mv $@.tmp $@

build/native/studio.html: make-studio.sh robot.html site.css lab.css robot.css robot.js robot-view.js inspection.js contacts.js urdf.js bvh.js three.js mark.svg workcell.urdf
	mkdir -p build/native
	sh make-studio.sh > $@.tmp
	mv $@.tmp $@

build/native/rigboop.o: rigboop.cpp gate.hpp feedback.hpp probe.hpp cell-example.hpp build/native/studio.html reporting.hpp native.hpp serial.hpp virtual.hpp recording.hpp deployment.hpp $(DEPS)/duckdb.h $(DEPS)/json.hpp
	mkdir -p build/native
	$(CXX) -O2 -std=c++17 -Wall -Wextra -I$(DEPS) -c $< -o $@

$(BIN): build/native/rigboop.o Makefile
	$(CXX) -static -s $< -o $@ -Wl,--start-group $(DEPS)/*.a -Wl,--end-group -lcrypto $(JITTER) -lz -lzstd -pthread -ldl -lm

test-native: native
	$(CXX) -std=c++17 -Wall -Wextra test_joint_stream.cpp -o build/native/test-joints
	build/native/test-joints | $(BIN) monitor example-profile.json
	sh test-native.sh $(BIN)
