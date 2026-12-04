# lovelibc

`lovelibc` is an MIT-licensed fork of [musl](https://musl.libc.org/) targeting the Linux syscall API with extended dynamic linker, binary ABI, fortification, and POSIX/GNU runtime compatibility while preserving musl's clean codebase, lightweight footprint, and standards isolation.

## Extended Compatibility Features

### 1. Dynamic Linker & ELF ABI
- **GNU IFUNC (`STT_GNU_IFUNC` / `R_*_IRELATIVE`):** `<sys/ifunc.h>`, masked `AT_HWCAP*` (`AT_HWCAP2..4`) resolver arguments, dynamic lazy/eager relocations, early dynamic-linker self-relocation for internal `libc.so` IFUNCs, and static/static-PIE `.rel.iplt`/`.rela.iplt` dispatch before TLS/SSP initialization.
- **Static TLS Surplus & Dynamic Propagation:** `1664`-byte startup static TLS surplus (tunable via `LOVELIBC_TLS_SURPLUS`) and `DF_STATIC_TLS` `dlopen` thread propagation.
- **ELF Symbol Versioning & Unwind Lookup:** `DT_VERSYM`, `DT_VERDEF`, `DT_VERNEED`, `COPY`-relocated `VERNEED` object resolution on the main executable, `dlvsym`, and `_dl_find_object()` / `struct dl_find_object` (`<dlfcn.h>`, `PT_GNU_SFRAME` in `<elf.h>`) across dynamic namespaces and static binaries.
- **Extended `dlfcn.h` Support & SONAME Aliasing:** `RTLD_DEEPBIND` lookup scoping, extended `dlinfo` (`RTLD_DI_*`), `dladdr1` (`RTLD_DL_SYMENT`, `RTLD_DL_LINKMAP`), `dlmopen()` across 16 isolated link-map namespaces (`LM_ID_BASE`, `LM_ID_NEWLM`, `RTLD_DI_LMID`), and dynamic linker SONAME self-aliasing for external loader names (`ld-linux-*.so.*`, `ld-musl-*.so.1`), `libresolv.so*`, `libanl.so*`, and `libmvec.so*`.
- **Dynamic Library Discovery, Caching & Tracing:** `/etc/ld.so.cache` parsing, multiarch search paths, and `ldd` / `libc.so --list` / `LD_TRACE_LOADED_OBJECTS` dependency tracing (with deduplicated self-aliased core SONAMEs).
- **Dynamic Linker Flags, Auditing, CRT & Lifecycle:** `DT_FLAGS_1` enforcement (`DF_1_NOW`, `DF_1_GLOBAL`, `DF_1_NODELETE`, `DF_1_INITFIRST`, `DF_1_NOOPEN`, `DF_1_ORIGIN`, `DF_1_INTERPOSE`, `DF_1_PIE`, `DF_1_NODEFLIB`), `LD_DEBUG` / `LD_DEBUG_OUTPUT` diagnostics, safe reference-counted `dlclose()` unloading with TLS slot recycling and lock-safe `__libc_exit_fini` teardown across destructor-driven `dlclose()`, `LD_AUDIT` / `DT_AUDIT` / `DT_DEPAUDIT` auditing (`<link.h>`), 7-argument `__libc_start_main` / pre-`RELRO` `__libc_stack_end` initialization (`__dls3` `COPY` reloc safety) / `DT_PREINIT_ARRAY` / `CRTJMP` entry register clearing / legacy non-NULL CRT `init` constructor deduplication, versioned GNU `char *strerror_r` dynamic dispatch (`__gnu_strerror_r`) preserving native XSI `int strerror_r`, and `<sys/rseq.h>` + `SYS_rseq` thread registration across TLS, `pthread_create`, and `fork`.

### 2. Threads, Synchronization & Context Switching
- **Extended Static Mutex Initializers & Runtime Promotion:** Binary ABI promotion for external static recursive, errorcheck, and adaptive mutexes alongside `_GNU_SOURCE` `PTHREAD_*_MUTEX_INITIALIZER_NP` and `PTHREAD_MUTEX_*_NP` kinds.
- **Clock-Parameterized Waits & Locks:** `pthread_cond_clockwait`, `pthread_mutex_clocklock`, `pthread_rwlock_clockrdlock`, `pthread_rwlock_clockwrlock`, `pthread_clockjoin_np` (with `time64` support on 32-bit targets), and `sem_clockwait`.
- **Thread, Affinity & Cancellation Utilities:** `pthread_yield`, exported `__pthread_key_create`, `<sys/single_threaded.h>` (`__libc_single_threaded` across startup, thread creation, and `fork`), robust mutex `_np` aliases (`pthread_mutex_consistent_np`, `pthread_mutexattr_{get,set}robust_np`), `pthread_rwlockattr_{get,set}kind_np` (`PTHREAD_RWLOCK_PREFER_*_NP`), `pthread_attr_{get,set}affinity_np`, `pthread_attr_{get,set}sigmask_np` (`PTHREAD_ATTR_NO_SIGMASK_NP`), `pthread_sigqueue`, and cancel-buffer ABI (`__pthread_register_cancel`, `__pthread_unregister_cancel`, `__pthread_unwind_next`).
- **User-Level Context Switching (`<ucontext.h>` / `<sys/ucontext.h>`):** `getcontext`, `setcontext`, `makecontext`, and `swapcontext` with `x86_64` and `aarch64` assembly implementations (register/FPU/FPSIMD state, signal mask save/restore, 16-byte stack alignment, and `uc_link` chaining) plus generic `ENOSYS` stubs.

### 3. Bounds Checking & `_FORTIFY_SOURCE`
- **Checked Runtime Primitives (`__chk_fail` / `*_chk`):** Memory/string operations, formatted I/O with writable-`%n` protection, wide/multibyte conversions, POSIX I/O/path/stdio input checks, fortified `open*` / `syslog` wrappers (`__open_2`, `__open64_2`, `__openat_2`, `__openat64_2`, `__syslog_chk`, `__vsyslog_chk`), network/`poll`/`ppoll`/`fdelt`/`inet_*`, and `__longjmp_chk`.
- **Public Header Fortification (`_FORTIFY_SOURCE` 1 / 2 / 3):** Compile-time and runtime object-size and argument checked wrappers across standard headers (`<fcntl.h>`, `<syslog.h>`, `<string.h>` incl. `memset_explicit` / `__memset_explicit_chk`, etc.) compatible with both Clang and GCC.

### 4. Linux Syscalls, Process & LFS64 Binary ABI
- **File Descriptor & Process Control:** `close_range`, `closefrom`, `<sys/pidfd.h>` (`pidfd_open`, `pidfd_getfd`, `pidfd_send_signal`, `pidfd_getpid`), `pidfd_spawn()` / `pidfd_spawnp()`, and `posix_spawn_file_actions_add{chdir,fchdir}` (POSIX.1-2024) + `posix_spawn_file_actions_add{chdir,fchdir,closefrom}_np`.
- **Modern Linux Kernel APIs:** `openat2()`, `preadv64v2()` / `pwritev64v2()`, `memfd_secret()`, `mseal()` (`SYS_mseal`), `pkey_{alloc,free,mprotect,get,set}` (`<sys/mman.h>`), `epoll_pwait2()` (`<sys/epoll.h>`), `sched_setattr()` / `sched_getattr()`, `futex_waitv()` (`<sys/futex.h>`), new Linux mount API (`fsopen`, `fsconfig`, `fsmount`, `move_mount`, `open_tree`, `fspick`, `mount_setattr` in `<sys/mount.h>`), Landlock sandboxing (`<sys/landlock.h>`, `landlock_create_ruleset`, `landlock_add_rule`, `landlock_restrict_self`), and `get_mempolicy()`.
- **LFS64 Binary ABI:** Exported `*64` ELF symbols across file I/O, stat/statvfs/statfs, rlimits, `mmap64`, directory/glob/ftw (`GLOB_ALTDIRFUNC`, `glob64`, `scandirat`, `scandirat64`, `getdirentries64`), stdio, and temp-file helpers.
- **Legacy Versioned Stat ABI:** `__xstat64`, `__lxstat64`, `__fxstat64`, and `__fxstatat64`.

### 5. Runtime, Container, Formatting, Math & Diagnostic APIs
- **Diagnostics, Formatting, RPC & Heap Tracing:** `<execinfo.h>` (`backtrace`, `backtrace_symbols`, `backtrace_symbols_fd`), `<error.h>`, `<printf.h>` (`parse_printf_format()`, `PA_*`, `register_printf_specifier()`, `register_printf_function()`, `register_printf_modifier()`, `register_printf_type()`), `<rpc/types.h>` / `<rpc/xdr.h>` XDR serialization codecs (`xdrmem_create`, `xdr_sizeof`, and primitive/array/union/reference filters), and `<mcheck.h>` runtime-safe compatibility stubs (`mtrace`, `muntrace`, `mcheck`, `mcheck_pedantic`, `mcheck_check_all`, `mprobe`).
- **Argument, Environment, Stack, Stream & Terminal Database Utilities:** `<argp.h>`, `<argz.h>`, `<envz.h>`, `<obstack.h>` (`obstack_printf`, `obstack_vprintf`), `<fts.h>`, `<ttyent.h>` (`getttyent`, `getttynam`, `setttyent`, `endttyent`), and re-entrant database enumerators/lookups (`getpwent_r`, `getgrent_r`, `gethostent_r`, `getnetent_r`, `getnetbyname_r`, `getnetbyaddr_r`, `getprotoent_r`, `getprotobyname_r`, `getprotobynumber_r`, `getservent_r`).
- **Memory, String, C23, `binary128`, Locale & ABI Extensions:**
  - Allocator control, stats & reclamation: `mallinfo()`, `mallinfo2()`, `mallopt()`, `malloc_trim()`, `malloc_stats()`, `malloc_info()`, `pvalloc()`, `cfree()`, and C23 `free_sized()` / `free_aligned_sized()`.
  - ISO C23 / C2Y, `binary128` & parsing shims: C23 `memset_explicit()`, `memalignment()`, `timespec_getres()` with `TIME_UTC` / `TIME_MONOTONIC` / `TIME_ACTIVE` / `TIME_THREAD_ACTIVE` clock bases (plus 32-bit `time64` aliasing), C23/C++26 variadic `assert(...)`, C23 `const`-preserving `_Generic` search macros (`memchr`, `strchr`, `strpbrk`, `strrchr`, `strstr`, `bsearch`, `wcschr`, `wcspbrk`, `wcsrchr`, `wcsstr`, `wmemchr`), C2Y `umaxabs()`, `strtof128`, `strtof128_l`, `strfromf128` (`_Float128` ABI), `__isoc23_strto*`, `__isoc23_wcsto*`, `__isoc23_*scanf`, `__strto*_internal`, and `__wcsto*_internal`.
  - String, wide, regex, locale, iconv, profiler, scheduler, env & ABI helpers: `x86_64` AVX2 IFUNC dispatch for `memcpy`, `memmove`, `memset`, and `strlen` (CPUID + `OSXSAVE` + `XGETBV` gated with baseline SSE2/scalar fallbacks and 4 KiB page-safe `strlen`), `rawmemchr`, `canonicalize_file_name`, `wcslcpy`, `wcslcat`, `sigabbrev_np`/`sigdescr_np`, `strerrorname_np`/`strerrordesc_np`, `__gnu_strerror_r`, `strfromd`/`strfromf`/`strfroml`, `__stpcpy`, `__strndup`, `__mempcpy`, `__strcasecmp`, `__strncasecmp`, `__strcasestr`, `__strtok_r`, `__strdup`, `__strftime_l`, `__sched_cpualloc` / `__sched_cpufree`, `__sysconf()`, `__secure_getenv()`, `gnu_get_libc_version()`, `_nl_msg_cat_cntr`, `__cxa_at_quick_exit`, `__res_init`, `__getpagesize`, `__mbrlen`, `rpmatch()`, `<regex.h>` binary-compatible `struct re_pattern_buffer` / `re_*` API (`re_syntax_options`, `re_set_syntax`, `re_compile_pattern`, `re_compile_fastmap`, `re_search`, `re_search_2`, `re_match`, `re_match_2`, `re_set_registers`, `REG_STARTEND`, Linux 32-bit `regoff_t` ABI), `monstartup`/`_mcleanup`, composite `LC_<CAT>=<val>` `setlocale(LC_ALL, ...)` serialization/parsing, binary-compatible `locale_t` `__ctype_*` table fields (`__ctype_b`, `__ctype_tolower`, `__ctype_toupper`), and `iconv` `//TRANSLIT` / `//IGNORE` options (`ANSI_X3.4-1968` alias).
- **PRNGs, Resolver, `nsswitch.conf`, Dynamic NSS & Runtime Hooks:** ChaCha20 `arc4random()`, `arc4random_buf()`, `arc4random_uniform()`, `random_r` and `drand48_r` families, thread-safe `<resolv.h>` (`__res_state()`, `res_ninit`, `res_nclose`, `res_nmkquery`, `res_nsend`, `res_nquery`, `res_nquerydomain`, `res_nsearch`, and `__res_n*`), `<nss.h>` and `/etc/nsswitch.conf` `hosts:` backend ordering (`files`, `dns`, status actions incl. `[SUCCESS=merge]` and `[!UNAVAIL=return]`, plus dynamic `libnss_<service>.so.2` probing with `AT_SECURE` + per-thread recursion guards in `libc.so` and zero-`dlopen` weak fallback in `libc.a`), `__cxa_thread_atexit_impl`, and `__register_atfork`.
- **Math, Rounding, Floating-Point Exceptions, Complex & SIMD Vector Math Extensions:** `libmvec` `_ZGV*` SIMD vector math ABI wrappers for `x86_64` (SSE2 `_ZGVb*`, AVX `_ZGVc*`, AVX2 `_ZGVd*`, AVX-512F `_ZGVe*`, including `sincos`/`sincosf`) and `aarch64` (`.variant_pcs` `_ZGVnN2*`/`_ZGVnN4*`), 61 `_Float128` real/complex math and `long double` Bessel ABI exports (`acosf128`..`ynf128`, `cabsf128`..`ctanf128`/`cpowf128`, `j0l`..`ynl`), C23 `{,u}fromfp{,x}{,f,l,f128}` (`FP_INT_UPWARD..FP_INT_TONEAREST`, `long_double_t`, `_Float32_t`/`_Float64_t`/`_Float128_t`, and `<tgmath.h>` dispatch), `roundeven`, `roundevenf`, `roundevenl`, `roundevenf128`, `feenableexcept` / `fedisableexcept` / `fegetexcept` (`x86_64`, `i386`, `aarch64`, and generic fallback), `gamma`/`gammaf`/`gammal` aliases, `__finite*`/`__isnan*`/`__isinf*` bit-level predicates, and `clog10`/`clog10f`/`clog10l`.

## Building (Out-of-Tree Clang/LLVM)

```sh
mkdir -p build && cd build
/path/to/lovelibc/configure --prefix=/path/to/install \
    CC=clang AR=llvm-ar RANLIB=llvm-ranlib
make -j"$(nproc)"
make install
```

For cross-compiling `aarch64` or `i386` out-of-tree:

```sh
mkdir -p build-aarch64 && cd build-aarch64
/path/to/lovelibc/configure --target=aarch64-linux-musl \
    --prefix=/path/to/install-aarch64 \
    CC="clang --target=aarch64-linux-musl -fuse-ld=lld" \
    AR=llvm-ar RANLIB=llvm-ranlib LIBCC=/path/to/aarch64/libgcc.a
make -j"$(nproc)"
make install

mkdir -p ../build-i386 && cd ../build-i386
/path/to/lovelibc/configure --target=i386-linux-musl \
    --prefix=/path/to/install-i386 \
    CC="clang --target=i386-linux-musl -fuse-ld=lld" \
    AR=llvm-ar RANLIB=llvm-ranlib LIBCC=/path/to/i386/libgcc.a
make -j"$(nproc)"
make install
```

To populate a drop-in compatibility sysroot with relative loader and shared library SONAME symlinks (`ld-linux-*.so.*` / `ld-linux.so.2`, `libc.so.6`, `libm.so.6`, `libpthread.so.0`, `libdl.so.2`, `librt.so.1`, `libresolv.so.2`, `libmvec.so.1`, `libanl.so.1` -> `libc.so`), optionally run:

```sh
make install-compat-links DESTDIR=/path/to/sysroot
```

To package a self-contained, relocatable sysroot tarball (`tar.gz`, `tar.xz`, or `tar.zst`) with verified relative compatibility links and deterministic SHA-256 output:

```sh
sh /path/to/lovelibc/tools/package-sysroot.sh --prefix /path/to/install --format tar.gz --output lovelibc-sysroot.tar.gz
```

For drop-in rootfs or Podman container testing on `x86_64`, install into a temporary rootfs staging tree with `prefix=/usr libdir=/usr/lib syslibdir=/usr/lib`, add compatibility links (`LIBDIR=/usr/lib LOADER_DIR=/usr/lib64`), and copy the staged `libc.so` and relative symlinks into `/usr/lib` and `/usr/lib64` so unmodified dynamic executables execute natively via `PT_INTERP`.

To verify exports, compatibility links, and run the self-contained compatibility smoke suite against an installed sysroot (automatically validated by `.github/workflows/ci.yml` across `x86_64`, `aarch64`, and `i386`):

```sh
sh /path/to/lovelibc/tools/verify-compat.sh /path/to/install
```

See [INSTALL](INSTALL) for additional configuration and toolchain notes, and visit upstream musl at <https://musl.libc.org/>.

## License

`lovelibc` is distributed under the MIT license; see [COPYRIGHT](COPYRIGHT) for full terms and copyright notices.
