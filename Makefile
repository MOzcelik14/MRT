CC ?= gcc
CFLAGS ?= -std=c11 -Wall -Wextra -Wpedantic -O2
DEBUG_CFLAGS = -std=c11 -Wall -Wextra -Wpedantic -O0 -g -fsanitize=address,undefined
LDFLAGS ?= -lm

SRC_DIR = src
TEST_DIR = tests
OBJ_DIR = obj
BIN_DIR = bin

TARGET = mrt
LSP_TARGET = mrt-lsp
GUI_TARGET = mrt-gui
TEST_TARGET = $(BIN_DIR)/mrt_test

# GTK4 flags for optional mrt-gui runtime (reuses system pkg-config or mrt-studio/deps)
GTK_PKG_CHECK := $(shell pkg-config --exists gtk4 2>/dev/null && echo "yes" || echo "no")
ifeq ($(GTK_PKG_CHECK),yes)
    GUI_CFLAGS := $(shell pkg-config --cflags gtk4)
    GUI_LIBS := $(shell pkg-config --libs gtk4)
else
    STUDIO_DEPS = mrt-studio/deps
    GUI_CFLAGS = -isystem $(STUDIO_DEPS)/include/gtk-4.0 \
                 -isystem $(STUDIO_DEPS)/include/glib-2.0 \
                 -isystem $(STUDIO_DEPS)/lib/x86_64-linux-gnu/glib-2.0/include \
                 -isystem $(STUDIO_DEPS)/include/pango-1.0 \
                 -isystem $(STUDIO_DEPS)/include/cairo \
                 -isystem $(STUDIO_DEPS)/include/gdk-pixbuf-2.0 \
                 -isystem $(STUDIO_DEPS)/include/graphene-1.0 \
                 -isystem $(STUDIO_DEPS)/lib/x86_64-linux-gnu/graphene-1.0/include \
                 -isystem $(STUDIO_DEPS)/include/harfbuzz
    GUI_LIBS = -L$(STUDIO_DEPS)/lib/x86_64-linux-gnu \
               -lgtk-4 -lglib-2.0 -lgobject-2.0 -lgio-2.0 -lpango-1.0 -lcairo \
               -Wl,-rpath,$(abspath $(STUDIO_DEPS)/lib/x86_64-linux-gnu)
endif

SRCS = $(SRC_DIR)/token.c \
       $(SRC_DIR)/error.c \
       $(SRC_DIR)/lexer.c \
       $(SRC_DIR)/ast.c \
       $(SRC_DIR)/parser.c \
       $(SRC_DIR)/array.c \
       $(SRC_DIR)/map.c \
       $(SRC_DIR)/value.c \
       $(SRC_DIR)/environment.c \
       $(SRC_DIR)/builtin.c \
       $(SRC_DIR)/interpreter.c \
       $(SRC_DIR)/formatter.c \
       $(SRC_DIR)/inspector.c \
       $(SRC_DIR)/bytecode.c \
       $(SRC_DIR)/compiler.c \
       $(SRC_DIR)/vm.c \
       $(SRC_DIR)/cbackend.c

MAIN_SRC = $(SRC_DIR)/main.c
LSP_SRC = $(SRC_DIR)/lsp_main.c
GUI_SRC = $(SRC_DIR)/gui_main.c
TEST_SRCS = $(TEST_DIR)/test_main.c

OBJS = $(SRCS:$(SRC_DIR)/%.c=$(OBJ_DIR)/%.o)
MAIN_OBJ = $(OBJ_DIR)/main.o
LSP_OBJ = $(OBJ_DIR)/lsp_main.o
GUI_OBJ = $(OBJ_DIR)/gui_main.o

TEST_OBJ_DIR = $(OBJ_DIR)/test
TEST_OBJS = $(SRCS:$(SRC_DIR)/%.c=$(TEST_OBJ_DIR)/%.o)

PREFIX ?= $(HOME)/.local

.PHONY: all clean test debug run studio lsp gui install uninstall

all: $(TARGET) $(LSP_TARGET)

$(TARGET): $(OBJS) $(MAIN_OBJ)
	@mkdir -p $(BIN_DIR)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)
	@cp -f $@ $(BIN_DIR)/$@

$(LSP_TARGET): $(OBJS) $(LSP_OBJ)
	@mkdir -p $(BIN_DIR)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)
	@cp -f $@ $(BIN_DIR)/$@

lsp: $(LSP_TARGET)

$(GUI_OBJ): $(GUI_SRC)
	@mkdir -p $(OBJ_DIR)
	$(CC) $(CFLAGS) -Wno-deprecated-declarations $(GUI_CFLAGS) -c $< -o $@

$(GUI_TARGET): $(OBJS) $(GUI_OBJ)
	@mkdir -p $(BIN_DIR)
	$(CC) $(CFLAGS) -o $@ $^ $(GUI_LIBS) $(LDFLAGS)
	@cp -f $@ $(BIN_DIR)/$@

gui: $(GUI_TARGET)

$(OBJ_DIR)/%.o: $(SRC_DIR)/%.c
	@mkdir -p $(OBJ_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(TEST_OBJ_DIR)/%.o: $(SRC_DIR)/%.c
	@mkdir -p $(TEST_OBJ_DIR)
	$(CC) $(DEBUG_CFLAGS) -c $< -o $@

debug: CFLAGS = $(DEBUG_CFLAGS)
debug: clean $(TARGET)

test: $(TEST_OBJS)
	@mkdir -p $(BIN_DIR)
	$(CC) $(DEBUG_CFLAGS) -o $(TEST_TARGET) $(TEST_SRCS) $(TEST_OBJS) $(LDFLAGS)
	@echo "=== Running MRT Test Suite ==="
	@./$(TEST_TARGET)

run: $(TARGET)
	./$(TARGET) examples/hello.mrt

studio: $(TARGET)
	$(MAKE) -C mrt-studio

install: $(TARGET) $(LSP_TARGET) studio
	install -d $(DESTDIR)$(PREFIX)/bin
	install -m 755 $(TARGET) $(DESTDIR)$(PREFIX)/bin/
	install -m 755 $(LSP_TARGET) $(DESTDIR)$(PREFIX)/bin/
	$(MAKE) -C mrt-studio install PREFIX=$(PREFIX) DESTDIR=$(DESTDIR)

uninstall:
	rm -f $(DESTDIR)$(PREFIX)/bin/$(TARGET) $(DESTDIR)$(PREFIX)/bin/$(LSP_TARGET)
	$(MAKE) -C mrt-studio uninstall PREFIX=$(PREFIX) DESTDIR=$(DESTDIR)

clean:
	rm -rf $(OBJ_DIR) $(BIN_DIR) $(TARGET) $(LSP_TARGET) $(GUI_TARGET)
	$(MAKE) -C mrt-studio clean
