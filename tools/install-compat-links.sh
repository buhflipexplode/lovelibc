#!/bin/sh
set -eu

if [ "$#" -ne 2 ] || [ -z "$1" ] || [ -z "$2" ]; then
	printf "usage: %s <arch> <libdir>\n" "$0" >&2
	exit 1
fi

arch="$1"
target_dir="$2"

case "$arch" in
	x86_64) loader="ld-linux-x86-64.so.2" ;;
	aarch64) loader="ld-linux-aarch64.so.1" ;;
	aarch64_be) loader="ld-linux-aarch64_be.so.1" ;;
	i386) loader="ld-linux.so.2" ;;
	arm*) loader="ld-linux-armhf.so.3" ;;
	*)
		printf "install-compat-links: unsupported architecture: %s\n" "$arch" >&2
		exit 1
		;;
esac

mkdir -p "$target_dir"

ln -sf libc.so "$target_dir/$loader"

for lib in \
	libc.so.6 \
	libm.so.6 \
	libpthread.so.0 \
	libdl.so.2 \
	librt.so.1 \
	libresolv.so.2 \
	libmvec.so.1 \
	libanl.so.1
do
	ln -sf libc.so "$target_dir/$lib"
done
