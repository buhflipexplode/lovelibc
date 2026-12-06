#
# Portable POSIX Makefile for lovelibc (compatible with any POSIX-compliant make)
#
# Run ./configure before running make.
# Use config.mak (or command-line arguments) to override build variables.
#

all: _default

.OBJDIR: .

srcdir = .
exec_prefix = /usr/local
bindir = $(exec_prefix)/bin

prefix = /usr/local/musl
includedir = $(prefix)/include
libdir = $(prefix)/lib
syslibdir = /lib

MALLOC_DIR = mallocng

LDFLAGS =
LDFLAGS_AUTO =
LIBCC = -lgcc
CPPFLAGS =
CFLAGS =
CFLAGS_AUTO = -Os -pipe
CFLAGS_C99FSE = -std=c99 -ffreestanding -nostdinc
CFLAGS_MEMOPS =
CFLAGS_NOSSP =

CFLAGS_ALL = $(CFLAGS_C99FSE) -D_XOPEN_SOURCE=700 -I$(srcdir)/arch/$(ARCH) -I$(srcdir)/arch/generic -Iobj/src/internal -I$(srcdir)/src/include -I$(srcdir)/src/internal -Iobj/include -I$(srcdir)/include $(CPPFLAGS) $(CFLAGS_AUTO) $(CFLAGS) -U_FORTIFY_SOURCE
LDFLAGS_ALL = $(LDFLAGS_AUTO) $(LDFLAGS)

AR = $(CROSS_COMPILE)ar
RANLIB = $(CROSS_COMPILE)ranlib
INSTALL = $(srcdir)/tools/install.sh

AOBJS = $(LIBC_OBJS)
STATIC_LIBS = lib/libc.a
SHARED_LIBS = lib/libc.so
TOOL_LIBS = lib/musl-gcc.specs
ALL_TOOLS = obj/musl-gcc

WRAPCC_GCC = gcc
WRAPCC_CLANG = clang

LDSO_NAME = ld-lovelibc
LDSO_PATHNAME = $(syslibdir)/$(LDSO_NAME)-$(ARCH)$(SUBARCH).so.1

DEFAULT_TARGET = no-config

-include config.mak
-include rules.mak

_default: $(DEFAULT_TARGET)

no-config:
	@echo "Please run ./configure before running make."
	@exit 1

clean:
	rm -rf obj lib

distclean: clean
	rm -f config.mak rules.mak

.PHONY: all _default no-config clean distclean install install-libs install-headers install-tools install-compat-links install-coexist
