# ============================================================================
# FoxVC Standalone Native C Toolchain Makefile
# Pure C implementation: Zero dependencies, sub-5ms startup, bare-metal speed
# ============================================================================

CC ?= gcc
CFLAGS ?= -O3 -Wall -Wextra -Werror -Iengine -DFOX_ENABLE_CONCURRENCY
LDFLAGS ?= -lm -lpthread

SRC = engine/fox_lexer.c engine/fox_parser.c engine/fox_codegen.c engine/foxvm.c engine/fox_pkg.c engine/fox_conc.c engine/fox_lsp.c engine/foxvc_cli.c
HEADERS = engine/fox_core.h
BIN = bin/foxvc

PREFIX ?= /usr/local
BINDIR ?= $(PREFIX)/bin

all: $(BIN)

$(BIN): $(SRC) $(HEADERS)
	@mkdir -p bin
	$(CC) $(CFLAGS) $(SRC) -o $(BIN) $(LDFLAGS)
	@ln -sf foxvc bin/mit
	@echo "✓ Compiled FoxVC native binary: $(BIN) (+ bin/mit)"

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
	rm -rf bin/foxvc engine/foxvm.so
	@echo "✓ Build artifacts cleaned."

.PHONY: all shared install uninstall test clean
