# Build environment
# SYS is the target triplet. Override it to cross-compile (see mingw targets).
#NATIVE_SYS := $(shell gcc -dumpmachine 2>/dev/null)
# Darwin does really dumb things like add trailing semver
NATIVE_SYS := $(shell $(CC) -dumpmachine | sed 's/[0-9.]*$$//')
SYS	?= $(NATIVE_SYS)

UNAME_S	:= $(shell uname -s)
UNAME_Darwin = macos
UNAME_Linux = linux
UNAME := $(UNAME_$(UNAME_S))

# Version for --version et al
GIT_VERSION := $(shell sh -c 'git describe --tags --abbrev=4 --dirty --always')

# Tools
RM	:= rm -f
CP	:= cp -f
AR	:= ar rcs
ECHO	:= @echo

# Sanitizers. Empty unless an ASan build sets them. SYS_SUFFIX keeps those
# objects out of the normal tree. .compiler_flags records only CDEFS.
SYS_SUFFIX ?=
#CASAN	:= -fsanitize=address -fsanitize=undefined -fno-sanitize=alignment
#LASAN	:= -lasan -lubsan

# Compiler flags. One build directory, so -I. is the repo root.
CFLAGS	+= -Wall -O2 -g -Werror -MD -I. $(CASAN) $(CDEFS)
CDEFS	+= -D__GIT_VERSION=\"$(GIT_VERSION)\"

# Source files
SRC := $(wildcard *.c) $(wildcard csum/*.c) $(wildcard family/*.c)

# Build directory structure
BUILD_DIR := build
OBJ_DIR = $(BUILD_DIR)/$(SYS)$(SYS_SUFFIX)/obj
BIN_DIR = $(BUILD_DIR)/$(SYS)$(SYS_SUFFIX)/bin
STAGE_DIR = $(BUILD_DIR)/stage
OBJ     = $(patsubst %.c, $(OBJ_DIR)/%.o, $(SRC))
DEPS    = $(patsubst %.c, $(OBJ_DIR)/%.d, $(SRC))

# Shared library. Unix tests dlopen it. The executable does not.
PLUGIN_SRC := plugin/slots.c plugin/tunerpro.c
ifneq (,$(findstring mingw,$(SYS)))
LIB_BASENAME := me7sum.dll
else ifeq ($(UNAME_S),Darwin)
LIB_BASENAME := libme7sum.dylib
else
LIB_BASENAME := libme7sum.so
endif
LIB_OBJ = $(patsubst %.c,$(OBJ_DIR)/pic/%.o,$(SRC) $(PLUGIN_SRC))
LIB_DEPS = $(patsubst %.c,$(OBJ_DIR)/pic/%.d,$(SRC) $(PLUGIN_SRC))

# nmake writes every MSVC output under build/msvc.
ifneq (,$(findstring cygwin,$(NATIVE_SYS)))
WIN_DIR := $(BUILD_DIR)/msvc
endif

# Files to include in the package
PACKAGE_FILES_Linux := ME7Check_linux
PACKAGE_FILES := $(PACKAGE_FILES_$(UNAME_S)) README.md

# Native compiler, or $(SYS)-gcc when cross-compiling.
ifeq ($(SYS),$(NATIVE_SYS))
  CC	= gcc
  LD	= gcc
else
  CC	= $(SYS)-gcc
  LD	= $(SYS)-gcc
endif

# Target class. Check mingw before cygwin; a triplet does not contain both.
ifneq (,$(findstring mingw,$(SYS)))
  # Bundled static GMP in mpir/, then switch back so later libs stay dynamic.
  EXE_EXT := .exe
  GMP	?= gmp-$(SYS)
  LIBS	+= ws2_32
  SRC	+= os/pgetopt.c
  ifeq ($(GMP),gmp-$(SYS))
    LDFLAGS += -Lmpir
  endif
  LDFLAGS += $(LASAN) -Wl,-Bstatic -l$(GMP) -Wl,-Bdynamic
else
  # Linux, Cygwin, macOS: system GMP.
  GMP_CFLAGS := $(shell pkg-config --cflags gmp 2>/dev/null)
  GMP_LIBS   := $(shell pkg-config --libs gmp 2>/dev/null)
  ifeq ($(strip $(GMP_LIBS)),)
    GMP_PREFIX := $(shell brew --prefix gmp 2>/dev/null)
    ifneq ($(strip $(GMP_PREFIX)),)
      GMP_CFLAGS := -I$(GMP_PREFIX)/include
      GMP_LIBS   := -L$(GMP_PREFIX)/lib -lgmp
    else
      GMP_LIBS   := -lgmp
    endif
  endif
  CFLAGS  += $(GMP_CFLAGS)
  LDFLAGS += $(LASAN) $(GMP_LIBS)
  ifneq (,$(findstring cygwin,$(SYS)))
    EXE_EXT := .exe
  endif
endif
# vim: set ts=8:
