# ============================================================================
# FoxVC Standalone Native C Toolchain Makefile
# Pure C implementation: Zero dependencies, sub-5ms startup, bare-metal speed
# ============================================================================

CC ?= gcc
CFLAGS ?= -std=c11 -O3 -Wall -Wextra -Werror -Iengine -DFOX_ENABLE_CONCURRENCY -DFOX_ENABLE_FFI -DFOX_ENABLE_OME
ASAN_CFLAGS ?= -std=c11 -O1 -g -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wformat=2 -fsanitize=address,undefined -fno-omit-frame-pointer -Iengine -DFOX_ENABLE_CONCURRENCY -DFOX_ENABLE_FFI -DFOX_ENABLE_OME
RELEASE_CFLAGS ?= -std=c11 -O2 -DNDEBUG -D_FORTIFY_SOURCE=2 -fstack-protector-strong -Wall -Wextra -Werror -Iengine -DFOX_ENABLE_CONCURRENCY -DFOX_ENABLE_FFI -DFOX_ENABLE_OME
LDFLAGS ?= -lm -lpthread -ldl

LIB_SRC = engine/fox_lexer.c engine/fox_parser.c engine/fox_codegen.c engine/foxvm.c engine/fox_pkg.c engine/fox_conc.c engine/fox_ffi.c engine/fox_ome.c engine/fox_ome_x64.S engine/fox_lsp.c
SRC = $(LIB_SRC) engine/foxvc_cli.c
HEADERS = engine/fox_core.h
BIN = bin/foxvc
ASAN_BIN = bin/foxvc-asan
ADV_BIN = bin/adversarial-asan

PREFIX ?= /usr/local
BINDIR ?= $(PREFIX)/bin

all: $(BIN)

$(BIN): $(SRC) $(HEADERS)
	@mkdir -p bin
	$(CC) $(CFLAGS) $(SRC) -o $(BIN) $(LDFLAGS)
	@ln -sf foxvc bin/mit
	@echo "✓ Compiled FoxVC native binary: $(BIN) (+ bin/mit)"

release: $(SRC) $(HEADERS)
	@mkdir -p bin
	$(CC) $(RELEASE_CFLAGS) $(SRC) -o $(BIN) $(LDFLAGS)
	@ln -sf foxvc bin/mit
	@echo "✓ Compiled hardened release binary: $(BIN)"

asan: $(ASAN_BIN)

$(ASAN_BIN): $(SRC) $(HEADERS)
	@mkdir -p bin
	$(CC) $(ASAN_CFLAGS) $(SRC) -o $(ASAN_BIN) $(LDFLAGS)
	@echo "✓ Compiled ASan+UBSan binary: $(ASAN_BIN)"

$(ADV_BIN): $(LIB_SRC) $(HEADERS) tests/adversarial_test.c
	@mkdir -p bin
	$(CC) $(ASAN_CFLAGS) $(LIB_SRC) tests/adversarial_test.c -o $(ADV_BIN) $(LDFLAGS)
	@echo "✓ Compiled ASan+UBSan adversarial suite: $(ADV_BIN)"

asan-test: $(ASAN_BIN) $(ADV_BIN)
	@FOXVC=$(CURDIR)/$(ASAN_BIN) bash tests/run_tests.sh
	@$(ASAN_BIN) test tests/test_concurrency.fox
	@$(ASAN_BIN) test tests/test_ffi.fox
	@$(ADV_BIN)

shared: engine/foxvm.so

engine/foxvm.so: engine/foxvm.c $(HEADERS)
	$(CC) -O3 -shared -fPIC engine/foxvm.c -o engine/foxvm.so $(LDFLAGS)
	@echo "✓ Built native shared library: engine/foxvm.so"

install: $(BIN)
	@mkdir -p $(DESTDIR)$(BINDIR)
	install -m 755 $(BIN) $(DESTDIR)$(BINDIR)/foxvc
	ln -sf foxvc $(DESTDIR)$(BINDIR)/mit
	@echo "✓ Successfully installed foxvc + mit to $(DESTDIR)$(BINDIR)"

uninstall:
	rm -f $(DESTDIR)$(BINDIR)/foxvc
	@echo "✓ Uninstalled $(DESTDIR)$(BINDIR)/foxvc"

test: $(BIN)
	@bash tests/run_tests.sh

clean:
	rm -rf bin/foxvc bin/foxvc-asan bin/adversarial-asan bin/mit engine/foxvm.so
	@echo "✓ Build artifacts cleaned."

.PHONY: all release asan asan-test shared install uninstall test clean
