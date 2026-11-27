# Owon Multimeter OBS plugin
#
# Depends only on the core libobs API and GIO (both already required/used by
# OBS), so the plugin stays compatible across OBS 30/31/32.

PLUGIN        := owon-multimeter
PLUGIN_SO     := $(PLUGIN).so

CC            ?= gcc
SRC           := src/owon_protocol.c src/owon_display.c src/owon_ble.c src/owon_source.c
HEADERS       := $(wildcard src/*.h)

OBS_CFLAGS    := $(shell pkg-config --cflags libobs) -I$(shell pkg-config --variable=includedir libobs)/obs
OBS_LIBS      := $(shell pkg-config --libs libobs)
GIO_CFLAGS    := $(shell pkg-config --cflags gio-2.0)
GIO_LIBS      := $(shell pkg-config --libs gio-2.0)

CFLAGS        ?= -std=gnu17 -O2 -Wall -Wextra
CFLAGS        += -fPIC $(OBS_CFLAGS) $(GIO_CFLAGS) $(if $(SIMDE_INC),-I$(SIMDE_INC))
LDFLAGS       := -shared $(OBS_LIBS) $(GIO_LIBS) -pthread -lm

USER_PLUGIN_DIR := $(HOME)/.config/obs-studio/plugins/$(PLUGIN)

BUILD         := build

.PHONY: all clean install test

all: $(BUILD)/$(PLUGIN_SO)

$(BUILD)/$(PLUGIN_SO): $(SRC) $(HEADERS)
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -o $@ $(SRC) $(LDFLAGS)

install: $(BUILD)/$(PLUGIN_SO)
	@mkdir -p "$(USER_PLUGIN_DIR)/bin/64bit"
	cp $(BUILD)/$(PLUGIN_SO) "$(USER_PLUGIN_DIR)/bin/64bit/"
	@echo "Installed -> $(USER_PLUGIN_DIR)/bin/64bit/$(PLUGIN_SO)"

# --- standalone tests (no OBS needed) -------------------------------------
$(BUILD)/test_protocol: src/owon_protocol.c tests/test_protocol.c
	@mkdir -p $(BUILD)
	$(CC) -std=gnu17 -O2 -Wall -Wextra -o $@ $^

$(BUILD)/test_display: src/owon_display.c src/owon_protocol.c tests/test_display.c
	@mkdir -p $(BUILD)
	$(CC) -std=gnu17 -O2 -Wall -Wextra -o $@ $^ -lm

$(BUILD)/owon_ble_test: src/owon_ble.c src/owon_protocol.c tests/owon_ble_test.c
	@mkdir -p $(BUILD)
	$(CC) -std=gnu17 -O2 -Wall -Wextra -pthread $(GIO_CFLAGS) -o $@ $^ $(GIO_LIBS)

test: $(BUILD)/test_protocol $(BUILD)/test_display $(BUILD)/owon_ble_test
	$(BUILD)/test_protocol
	@echo "run $(BUILD)/owon_ble_test <MAC|name> to test the meter"

clean:
	rm -rf $(BUILD)
