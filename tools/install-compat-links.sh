#!/bin/sh
# Install ABI-compatibility SONAME and PT_INTERP loader symlinks into a
# sysroot (default) or side-by-side host coexistence layout (--coexist).
set -eu

usage() {
	printf "usage: %s [--coexist] [<arch> <libdir> [<loader_dir>]]\n" "$0" >&2
	exit 1
}

norm_path() {
	_np_in="$1"
	_np_lead=""
	case "$_np_in" in
		/*) _np_lead="/" ;;
	esac
	_np_rest="${_np_in#/}"
	_np_out=""
	while [ -n "$_np_rest" ]; do
		case "$_np_rest" in
			*/*)
				_np_seg="${_np_rest%%/*}"
				_np_rest="${_np_rest#*/}"
				;;
			*)
				_np_seg="$_np_rest"
				_np_rest=""
				;;
		esac
		[ -n "$_np_seg" ] || continue
		[ "$_np_seg" = "." ] && continue
		_np_out="${_np_out:+$_np_out/}$_np_seg"
	done
	printf '%s%s' "$_np_lead" "$_np_out"
}

rel_path() {
	_rp_a="${1#/}"
	_rp_b="${2#/}"
	while [ -n "$_rp_a" ] && [ -n "$_rp_b" ]; do
		case "$_rp_a" in */*) _rp_ha="${_rp_a%%/*}"; _rp_ta="${_rp_a#*/}" ;; *) _rp_ha="$_rp_a"; _rp_ta="" ;; esac
		case "$_rp_b" in */*) _rp_hb="${_rp_b%%/*}"; _rp_tb="${_rp_b#*/}" ;; *) _rp_hb="$_rp_b"; _rp_tb="" ;; esac
		[ "$_rp_ha" = "$_rp_hb" ] || break
		_rp_a="$_rp_ta"
		_rp_b="$_rp_tb"
	done
	_rp_res=""
	while [ -n "$_rp_a" ]; do
		case "$_rp_a" in */*) _rp_a="${_rp_a#*/}" ;; *) _rp_a="" ;; esac
		_rp_res="${_rp_res:+$_rp_res/}.."
	done
	if [ -n "$_rp_b" ]; then
		_rp_res="${_rp_res:+$_rp_res/}$_rp_b"
	fi
	printf '%s' "$_rp_res"
}

destdir="${DESTDIR:-}"
arch="${ARCH:-}"
libdir="${LIBDIR:-}"
loader_dir="${LOADER_DIR:-}"
syslibdir="${SYSLIBDIR:-}"
ldso_name="${LDSO_NAME:-ld-lovelibc}"
coexist="${COEXIST:-0}"
pos_mode=0

while [ "$#" -gt 0 ]; do
	case "$1" in
		--coexist)
			coexist=1
			shift
			;;
		-h|--help)
			usage
			;;
		--)
			shift
			break
			;;
		-*)
			usage
			;;
		*)
			break
			;;
	esac
done

case "$#" in
	0) ;;
	2)
		pos_mode=1
		arch="$1"
		libdir="$2"
		;;
	3)
		pos_mode=1
		arch="$1"
		libdir="$2"
		loader_dir="$3"
		;;
	*)
		usage
		;;
esac

if [ -z "$arch" ] || [ -z "$libdir" ]; then
	printf "install-compat-links: ARCH and LIBDIR must be set and non-empty\n" >&2
	exit 1
fi

case "$ldso_name" in
	""|*/*|*[[:space:]]*)
		printf "install-compat-links: invalid LDSO_NAME: %s\n" "$ldso_name" >&2
		exit 1
		;;
esac

case "$arch" in
	x86_64)
		default_loader_dir="/lib64"
		loader="ld-linux-x86-64.so.2"
		;;
	aarch64)
		default_loader_dir="/lib"
		loader="ld-linux-aarch64.so.1"
		;;
	aarch64_be)
		default_loader_dir="/lib"
		loader="ld-linux-aarch64_be.so.1"
		;;
	i386)
		default_loader_dir="/lib"
		loader="ld-linux.so.2"
		;;
	arm*)
		default_loader_dir="/lib"
		loader="ld-linux-armhf.so.3"
		;;
	*)
		printf "install-compat-links: unsupported architecture: %s\n" "$arch" >&2
		exit 1
		;;
esac

if [ -z "$loader_dir" ]; then
	if [ "$coexist" -eq 1 ]; then
		if [ -n "$syslibdir" ]; then
			loader_dir="$syslibdir"
		else
			loader_dir="/lib"
		fi
	elif [ "$pos_mode" -eq 1 ] && [ -z "$destdir" ]; then
		loader_dir="$libdir"
	else
		loader_dir="$default_loader_dir"
	fi
fi

norm_libdir=$(norm_path "$libdir")
norm_loader_dir=$(norm_path "$loader_dir")

if [ -z "$norm_libdir" ] || [ -z "$norm_loader_dir" ]; then
	printf "install-compat-links: invalid LIBDIR or LOADER_DIR\n" >&2
	exit 1
fi

if [ "$norm_libdir" != "$norm_loader_dir" ]; then
	case "$norm_libdir:$norm_loader_dir" in
		/*:/*) ;;
		/*:*|*:/*)
			printf "install-compat-links: LIBDIR and LOADER_DIR must both be absolute or both relative\n" >&2
			exit 1
			;;
	esac
fi

if [ -n "$destdir" ]; then
	norm_destdir=$(norm_path "$destdir")
	case "$norm_libdir" in
		/*) dst_libdir="${norm_destdir%/}${norm_libdir}" ;;
		*)  dst_libdir="${norm_destdir%/}/${norm_libdir}" ;;
	esac
	case "$norm_loader_dir" in
		/*) dst_loader_dir="${norm_destdir%/}${norm_loader_dir}" ;;
		*)  dst_loader_dir="${norm_destdir%/}/${norm_loader_dir}" ;;
	esac
else
	dst_libdir="$norm_libdir"
	dst_loader_dir="$norm_loader_dir"
fi

# Resolve physical directories (cd -P) before computing relative loader targets
# so /usr-merged layouts (e.g. /lib64 -> usr/lib) produce valid relative links.
link_loader() {
	_ll_name="$1"
	mkdir -p "$dst_loader_dir"
	_ll_phys_lib=$(CDPATH= cd -P -- "$dst_libdir" && pwd)
	_ll_phys_ldr=$(CDPATH= cd -P -- "$dst_loader_dir" && pwd)
	if [ "$_ll_phys_ldr" != "$_ll_phys_lib" ]; then
		_ll_rel=$(rel_path "$_ll_phys_ldr" "$_ll_phys_lib")
		if [ -n "$_ll_rel" ]; then
			ln -sf "$_ll_rel/libc.so" "$dst_loader_dir/$_ll_name"
		else
			ln -sf "libc.so" "$dst_loader_dir/$_ll_name"
		fi
	else
		ln -sf "libc.so" "$dst_loader_dir/$_ll_name"
	fi
}

COMPAT_SONAMES="
	libc.so.6
	libm.so.6
	libpthread.so.0
	libdl.so.2
	librt.so.1
	libresolv.so.2
	libmvec.so.1
	libanl.so.1
	libcrypt.so.1
"

mkdir -p "$dst_libdir"

if [ "$coexist" -eq 1 ]; then
	# Coexistence mode: populate private LIBDIR with compatibility SONAMEs,
	# expose a distinct ld-lovelibc-<arch>.so.1 loader in SYSLIBDIR, and write
	# a default library search-path file placing LIBDIR ahead of host libdirs.
	for lib in $COMPAT_SONAMES; do
		ln -sf libc.so "$dst_libdir/$lib"
	done

	link_loader "${ldso_name}-${arch}.so.1"

	if [ -n "$destdir" ]; then
		etc_dir="${norm_destdir%/}/etc"
	else
		etc_dir="/etc"
	fi
	path_file="$etc_dir/${ldso_name}-${arch}.path"
	if [ ! -e "$path_file" ] && [ ! -L "$path_file" ]; then
		mkdir -p "$etc_dir"
		printf '%s:/usr/local/lib:/usr/lib:/lib\n' "$norm_libdir" > "$path_file"
	fi
	exit 0
fi

# Standalone/sysroot mode: link all compatibility SONAMEs plus both standard
# PT_INTERP names (arch ABI loader and ld-musl-<arch>.so.1) to libc.so.
for lib in $COMPAT_SONAMES "$loader"; do
	ln -sf libc.so "$dst_libdir/$lib"
done

musl_loader="ld-musl-${arch}.so.1"
if [ ! -e "$dst_libdir/$musl_loader" ] && [ ! -L "$dst_libdir/$musl_loader" ]; then
	ln -sf libc.so "$dst_libdir/$musl_loader"
fi

# Normalize any pre-existing absolute loader symlink (e.g. from older installs
# or staged DESTDIR sysroots) back into a relative target.
lovelibc_loader="${ldso_name}-${arch}.so.1"
if [ -L "$dst_libdir/$lovelibc_loader" ]; then
	case "$(readlink "$dst_libdir/$lovelibc_loader")" in
		/*/libc.so) ln -sf libc.so "$dst_libdir/$lovelibc_loader" ;;
	esac
fi
if [ "$norm_loader_dir" != "$norm_libdir" ]; then
	link_loader "$loader"
	if [ -L "$dst_loader_dir/$lovelibc_loader" ]; then
		case "$(readlink "$dst_loader_dir/$lovelibc_loader")" in
			/*/libc.so) link_loader "$lovelibc_loader" ;;
		esac
	fi
fi
