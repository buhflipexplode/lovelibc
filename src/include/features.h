#ifndef FEATURES_H
#define FEATURES_H

/* Suppress user-space _FORTIFY_SOURCE wrappers while building libc itself so
 * internal translation units never emit recursive or PLT-bound __*_chk calls. */
#undef _FORTIFY_SOURCE
#include "../../include/features.h"

#define weak __attribute__((__weak__))
#define hidden __attribute__((__visibility__("hidden")))
#define weak_alias(old, new) \
	extern __typeof(old) new __attribute__((__weak__, __alias__(#old)))

#endif
