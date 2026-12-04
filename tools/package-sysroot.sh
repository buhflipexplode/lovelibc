#!/bin/sh
# Package an installed sysroot prefix into a relocatable compressed archive.
set -eu

usage() {
	cat <<'EOF'
Usage: package-sysroot.sh --prefix <dir> --output <file> [options]

Options:
  --prefix <dir>       Installed sysroot directory containing lib/libc.so and lib/libc.a
  --arch <arch>        Target architecture: x86_64, aarch64, or i386 (auto-detected if omitted)
  --output <file>      Destination archive path
  --format <fmt>       Archive format: tar.gz (default), tar.xz, or tar.zst
  --no-compat-links    Skip installing compatibility loader/library symlinks
  -h, --help           Show this help message and exit
EOF
}

die() {
	printf "package-sysroot: %s\n" "$*" >&2
	exit 1
}

need_cmd() {
	command -v "$1" >/dev/null 2>&1 || die "required command not found: $1"
}

detect_arch() {
	libc_so="$1"
	mach=""
	if command -v llvm-readelf >/dev/null 2>&1; then
		mach="$(llvm-readelf -h "$libc_so" 2>/dev/null | awk -F: '/Machine:/ {print $2; exit}')"
	elif command -v readelf >/dev/null 2>&1; then
		mach="$(readelf -h "$libc_so" 2>/dev/null | awk -F: '/Machine:/ {print $2; exit}')"
	elif command -v file >/dev/null 2>&1; then
		mach="$(file -b "$libc_so" 2>/dev/null || true)"
	fi

	case "$mach" in
		*AArch64*|*aarch64*) printf "aarch64\n" ;;
		*X86-64*|*x86-64*|*x86_64*) printf "x86_64\n" ;;
		*80386*|*386*) printf "i386\n" ;;
		*) printf "\n" ;;
	esac
}

validate_arch() {
	case "$1" in
		x86_64|aarch64|i386) return 0 ;;
		*) die "unsupported architecture '$1' (expected x86_64, aarch64, or i386)" ;;
	esac
}

verify_symlinks() {
	stage_root="$1"
	stage_real="$(CDPATH= cd -P -- "$stage_root" && pwd -P)"
	link_list="$tmp_dir/symlinks.list"

	find "$stage_root" -type l > "$link_list"
	while IFS= read -r link_path; do
		[ -n "$link_path" ] || continue
		target="$(readlink "$link_path")" || die "failed to read symlink: $link_path"
		[ -n "$target" ] || die "empty symlink target: $link_path"

		case "$target" in
			/*) die "absolute symlink is not relocatable: $link_path -> $target" ;;
		esac

		[ -e "$link_path" ] || die "dangling symlink in staged sysroot: $link_path -> $target"

		link_dir="$(dirname -- "$link_path")"
		if [ -d "$link_path" ]; then
			resolved_target="$(CDPATH= cd -P -- "$link_dir/$target" 2>/dev/null && pwd -P)" || \
				die "unresolvable symlink target in staged sysroot: $link_path -> $target"
		else
			target_parent="$(dirname -- "$target")"
			resolved_target="$(CDPATH= cd -P -- "$link_dir/$target_parent" 2>/dev/null && pwd -P)" || \
				die "unresolvable symlink parent in staged sysroot: $link_path -> $target"
		fi

		case "$resolved_target" in
			"$stage_real"|"$stage_real"/*) ;;
			*) die "symlink escapes sysroot boundary: $link_path -> $target" ;;
		esac
	done < "$link_list"
}

compute_sha256() {
	archive_file="$1"
	if command -v sha256sum >/dev/null 2>&1; then
		sha256sum "$archive_file" | awk '{print $1}'
	elif command -v shasum >/dev/null 2>&1; then
		shasum -a 256 "$archive_file" | awk '{print $1}'
	elif command -v openssl >/dev/null 2>&1; then
		openssl dgst -sha256 "$archive_file" | awk '{print $NF}'
	else
		die "no SHA-256 utility found (tried sha256sum, shasum, openssl)"
	fi
}

prefix=""
arch=""
output=""
format="tar.gz"
compat_links=1

while [ "$#" -gt 0 ]; do
	case "$1" in
		--prefix)
			[ "$#" -ge 2 ] || die "missing argument for --prefix"
			prefix="$2"
			shift 2
			;;
		--prefix=*)
			prefix="${1#*=}"
			shift
			;;
		--arch)
			[ "$#" -ge 2 ] || die "missing argument for --arch"
			arch="$2"
			shift 2
			;;
		--arch=*)
			arch="${1#*=}"
			shift
			;;
		--output)
			[ "$#" -ge 2 ] || die "missing argument for --output"
			output="$2"
			shift 2
			;;
		--output=*)
			output="${1#*=}"
			shift
			;;
		--format)
			[ "$#" -ge 2 ] || die "missing argument for --format"
			format="$2"
			shift 2
			;;
		--format=*)
			format="${1#*=}"
			shift
			;;
		--no-compat-links)
			compat_links=0
			shift
			;;
		-h|--help)
			usage
			exit 0
			;;
		--)
			shift
			break
			;;
		-*)
			die "unknown option: $1"
			;;
		*)
			die "unexpected positional argument: $1"
			;;
	esac
done

[ "$#" -eq 0 ] || die "unexpected positional argument: $1"
[ -n "$prefix" ] || die "--prefix is required"
[ -n "$output" ] || die "--output is required"
[ -d "$prefix" ] || die "prefix directory does not exist: $prefix"
[ ! -d "$output" ] || die "--output must be a file path, not a directory: $output"

case "$format" in
	tar.gz)  need_cmd gzip ;;
	tar.xz)  need_cmd xz ;;
	tar.zst) need_cmd zstd ;;
	*) die "unsupported format '$format' (expected tar.gz, tar.xz, or tar.zst)" ;;
esac

need_cmd tar
need_cmd find
need_cmd readlink
need_cmd awk

script_dir="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
prefix_abs="$(CDPATH= cd -- "$prefix" && pwd)"

[ -f "$prefix_abs/lib/libc.so" ] || die "missing $prefix_abs/lib/libc.so"
[ -f "$prefix_abs/lib/libc.a" ] || die "missing $prefix_abs/lib/libc.a"

detected_arch="$(detect_arch "$prefix_abs/lib/libc.so")"
if [ -n "$arch" ]; then
	validate_arch "$arch"
	if [ -n "$detected_arch" ] && [ "$arch" != "$detected_arch" ]; then
		die "architecture mismatch: --arch=$arch but libc.so is $detected_arch"
	fi
else
	[ -n "$detected_arch" ] || die "could not auto-detect architecture from $prefix_abs/lib/libc.so; pass --arch"
	arch="$detected_arch"
fi

out_dir_raw="$(dirname -- "$output")"
out_base="$(basename -- "$output")"
[ -n "$out_base" ] && [ "$out_base" != "." ] && [ "$out_base" != ".." ] || die "invalid --output filename: $output"
mkdir -p "$out_dir_raw"
out_dir="$(CDPATH= cd -- "$out_dir_raw" && pwd)"
out_abs="$out_dir/$out_base"

tmp_dir="$(mktemp -d "${TMPDIR:-/tmp}/package-sysroot.XXXXXX")"
trap 'rm -rf "$tmp_dir"' EXIT INT TERM HUP

stage="$tmp_dir/sysroot"
mkdir -p "$stage"
cp -RPp "$prefix_abs"/. "$stage/"

# Normalize an absolute loader symlink created by prefix-based make install rules
# back into a relocatable same-directory symlink when it points to this prefix's libc.so.
for ldso_base in "ld-lovelibc-${arch}.so.1" "ld-musl-${arch}.so.1"; do
	ldso_link="$stage/lib/$ldso_base"
	if [ -L "$ldso_link" ]; then
		ldso_target="$(readlink "$ldso_link")"
		case "$ldso_target" in
			"$prefix_abs/lib/libc.so"|"/lib/libc.so")
				ln -sf "libc.so" "$ldso_link"
				;;
		esac
	fi
done

if [ "$compat_links" -eq 1 ]; then
	compat_script="$script_dir/install-compat-links.sh"
	[ -f "$compat_script" ] || die "missing helper script: $compat_script"
	DESTDIR="$stage" LIBDIR=/lib ARCH="$arch" sh "$compat_script"
fi

verify_symlinks "$stage"

tar_flags=""
if tar --version 2>/dev/null | grep -qi "GNU tar"; then
	mtime_epoch="${SOURCE_DATE_EPOCH:-0}"
	tar_flags="--sort=name --numeric-owner --owner=0 --group=0 --mtime=@$mtime_epoch"
fi

tmp_archive="$tmp_dir/sysroot.$format"
# shellcheck disable=SC2086
case "$format" in
	tar.gz)
		(cd "$stage" && tar $tar_flags -cf - .) | gzip -nc > "$tmp_archive"
		gzip -dc "$tmp_archive" | tar -tf - >/dev/null
		;;
	tar.xz)
		(cd "$stage" && tar $tar_flags -cf - .) | xz -c > "$tmp_archive"
		xz -dc "$tmp_archive" | tar -tf - >/dev/null
		;;
	tar.zst)
		(cd "$stage" && tar $tar_flags -cf - .) | zstd -q -c > "$tmp_archive"
		zstd -dc "$tmp_archive" | tar -tf - >/dev/null
		;;
esac

mv -f "$tmp_archive" "$out_abs"
digest="$(compute_sha256 "$out_abs")"

printf "archive: %s\n" "$out_abs"
printf "sha256:  %s\n" "$digest"
