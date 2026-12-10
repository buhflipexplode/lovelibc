#!/bin/sh
# Generate portable POSIX make rules (rules.mak) from config.mak.
# Works with any POSIX-compliant make implementation.
set -eu

CONFIG="${1:-config.mak}"
OUT="${2:-rules.mak}"

if [ ! -f "$CONFIG" ]; then
	echo "genmake.sh: $CONFIG not found" >&2
	exit 1
fi

get_var_from() {
	awk -v k="$2" '
		$0 ~ "^" k "[ \t]*=" {
			v = $0
			sub("^" k "[ \t]*=[ \t]*", "", v)
			val = v
		}
		END { print val }
	' "$1"
}

get_var() {
	get_var_from "$CONFIG" "$1"
}

srcdir=$(get_var srcdir)
ARCH=$(get_var ARCH)
MALLOC_DIR=$(get_var MALLOC_DIR)
OPTIMIZE_GLOBS=$(get_var OPTIMIZE_GLOBS)
ADD_CFI=$(get_var ADD_CFI)

[ -n "$srcdir" ] || srcdir="."
[ -n "$MALLOC_DIR" ] || MALLOC_DIR="mi-nano"

if [ -z "$ARCH" ]; then
	echo "genmake.sh: ARCH is empty in $CONFIG" >&2
	exit 1
fi

COMPAT_SRC_DIRS=""
if [ -f "$srcdir/arch/$ARCH/arch.mak" ]; then
	COMPAT_SRC_DIRS=$(get_var_from "$srcdir/arch/$ARCH/arch.mak" COMPAT_SRC_DIRS)
fi

# Collect source directories (matching original SRC_DIRS)
src_dirs=""
for d in "$srcdir"/src/*; do
	[ -d "$d" ] || continue
	rel="${d#$srcdir/}"
	src_dirs="$src_dirs $rel"
done
for extra in "src/malloc/$MALLOC_DIR" crt ldso $COMPAT_SRC_DIRS; do
	[ -d "$srcdir/$extra" ] && src_dirs="$src_dirs $extra"
done

# Collect OPTIMIZE_SRCS (relative paths like src/string/memcpy.c)
opt_list=""
if [ -n "$OPTIMIZE_GLOBS" ]; then
	for g in $OPTIMIZE_GLOBS; do
		for f in "$srcdir"/src/$g; do
			[ -f "$f" ] || continue
			rel="${f#$srcdir/}"
			opt_list="$opt_list $rel"
		done
	done
fi

# Collect base and arch sources as newline-separated records:
#   A  <rel_src>          (arch-specific source)
#   B  <rel_src>          (base source)
#   LH <sub_dir> <rel_h>  (subsystem-local internal header)
# Plus public headers:
#   H* <dst_rel> <src_expr>
collect_inputs() {
	for d in $src_dirs; do
		for f in "$srcdir/$d"/*.c; do
			[ -f "$f" ] || continue
			printf 'B %s\n' "${f#$srcdir/}"
		done
		for f in "$srcdir/$d"/*.h; do
			[ -f "$f" ] || continue
			printf 'LH %s %s\n' "$d" "${f#$srcdir/}"
		done
		if [ -d "$srcdir/$d/$ARCH" ]; then
			for ext in s S c; do
				for f in "$srcdir/$d/$ARCH"/*."$ext"; do
					[ -f "$f" ] || continue
					printf 'A %s\n' "${f#$srcdir/}"
				done
			done
		fi
	done

	# Headers: arch bits > generic bits > include/*.h & include/*/*.h
	for f in "$srcdir/arch/$ARCH/bits"/*.h; do
		[ -f "$f" ] || continue
		base="${f##*/}"
		printf 'HA bits/%s $(srcdir)/arch/$(ARCH)/bits/%s\n' "$base" "$base"
	done
	for f in "$srcdir/arch/generic/bits"/*.h; do
		[ -f "$f" ] || continue
		base="${f##*/}"
		printf 'HG bits/%s $(srcdir)/arch/generic/bits/%s\n' "$base" "$base"
	done
	for f in "$srcdir/include"/*.h; do
		[ -f "$f" ] || continue
		base="${f##*/}"
		printf 'HI %s $(srcdir)/include/%s\n' "$base" "$base"
	done
	for d in "$srcdir/include"/*; do
		[ -d "$d" ] || continue
		sub="${d##*/}"
		for f in "$d"/*.h; do
			[ -f "$f" ] || continue
			base="${f##*/}"
			printf 'HI %s/%s $(srcdir)/include/%s/%s\n' "$sub" "$base" "$sub" "$base"
		done
	done
}

# Check version.h prerequisites
version_deps=""
[ -e "$srcdir/VERSION" ] && version_deps="$version_deps \$(srcdir)/VERSION"
[ -e "$srcdir/.git" ] && version_deps="$version_deps \$(srcdir)/.git"

tmp_out="${OUT}.tmp.$$"
trap 'rm -f "$tmp_out"' EXIT INT TERM HUP

collect_inputs | LC_ALL=C awk \
	-v arch="$ARCH" \
	-v add_cfi="$ADD_CFI" \
	-v opt_list="$opt_list" \
	-v version_deps="$version_deps" '
function dirname(p,    s) {
	s = p
	sub("/[^/]+$", "", s)
	return (s == p) ? "." : s
}
function basename(p,    s) {
	s = p
	sub("^.*/", "", s)
	return s
}
function strip_ext(p,    s) {
	s = p
	sub("\\.[^./]+$", "", s)
	return s
}
function ext_of(p,    s) {
	s = p
	sub("^.*\\.", "", s)
	return s
}
function sort_arr(arr, n,    i, j, tmp, gap) {
	# Shell sort (O(n log^2 n), fast for ~2000 items in POSIX awk)
	gap = int(n / 2)
	while (gap > 0) {
		for (i = gap + 1; i <= n; i++) {
			tmp = arr[i]
			for (j = i; j > gap && arr[j - gap] > tmp; j -= gap)
				arr[j] = arr[j - gap]
			arr[j] = tmp
		}
		gap = int(gap / 2)
	}
}
BEGIN {
	n_opt = split(opt_list, oa, /[ \t]+/)
	for (i = 1; i <= n_opt; i++) {
		if (oa[i] != "") is_opt[oa[i]] = 1
	}

	memops["memcpy.o"] = 1
	memops["memmove.o"] = 1
	memops["memcmp.o"] = 1
	memops["memset.o"] = 1

	nossp["__libc_start_main.o"] = 1
	nossp["__init_tls.o"] = 1
	nossp["__stack_chk_fail.o"] = 1
	nossp["__set_thread_area.o"] = 1
	nossp["syscall.o"] = 1
	nossp["arch_prctl.o"] = 1
	nossp["syscall_ret.o"] = 1
	nossp["memset.o"] = 1
	nossp["memcpy.o"] = 1

	arch_pat = "/" arch "/"
	n_arch = 0
	n_base = 0
}
$1 == "A" {
	src = $2
	obj = strip_ext(src) ".o"
	# Precedence .s > .S > .c (inputs arrive in that order)
	if (!(obj in arch_src)) {
		arch_src[obj] = src
		arch_objs[++n_arch] = obj
		repl = obj
		sub(arch_pat, "/", repl)
		replaced[repl] = 1
	}
	next
}
$1 == "B" {
	src = $2
	obj = strip_ext(src) ".o"
	if (!(obj in base_src)) {
		base_src[obj] = src
		base_objs[++n_base] = obj
	}
	next
}
$1 == "LH" {
	dir_hdrs[$2] = dir_hdrs[$2] " $(srcdir)/" $3
	next
}
$1 == "HA" {
	hdr_src[$2] = $3
	hdr_pri[$2] = 3
	next
}
$1 == "HG" {
	if (hdr_pri[$2] < 2) {
		hdr_src[$2] = $3
		hdr_pri[$2] = 2
	}
	next
}
$1 == "HI" {
	if (hdr_pri[$2] < 1) {
		hdr_src[$2] = $3
		hdr_pri[$2] = 1
	}
	next
}
END {
	# Merge arch + non-replaced base objects
	n_all = 0
	for (i = 1; i <= n_arch; i++) {
		o = arch_objs[i]
		key = "obj/" o
		if (!(key in obj_src)) {
			obj_src[key] = arch_src[o]
			all_objs[++n_all] = key
		}
	}
	for (i = 1; i <= n_base; i++) {
		o = base_objs[i]
		if (o in replaced) continue
		key = "obj/" o
		if (!(key in obj_src)) {
			obj_src[key] = base_src[o]
			all_objs[++n_all] = key
		}
	}
	sort_arr(all_objs, n_all)

	n_libc = 0; n_ldso = 0; n_crt = 0
	dirs["lib"] = 1
	dirs["obj"] = 1
	dirs["obj/include"] = 1
	dirs["obj/include/bits"] = 1
	dirs["obj/src/internal"] = 1

	for (i = 1; i <= n_all; i++) {
		o = all_objs[i]
		dirs[dirname(o)] = 1
		if (index(o, "obj/src/") == 1 || index(o, "obj/compat/") == 1) {
			libc_objs[++n_libc] = o
		} else if (index(o, "obj/ldso/") == 1) {
			lo = o; sub("\\.o$", ".lo", lo)
			ldso_objs[++n_ldso] = lo
			ldso_src[lo] = obj_src[o]
		} else if (index(o, "obj/crt/") == 1) {
			crt_objs[++n_crt] = o
		}
	}

	# Add generated headers to install map (highest priority)
	hdr_src["bits/alltypes.h"] = "obj/include/bits/alltypes.h"
	hdr_src["bits/syscall.h"] = "obj/include/bits/syscall.h"

	n_hdrs = 0
	for (h in hdr_src) hdr_keys[++n_hdrs] = h
	sort_arr(hdr_keys, n_hdrs)

	n_dirs = 0
	for (d in dirs) dir_list[++n_dirs] = d
	sort_arr(dir_list, n_dirs)

	print "# Generated by tools/genmake.sh from config.mak - do not edit."
	print ""

	printf "GENH = obj/include/bits/alltypes.h obj/include/bits/syscall.h\n"
	printf "GENH_INT = obj/src/internal/version.h\n"
	printf "IMPH = $(srcdir)/src/internal/stdio_impl.h $(srcdir)/src/internal/pthread_impl.h $(srcdir)/src/internal/locale_impl.h $(srcdir)/src/internal/libc.h\n"
	print ""

	printf "LIBC_OBJS ="
	for (i = 1; i <= n_libc; i++) printf " \\\n\t%s", libc_objs[i]
	printf "\n\n"

	printf "LOBJS ="
	for (i = 1; i <= n_libc; i++) {
		lo = libc_objs[i]; sub("\\.o$", ".lo", lo)
		printf " \\\n\t%s", lo
	}
	printf "\n\n"

	printf "LDSO_OBJS ="
	for (i = 1; i <= n_ldso; i++) printf " \\\n\t%s", ldso_objs[i]
	printf "\n\n"

	printf "CRT_OBJS ="
	for (i = 1; i <= n_crt; i++) printf " \\\n\t%s", crt_objs[i]
	printf "\n\n"

	printf "CRT_LIBS ="
	for (i = 1; i <= n_crt; i++) {
		printf " lib/%s", basename(crt_objs[i])
	}
	printf "\n"
	printf "EMPTY_LIBS = lib/libm.a lib/librt.a lib/libpthread.a lib/libcrypt.a lib/libutil.a lib/libxnet.a lib/libresolv.a lib/libdl.a\n"
	printf "ALL_LIBS = $(CRT_LIBS) $(STATIC_LIBS) $(SHARED_LIBS) $(EMPTY_LIBS) $(TOOL_LIBS)\n"
	printf "DEFAULT_TARGET = $(ALL_LIBS) $(ALL_TOOLS)\n"
	print ""

	printf "OBJ_DIRS ="
	for (i = 1; i <= n_dirs; i++) printf " %s", dir_list[i]
	printf "\n\n"

	print "obj/.dirs:"
	print "\tmkdir -p $(OBJ_DIRS)"
	print "\t@: > obj/.dirs"
	print ""

	print "obj/include/bits/alltypes.h: $(srcdir)/arch/$(ARCH)/bits/alltypes.h.in $(srcdir)/include/alltypes.h.in $(srcdir)/tools/mkalltypes.sed obj/.dirs"
	print "\tsed -f $(srcdir)/tools/mkalltypes.sed $(srcdir)/arch/$(ARCH)/bits/alltypes.h.in $(srcdir)/include/alltypes.h.in > $@"
	print ""

	print "obj/include/bits/syscall.h: $(srcdir)/arch/$(ARCH)/bits/syscall.h.in obj/.dirs"
	print "\tcp $(srcdir)/arch/$(ARCH)/bits/syscall.h.in $@"
	print "\tsed -n -e s/__NR_/SYS_/p < $(srcdir)/arch/$(ARCH)/bits/syscall.h.in >> $@"
	print ""

	printf "obj/src/internal/version.h:%s obj/.dirs\n", version_deps
	print "\tprintf \x27#define VERSION \"%s\"\\n\x27 \"$$(cd $(srcdir); sh tools/version.sh)\" > $@"
	print ""

	# Extra dependencies not covered by $(IMPH) or directory-local headers
	extra_dep["obj/src/internal/version.o"] = " obj/src/internal/version.h"
	extra_dep["obj/src/internal/version.lo"] = " obj/src/internal/version.h"
	extra_dep["obj/src/unistd/closefrom.o"] = " $(srcdir)/src/internal/closefrom_impl.h"
	extra_dep["obj/src/unistd/closefrom.lo"] = " $(srcdir)/src/internal/closefrom_impl.h"
	extra_dep["obj/src/process/posix_spawn.o"] = " $(srcdir)/src/internal/closefrom_impl.h"
	extra_dep["obj/src/process/posix_spawn.lo"] = " $(srcdir)/src/internal/closefrom_impl.h"
	extra_dep["obj/crt/rcrt1.o"] = " $(srcdir)/src/internal/dynlink.h $(srcdir)/arch/$(ARCH)/reloc.h $(srcdir)/arch/$(ARCH)/crt_arch.h $(srcdir)/ldso/dlstart.c"
	extra_dep["obj/crt/crt1.o"] = " $(srcdir)/arch/$(ARCH)/crt_arch.h"
	extra_dep["obj/crt/Scrt1.o"] = " $(srcdir)/arch/$(ARCH)/crt_arch.h"
	extra_dep["obj/ldso/dlstart.lo"] = " $(srcdir)/arch/$(ARCH)/crt_arch.h"

	# Emit rules for LIBC_OBJS (.o and .lo)
	for (i = 1; i <= n_libc; i++) {
		o = libc_objs[i]
		lo = o; sub("\\.o$", ".lo", lo)
		src = obj_src[o]
		ext = ext_of(src)
		bn = basename(o)
		sub_dir = dirname(o); sub("^obj/", "", sub_dir)

		flags = ""
		if (src in is_opt) flags = flags " -O3"
		if (bn in memops) flags = flags " $(CFLAGS_MEMOPS)"
		if (bn in nossp || index(src, "src/malloc/") == 1) flags = flags " $(CFLAGS_NOSSP)"

		deps = "$(srcdir)/" src
		if (ext == "c") deps = deps " $(GENH) $(IMPH)" dir_hdrs[sub_dir]
		deps = deps " obj/.dirs"

		# .o rule
		printf "%s: %s%s\n", o, deps, extra_dep[o]
		if (ext == "s" && add_cfi == "yes") {
			printf "\tLC_ALL=C awk -f $(srcdir)/tools/add-cfi.common.awk -f $(srcdir)/tools/add-cfi.$(ARCH).awk $(srcdir)/%s | $(CC) $(CFLAGS_ALL)%s -x assembler -c -o $@ -\n", src, flags
		} else {
			printf "\t$(CC) $(CFLAGS_ALL)%s -c -o $@ $(srcdir)/%s\n", flags, src
		}

		# .lo rule
		printf "%s: %s%s\n", lo, deps, extra_dep[lo]
		if (ext == "s" && add_cfi == "yes") {
			printf "\tLC_ALL=C awk -f $(srcdir)/tools/add-cfi.common.awk -f $(srcdir)/tools/add-cfi.$(ARCH).awk $(srcdir)/%s | $(CC) $(CFLAGS_ALL)%s -fPIC -x assembler -c -o $@ -\n", src, flags
		} else {
			printf "\t$(CC) $(CFLAGS_ALL)%s -fPIC -c -o $@ $(srcdir)/%s\n", flags, src
		}
	}

	# Emit rules for LDSO_OBJS (.lo only)
	for (i = 1; i <= n_ldso; i++) {
		lo = ldso_objs[i]
		src = ldso_src[lo]
		ext = ext_of(src)
		flags = " $(CFLAGS_NOSSP) -fPIC"
		deps = "$(srcdir)/" src
		if (ext == "c") deps = deps " $(GENH) $(IMPH) $(srcdir)/src/internal/dynlink.h $(srcdir)/arch/$(ARCH)/reloc.h" dir_hdrs["ldso"]
		deps = deps " obj/.dirs"
		printf "%s: %s%s\n", lo, deps, extra_dep[lo]
		if (ext == "s" && add_cfi == "yes") {
			printf "\tLC_ALL=C awk -f $(srcdir)/tools/add-cfi.common.awk -f $(srcdir)/tools/add-cfi.$(ARCH).awk $(srcdir)/%s | $(CC) $(CFLAGS_ALL)%s -x assembler -c -o $@ -\n", src, flags
		} else {
			printf "\t$(CC) $(CFLAGS_ALL)%s -c -o $@ $(srcdir)/%s\n", flags, src
		}
	}

	# Emit rules for CRT_OBJS (.o) and lib/*.o copies
	for (i = 1; i <= n_crt; i++) {
		o = crt_objs[i]
		src = obj_src[o]
		ext = ext_of(src)
		flags = " $(CFLAGS_NOSSP) -DCRT"
		if (o == "obj/crt/Scrt1.o" || o == "obj/crt/rcrt1.o") flags = flags " -fPIC"
		deps = "$(srcdir)/" src
		if (ext == "c") deps = deps " $(GENH) $(IMPH)"
		deps = deps " obj/.dirs"
		printf "%s: %s%s\n", o, deps, extra_dep[o]
		if (ext == "s" && add_cfi == "yes") {
			printf "\tLC_ALL=C awk -f $(srcdir)/tools/add-cfi.common.awk -f $(srcdir)/tools/add-cfi.$(ARCH).awk $(srcdir)/%s | $(CC) $(CFLAGS_ALL)%s -x assembler -c -o $@ -\n", src, flags
		} else {
			printf "\t$(CC) $(CFLAGS_ALL)%s -c -o $@ $(srcdir)/%s\n", flags, src
		}
		printf "lib/%s: %s obj/.dirs\n", basename(o), o
		printf "\tcp %s $@\n", o
	}
	print ""

	# Library link / archive rules
	print "lib/libc.so: $(LOBJS) $(LDSO_OBJS) obj/.dirs"
	print "\t$(CC) $(CFLAGS_ALL) $(LDFLAGS_ALL) -nostdlib -shared \\"
	print "\t-Wl,-e,_dlstart -Wl,-soname,libc.so -o $@ $(LOBJS) $(LDSO_OBJS) $(LIBCC)"
	print ""

	print "lib/libc.a: $(AOBJS) obj/.dirs"
	print "\trm -f $@"
	print "\t$(AR) rc $@ $(AOBJS)"
	print "\t$(RANLIB) $@"
	print ""

	print "$(EMPTY_LIBS): obj/.dirs"
	print "\trm -f $@"
	print "\t$(AR) rc $@"
	print ""

	# Tool rules
	print "lib/musl-gcc.specs: $(srcdir)/tools/musl-gcc.specs.sh config.mak obj/.dirs"
	print "\tsh $(srcdir)/tools/musl-gcc.specs.sh \"$(includedir)\" \"$(libdir)\" \"$(LDSO_PATHNAME)\" > $@"
	print ""

	print "obj/musl-gcc: config.mak obj/.dirs"
	print "\tprintf \x27#!/bin/sh\\nexec \"$${REALGCC:-$(WRAPCC_GCC)}\" \"$$@\" -specs \"%s/musl-gcc.specs\"\\n\x27 \"$(libdir)\" > $@"
	print "\tchmod +x $@"
	print ""

	clang_tools[1] = "musl-clang"
	clang_tools[2] = "ld.musl-clang"
	clang_tools[3] = "lovelibc-clang"
	clang_tools[4] = "ld.lovelibc-clang"
	clang_tools[5] = "lovelibc-clang++"
	for (i = 1; i <= 5; i++) {
		t = clang_tools[i]
		printf "obj/%s: $(srcdir)/tools/%s.in config.mak obj/.dirs\n", t, t
		printf "\tsed -e \x27s!@CC@!$(WRAPCC_CLANG)!g\x27 -e \x27s!@PREFIX@!$(prefix)!g\x27 -e \x27s!@INCDIR@!$(includedir)!g\x27 -e \x27s!@LIBDIR@!$(libdir)!g\x27 -e \x27s!@LDSO@!$(LDSO_PATHNAME)!g\x27 $(srcdir)/tools/%s.in > $@\n", t
		print "\tchmod +x $@"
		print ""
	}

	print "obj/lovelibc-run: $(srcdir)/tools/lovelibc-run.in config.mak obj/.dirs"
	print "\tsed -e \x27s!@LDSO@!$(LDSO_PATHNAME)!g\x27 -e \x27s!@LIBDIR@!$(libdir)!g\x27 $(srcdir)/tools/lovelibc-run.in > $@"
	print "\tchmod +x $@"
	print ""

	# Install rules (portable POSIX sh, dynamic DESTDIR/libdir/includedir/bindir)
	print "install-libs: $(ALL_LIBS)"
	print "\t@set -e; set -- $(ALL_LIBS); for f do \\"
	print "\t\tcase \"$$f\" in *.so) m=755 ;; *) m=644 ;; esac; \\"
	print "\t\t$(INSTALL) -D -m $$m \"$$f\" \"$(DESTDIR)$(libdir)/$${f#lib/}\"; \\"
	print "\tdone; \\"
	print "\tif [ -n \"$(SHARED_LIBS)\" ]; then \\"
	print "\t\tldso_dst=\"$(DESTDIR)$(LDSO_PATHNAME)\"; \\"
	print "\t\tldso_dir=\"$${ldso_dst%/*}\"; \\"
	print "\t\t[ \"$$ldso_dir\" != \"$$ldso_dst\" ] || ldso_dir=.; \\"
	print "\t\tmkdir -p \"$$ldso_dir\"; \\"
	print "\t\tphys_lib=$$(CDPATH= cd -P -- \"$(DESTDIR)$(libdir)\" && pwd); \\"
	print "\t\tphys_ldr=$$(CDPATH= cd -P -- \"$$ldso_dir\" && pwd); \\"
	print "\t\tif [ \"$$phys_ldr\" = \"$$phys_lib\" ]; then \\"
	print "\t\t\tldso_tgt=libc.so; \\"
	print "\t\telse \\"
	print "\t\t\ta=\"$${phys_ldr#/}\"; b=\"$${phys_lib#/}\"; \\"
	print "\t\t\twhile [ -n \"$$a\" ] && [ -n \"$$b\" ]; do \\"
	print "\t\t\t\tcase \"$$a\" in */*) ha=\"$${a%%/*}\"; ta=\"$${a#*/}\" ;; *) ha=\"$$a\"; ta=\"\" ;; esac; \\"
	print "\t\t\t\tcase \"$$b\" in */*) hb=\"$${b%%/*}\"; tb=\"$${b#*/}\" ;; *) hb=\"$$b\"; tb=\"\" ;; esac; \\"
	print "\t\t\t\t[ \"$$ha\" = \"$$hb\" ] || break; \\"
	print "\t\t\t\ta=\"$$ta\"; b=\"$$tb\"; \\"
	print "\t\t\tdone; \\"
	print "\t\t\tldso_tgt=\"\"; \\"
	print "\t\t\twhile [ -n \"$$a\" ]; do \\"
	print "\t\t\t\tcase \"$$a\" in */*) a=\"$${a#*/}\" ;; *) a=\"\" ;; esac; \\"
	print "\t\t\t\tldso_tgt=\"$${ldso_tgt:+$${ldso_tgt}/}..\"; \\"
	print "\t\t\tdone; \\"
	print "\t\t\tif [ -n \"$$b\" ]; then \\"
	print "\t\t\t\tldso_tgt=\"$${ldso_tgt:+$${ldso_tgt}/}$$b\"; \\"
	print "\t\t\tfi; \\"
	print "\t\t\tldso_tgt=\"$${ldso_tgt:+$${ldso_tgt}/}libc.so\"; \\"
	print "\t\tfi; \\"
	print "\t\t$(INSTALL) -D -l \"$$ldso_tgt\" \"$$ldso_dst\" || true; \\"
	print "\tfi"
	print ""

	print "install-headers: $(GENH)"
	for (i = 1; i <= n_hdrs; i += 16) {
		printf "\t@set -e"
		for (j = i; j < i + 16 && j <= n_hdrs; j++) {
			h = hdr_keys[j]
			printf "; $(INSTALL) -D -m 644 \"%s\" \"$(DESTDIR)$(includedir)/%s\"", hdr_src[h], h
		}
		printf "\n"
	}
	print ""

	print "install-tools: $(ALL_TOOLS)"
	print "\t@set -e; set -- $(ALL_TOOLS); for f do \\"
	print "\t\t$(INSTALL) -D \"$$f\" \"$(DESTDIR)$(bindir)/$${f#obj/}\"; \\"
	print "\tdone"
	print ""

	print "install: install-libs install-headers install-tools"
	print ""

	print "install-compat-links:"
	print "\tcompat_libdir=\"$(LIBDIR)\"; test -n \"$$compat_libdir\" || compat_libdir=\"$(libdir)\"; \\"
	print "\tDESTDIR=\"$(DESTDIR)\" LIBDIR=\"$$compat_libdir\" ARCH=\"$(ARCH)\" LOADER_DIR=\"$(LOADER_DIR)\" sh \"$(srcdir)/tools/install-compat-links.sh\""
	print ""

	print "install-coexist:"
	print "\tcompat_libdir=\"$(LIBDIR)\"; test -n \"$$compat_libdir\" || compat_libdir=\"$(libdir)\"; \\"
	print "\tDESTDIR=\"$(DESTDIR)\" LIBDIR=\"$$compat_libdir\" ARCH=\"$(ARCH)\" SYSLIBDIR=\"$(syslibdir)\" LDSO_NAME=\"$(LDSO_NAME)\" sh \"$(srcdir)/tools/install-compat-links.sh\" --coexist"
}
' > "$tmp_out"

mv -f "$tmp_out" "$OUT"
