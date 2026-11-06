# lovelibc

`lovelibc` is an MIT-licensed fork of [musl](https://musl.libc.org/) targeting the Linux syscall API with extended dynamic linker, binary ABI, fortification, and POSIX/GNU runtime compatibility while preserving musl's clean codebase, lightweight footprint, and standards isolation.

## Extended Compatibility Features

### 1. Dynamic Linker & ELF ABI
- **GNU IFUNC (`STT_GNU_IFUNC` / `R_*_IRELATIVE`):** `<sys/ifunc.h>`, `AT_HWCAP2..4` resolver arguments, dynamic lazy/eager relocations, and static/static-PIE `.rel.iplt`/`.rela.iplt` dispatch.
- **Static TLS Surplus & Dynamic Propagation:** `1664`-byte startup static TLS surplus and `DF_STATIC_TLS` `dlopen` thread propagation.
- **ELF Symbol Versioning:** `DT_VERSYM`, `DT_VERDEF`, `DT_VERNEED`, and `dlvsym` symbol version resolution.
- **Extended `dlfcn.h` Support:** `RTLD_DEEPBIND` lookup scoping, extended `dlinfo` (`RTLD_DI_*`), and `dladdr1` (`RTLD_DL_SYMENT`, `RTLD_DL_LINKMAP`).

### 2. Threads, Synchronization & Context Switching
- **Extended Static Mutex Initializers & Runtime Promotion:** Binary ABI promotion for external static recursive, errorcheck, and adaptive mutexes alongside `_GNU_SOURCE` `PTHREAD_*_MUTEX_INITIALIZER_NP` and `PTHREAD_MUTEX_*_NP` kinds.
- **Clock-Parameterized Waits & Locks:** `pthread_cond_clockwait`, `pthread_mutex_clocklock`, `pthread_rwlock_clockrdlock`, `pthread_rwlock_clockwrlock`, and `sem_clockwait`.
- **Thread & Signal Utilities:** `pthread_yield`, robust mutex `_np` aliases (`pthread_mutex_consistent_np`, `pthread_mutexattr_{get,set}robust_np`), `pthread_attr_{get,set}sigmask_np` (`PTHREAD_ATTR_NO_SIGMASK_NP`), and `pthread_sigqueue`.
- **User-Level Context Switching (`<ucontext.h>` / `<sys/ucontext.h>`):** `getcontext`, `setcontext`, `makecontext`, and `swapcontext` with `x86_64` and `aarch64` assembly implementations (register/FPU/FPSIMD state, signal mask save/restore, 16-byte stack alignment, and `uc_link` chaining) plus generic `ENOSYS` stubs.

### 3. Bounds Checking & `_FORTIFY_SOURCE`
- **Checked Runtime Primitives (`__chk_fail` / `*_chk`):** Memory/string operations, formatted I/O with writable-`%n` protection, wide/multibyte conversions, POSIX I/O/path/stdio input checks, network/`poll`/`ppoll`/`fdelt`/`inet_*`, and `__longjmp_chk`.
- **Public Header Fortification (`_FORTIFY_SOURCE` 1 / 2 / 3):** Compile-time and runtime object-size checked wrappers compatible with both Clang and GCC.

### 4. Linux Syscalls, Process & LFS64 Binary ABI
- **File Descriptor & Process Control:** `close_range`, `<sys/pidfd.h>` (`pidfd_open`, `pidfd_getfd`, `pidfd_send_signal`, `pidfd_getpid`), and `posix_spawn_file_actions_addclosefrom_np`.
- **LFS64 Binary ABI:** Exported `*64` ELF symbols across file I/O, stat/statvfs/statfs, rlimits, `mmap64`, directory/glob/ftw (`GLOB_ALTDIRFUNC`, `glob64`, `scandirat64`, `getdirentries64`), stdio, and temp-file helpers.
- **Legacy Versioned Stat ABI:** `__xstat64`, `__lxstat64`, `__fxstat64`, and `__fxstatat64`.

### 5. Runtime, Container, Formatting, Math & Diagnostic APIs
- **Diagnostics & Backtraces:** `<execinfo.h>` (`backtrace`, `backtrace_symbols`, `backtrace_symbols_fd`) and `<error.h>`.
- **Argument, Environment, Stack & Tree Utilities:** `<argp.h>`, `<argz.h>`, `<envz.h>`, `<obstack.h>`, and `<fts.h>`.
- **Memory, String & Formatting Extensions:** `mallinfo2`, `rawmemchr`, `canonicalize_file_name`, `strerrorname_np`/`strerrordesc_np`, `strfromd`/`strfromf`/`strfroml`, and `__strto*_internal` ABI helpers.
- **Reentrant PRNGs & C++ / Fork Hooks:** `random_r` and `drand48_r` families, `__cxa_thread_atexit_impl`, and `__register_atfork`.
- **Math & Complex Extensions:** `__finite*`/`__isnan*`/`__isinf*` bit-level predicates and `clog10`/`clog10f`/`clog10l`.

## Building (Out-of-Tree Clang/LLVM)

```sh
mkdir -p build && cd build
/path/to/lovelibc/configure --prefix=/path/to/install \
    CC=clang AR=llvm-ar RANLIB=llvm-ranlib
make -j"$(nproc)"
make install
```

See [INSTALL](INSTALL) for additional configuration and toolchain notes, and visit upstream musl at <https://musl.libc.org/>.

## License

`lovelibc` is distributed under the MIT license; see [COPYRIGHT](COPYRIGHT) for full terms and copyright notices.
