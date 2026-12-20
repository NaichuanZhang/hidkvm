# Host unit tests for firmware/hidkvm/src/core (no hardware needed).
CXX ?= g++
# -Wno-maybe-uninitialized: newer GCC + ASan reports a false positive inside ArduinoJson once it is inlined.
CXXFLAGS ?= -std=c++17 -O1 -g -Wall -Wextra -Werror -Wno-maybe-uninitialized -fsanitize=address,undefined
CORE := ../firmware/hidkvm/src/core
AJ_VERSION := 7.4.3
SRCS := $(wildcard test_*.cpp) $(CORE)/keys.cpp $(CORE)/actions.cpp

all: run

vendor/ArduinoJson.h:
	mkdir -p vendor
	curl -fsSL -o $@ https://github.com/bblanchon/ArduinoJson/releases/download/v$(AJ_VERSION)/ArduinoJson-v$(AJ_VERSION).h

unit: $(SRCS) $(wildcard *.h) $(wildcard $(CORE)/*.h) vendor/ArduinoJson.h
	$(CXX) $(CXXFLAGS) -I$(CORE) -isystem vendor -o $@ $(SRCS)

run: unit
	./unit

clean:
	rm -f unit

.PHONY: all run clean
