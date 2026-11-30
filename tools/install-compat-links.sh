#!/bin/sh
set -eu

usage() {
	printf "usage: %s [<arch> <libdir> [<loader_dir>]]\n" "$0" >&2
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
pos_mode=0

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
	if [ "$pos_mode" -eq 1 ] && [ -z "$destdir" ]; then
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

mkdir -p "$dst_libdir"

for lib in \
	libc.so.6 \
	libm.so.6 \
	libpthread.so.0 \
	libdl.so.2 \
	librt.so.1 \
	libresolv.so.2 \
	libmvec.so.1 \
	libanl.so.1 \
	"$loader"
do
	ln -sf libc.so "$dst_libdir/$lib"
done

musl_loader="ld-musl-${arch}.so.1"
if [ ! -e "$dst_libdir/$musl_loader" ] && [ ! -L "$dst_libdir/$musl_loader" ]; then
	ln -sf libc.so "$dst_libdir/$musl_loader"
fi

if [ "$norm_loader_dir" != "$norm_libdir" ]; then
	mkdir -p "$dst_loader_dir"
	rel_to_libdir=$(rel_path "$norm_loader_dir" "$norm_libdir")
	if [ -n "$rel_to_libdir" ]; then
		ln -sf "$rel_to_libdir/libc.so" "$dst_loader_dir/$loader"
	else
		ln -sf "libc.so" "$dst_loader_dir/$loader"
	fi
fi
