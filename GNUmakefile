include vars.mk

EXE := $(BIN_DIR)/me7sum$(EXE_EXT)
LIB := $(BIN_DIR)/$(LIB_BASENAME)

.PHONY : all clean distclean test test-valgrind test-mutate
all: $(EXE) $(LIB)

clean:
	$(ECHO) Deleting $(OBJ) $(DEPS) $(LIB_OBJ) $(LIB_DEPS) $(EXE) $(LIB) $(WIN_DIR) ...
	$(DEBUG)-$(RM) $(OBJ) $(DEPS) $(LIB_OBJ) $(LIB_DEPS) $(EXE) $(LIB)
ifneq (,$(WIN_DIR))
	$(DEBUG)-$(RM) -r $(WIN_DIR)
endif

distclean: clean
	$(RM) -r $(BUILD_DIR)
	find . \( -name '*.[do]' -o -name '*.obj' -o -name '*.zip' -o -name '*.tar.gz' \) -delete
	find . \( -name '*.a' -not -path './mpir/*' \) -delete
	$(RM) -r corpus bins me7sum # old binaries, bins/, and corpus

test: $(EXE) $(LIB)
	ME7SUM=$(EXE) ./scripts/test.py
	ME7SUM=$(EXE) ME7LIB=$(LIB) ./scripts/plugin-test.py

# Not part of test. One checksums=ok image per M/ME family.
# Valgrind when it exists, otherwise an ASan build.
# If neither is available, say so and exit 0.
test-valgrind:
	@imgs=$$(python3 ./scripts/valgrind-images.py) || exit 1; \
	if command -v valgrind >/dev/null 2>&1; then \
		$(MAKE) $(EXE); \
		for i in $$imgs; do \
			echo $$i; \
			valgrind --error-exitcode=1 --leak-check=full $(EXE) $$i || exit 1; \
		done; \
	elif $(MAKE) SYS_SUFFIX=-asan \
		CASAN="-fsanitize=address,undefined -fno-sanitize=alignment" \
		LASAN="-fsanitize=address,undefined"; then \
		asan=$(BUILD_DIR)/$(SYS)-asan/bin/me7sum$(EXE_EXT); \
		if ! python3 -c 'import subprocess,sys; subprocess.run([sys.argv[1], "-V"], timeout=8, check=True)' $$asan; then \
			echo "sanitizer runtime did not start"; \
			exit 0; \
		fi; \
		for i in $$imgs; do \
			echo $$i; \
			$$asan $$i || exit 1; \
		done; \
	else \
		echo "no valgrind and no sanitizer"; \
		exit 0; \
	fi

test-mutate: $(EXE)
	ME7SUM=$(EXE) ./scripts/mutate-test.py

# corpus: fetch the private ecu-corpus submodule at its pinned commit (needs access)
# corpus-bump: move it to the ecu-corpus head (commit it yourself)
.PHONY: corpus corpus-bump bump
corpus ecu-corpus/corpus.tsv:
	git submodule update --init --checkout --depth 1 ecu-corpus

bump corpus-bump:
	git submodule update --init --checkout --remote --depth 1 ecu-corpus
	@git -C ecu-corpus log -1 --format='corpus now at %h %s'
	@git status --short ecu-corpus

.PHONY: mingw mingw32
# MinGW 64-bit
mingw:
	SYS=x86_64-w64-mingw32 make

# Legacy MinGW 32-bit
mingw32:
	SYS=i686-w64-mingw32 make

# Target/platform-specific build and packaging
ifneq (,$(findstring cygwin, $(NATIVE_SYS)))
# Cygwin only
.PHONY: win
# Native Windows build with nmake
# Always clean first, we don't have dependencies in nmake
# We can't use "./build.cmd clean" because of odd vcvarsall.bat behavior
win:
	$(RM) -r $(WIN_DIR)
	./build.cmd
PACKAGE = me7sum-$(GIT_VERSION)-win.zip
PACKAGE_FILES += ME7Check.exe
else # !Cygwin
PACKAGE = me7sum-$(GIT_VERSION)-$(UNAME).tar.gz
endif # !Cygwin

include rules.mk
# vim: set ts=8:
