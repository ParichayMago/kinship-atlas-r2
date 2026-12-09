CC ?= cc
PKG_CONFIG ?= pkg-config
BUILD := build

CFLAGS ?= -O2 -g
CFLAGS += -std=c11 -Wall -Wextra -Isrc
TEST_CFLAGS := -DFIXTURE_DIR='"$(CURDIR)/fixtures"'
GLIB_CFLAGS := $(shell $(PKG_CONFIG) --cflags gio-2.0)
GLIB_LIBS := $(shell $(PKG_CONFIG) --libs gio-2.0)
GTK_CFLAGS := $(shell $(PKG_CONFIG) --cflags gtk+-3.0)
GTK_LIBS := $(shell $(PKG_CONFIG) --libs gtk+-3.0) -lm

MODEL_SRC := src/model.c src/kinship.c src/session.c src/lineup.c src/source.c src/compare.c
UI_SRC := src/chart.c src/personcell.c src/window.c
HEADERS := $(wildcard src/*.h)

# Headless GUI tests get their own X display and are stopped if they hang.
HEADLESS := xvfb-run -a timeout 180

.PHONY: all run test test-model test-ui test-e2e clean

all: $(BUILD)/kinship-atlas

$(BUILD)/kinship-atlas: $(MODEL_SRC) $(UI_SRC) src/main.c $(HEADERS) | $(BUILD)
	$(CC) $(CFLAGS) $(GTK_CFLAGS) -o $@ $(MODEL_SRC) $(UI_SRC) src/main.c $(GTK_LIBS)

$(BUILD)/test_model: $(MODEL_SRC) tests/test_model.c $(HEADERS) | $(BUILD)
	$(CC) $(CFLAGS) $(TEST_CFLAGS) $(GLIB_CFLAGS) -o $@ $(MODEL_SRC) tests/test_model.c $(GLIB_LIBS)

$(BUILD)/test_ui: $(MODEL_SRC) $(UI_SRC) tests/test_ui.c $(HEADERS) | $(BUILD)
	$(CC) $(CFLAGS) $(TEST_CFLAGS) $(GTK_CFLAGS) -o $@ $(MODEL_SRC) $(UI_SRC) tests/test_ui.c $(GTK_LIBS)

$(BUILD):
	mkdir -p $(BUILD)

run: $(BUILD)/kinship-atlas
	$(BUILD)/kinship-atlas fixtures/family.ged

test: test-model test-ui test-e2e

test-model: $(BUILD)/test_model
	$(BUILD)/test_model

test-ui: $(BUILD)/test_ui
	$(HEADLESS) $(BUILD)/test_ui

test-e2e: $(BUILD)/kinship-atlas
	tests/e2e.sh

clean:
	rm -rf $(BUILD)
