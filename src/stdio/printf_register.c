#include <printf.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <limits.h>
#include <errno.h>
#include "lock.h"

#define MAX_MODIFIERS 16
#define MAX_CUSTOM_TYPES (256 - PA_LAST)

struct spec_entry {
	printf_function *func;
	printf_arginfo_size_function *arginfo_size;
	printf_arginfo_function *arginfo_legacy;
	int is_size;
};

struct mod_entry {
	wchar_t *wstr;
	size_t wlen;
	unsigned short bit;
	int is_ascii;
};

static volatile int reg_lock[1];
static struct spec_entry specs[256];
static struct mod_entry mods[MAX_MODIFIERS];
static size_t nmods;
static size_t active_specs;
static int custom_active;
static printf_va_arg_function *type_funcs[MAX_CUSTOM_TYPES];
static int ntypes;

hidden int __printf_custom_enabled(void)
{
	return __atomic_load_n(&custom_active, __ATOMIC_ACQUIRE);
}

int register_printf_specifier(int spec, printf_function *func,
                              printf_arginfo_size_function *arginfo)
{
	if (spec <= 0 || spec > 0xff || (func == NULL) != (arginfo == NULL)) {
		errno = EINVAL;
		return -1;
	}
	LOCK(reg_lock);
	if (!specs[spec].func && func)
		active_specs++;
	else if (specs[spec].func && !func)
		active_specs--;
	specs[spec].func = func;
	specs[spec].arginfo_size = arginfo;
	specs[spec].arginfo_legacy = NULL;
	specs[spec].is_size = (func != NULL);
	__atomic_store_n(&custom_active, (active_specs > 0 || nmods > 0), __ATOMIC_RELEASE);
	UNLOCK(reg_lock);
	return 0;
}

int register_printf_function(int spec, printf_function *func,
                             printf_arginfo_function *arginfo)
{
	if (spec <= 0 || spec > 0xff || (func == NULL) != (arginfo == NULL)) {
		errno = EINVAL;
		return -1;
	}
	LOCK(reg_lock);
	if (!specs[spec].func && func)
		active_specs++;
	else if (specs[spec].func && !func)
		active_specs--;
	specs[spec].func = func;
	specs[spec].arginfo_size = NULL;
	specs[spec].arginfo_legacy = arginfo;
	specs[spec].is_size = 0;
	__atomic_store_n(&custom_active, (active_specs > 0 || nmods > 0), __ATOMIC_RELEASE);
	UNLOCK(reg_lock);
	return 0;
}

int register_printf_modifier(const wchar_t *str)
{
	size_t len, i;
	wchar_t *copy;
	int is_ascii = 1;
	unsigned short bit;

	if (!str || !*str) {
		errno = EINVAL;
		return -1;
	}
	len = wcslen(str);
	for (i = 0; i < len; i++) {
		if ((wint_t)str[i] >= 0x80) {
			is_ascii = 0;
			break;
		}
	}
	copy = malloc((len + 1) * sizeof(wchar_t));
	if (!copy) {
		errno = ENOMEM;
		return -1;
	}
	memcpy(copy, str, (len + 1) * sizeof(wchar_t));

	LOCK(reg_lock);
	if (nmods >= MAX_MODIFIERS) {
		UNLOCK(reg_lock);
		free(copy);
		errno = ENOSPC;
		return -1;
	}
	bit = (unsigned short)(1U << nmods);
	mods[nmods].wstr = copy;
	mods[nmods].wlen = len;
	mods[nmods].bit = bit;
	mods[nmods].is_ascii = is_ascii;
	nmods++;
	__atomic_store_n(&custom_active, 1, __ATOMIC_RELEASE);
	UNLOCK(reg_lock);
	return (int)bit;
}

int register_printf_type(printf_va_arg_function *fct)
{
	int id;

	if (!fct) {
		errno = EINVAL;
		return -1;
	}
	LOCK(reg_lock);
	if (ntypes >= MAX_CUSTOM_TYPES) {
		UNLOCK(reg_lock);
		errno = ENOSPC;
		return -1;
	}
	id = PA_LAST + ntypes;
	type_funcs[ntypes++] = fct;
	UNLOCK(reg_lock);
	return id;
}

hidden size_t __printf_match_mod_mb(const char *s, unsigned short *mask)
{
	size_t i, best_wlen = 0, best_bytelen = 0;
	unsigned short best_bit = 0;

	if (!__printf_custom_enabled()) {
		*mask = 0;
		return 0;
	}

	LOCK(reg_lock);
	for (i = 0; i < nmods; i++) {
		size_t wlen = mods[i].wlen;
		size_t k;
		if (wlen < best_wlen)
			continue;
		if (mods[i].is_ascii) {
			for (k = 0; k < wlen; k++) {
				if ((unsigned char)s[k] != (unsigned char)mods[i].wstr[k])
					break;
			}
			if (k == wlen) {
				best_wlen = wlen;
				best_bytelen = wlen;
				best_bit = mods[i].bit;
			}
		} else {
			mbstate_t st = {0};
			const char *p = s;
			for (k = 0; k < wlen; k++) {
				wchar_t wc;
				size_t r = mbrtowc(&wc, p, MB_LEN_MAX, &st);
				if (r == (size_t)-1 || r == (size_t)-2 || r == 0 ||
				    wc != mods[i].wstr[k])
					break;
				p += r;
			}
			if (k == wlen) {
				best_wlen = wlen;
				best_bytelen = (size_t)(p - s);
				best_bit = mods[i].bit;
			}
		}
	}
	UNLOCK(reg_lock);

	*mask = best_bit;
	return best_bytelen;
}

hidden size_t __printf_match_mod_wc(const wchar_t *s, unsigned short *mask)
{
	size_t i, best_wlen = 0;
	unsigned short best_bit = 0;

	if (!__printf_custom_enabled()) {
		*mask = 0;
		return 0;
	}

	LOCK(reg_lock);
	for (i = 0; i < nmods; i++) {
		size_t wlen = mods[i].wlen;
		if (wlen < best_wlen)
			continue;
		if (wcsncmp(s, mods[i].wstr, wlen) == 0) {
			best_wlen = wlen;
			best_bit = mods[i].bit;
		}
	}
	UNLOCK(reg_lock);

	*mask = best_bit;
	return best_wlen;
}

hidden int __printf_spec_query(int spec, const struct printf_info *info,
                               size_t n, int *argtypes, int *sizes,
                               printf_function **func_out)
{
	printf_function *func;
	printf_arginfo_size_function *ai_sz;
	printf_arginfo_function *ai_leg;
	int is_sz;
	int r;

	if (spec <= 0 || spec > 0xff || !__printf_custom_enabled())
		return -1;

	LOCK(reg_lock);
	func = specs[spec].func;
	ai_sz = specs[spec].arginfo_size;
	ai_leg = specs[spec].arginfo_legacy;
	is_sz = specs[spec].is_size;
	UNLOCK(reg_lock);

	if (!func)
		return -1;

	if (is_sz) {
		r = ai_sz(info, n, argtypes, sizes);
	} else {
		r = ai_leg(info, n, argtypes);
		if (r > 0 && sizes) {
			size_t lim = (size_t)r < n ? (size_t)r : n;
			for (size_t i = 0; i < lim; i++)
				sizes[i] = 0;
		}
	}
	if (r < 0)
		return -1;
	if (func_out)
		*func_out = func;
	return r;
}

hidden int __printf_extract_arg(int argtype, va_list *ap, void *dst)
{
	int base = argtype & ~PA_FLAG_MASK;

	if (argtype & PA_FLAG_PTR) {
		*(void **)dst = va_arg(*ap, void *);
		return 0;
	}
	if (base >= PA_LAST && base <= 255) {
		printf_va_arg_function *fct;
		LOCK(reg_lock);
		fct = type_funcs[base - PA_LAST];
		UNLOCK(reg_lock);
		if (!fct)
			return -1;
		fct(dst, ap);
		return 0;
	}
	switch (base) {
	case PA_INT:
		if (argtype & PA_FLAG_LONG_LONG)
			*(long long *)dst = va_arg(*ap, long long);
		else if (argtype & PA_FLAG_LONG)
			*(long *)dst = va_arg(*ap, long);
		else
			*(int *)dst = va_arg(*ap, int);
		return 0;
	case PA_CHAR:
		*(int *)dst = va_arg(*ap, int);
		return 0;
	case PA_WCHAR:
		*(wchar_t *)dst = (wchar_t)va_arg(*ap, wint_t);
		return 0;
	case PA_STRING:
		*(const char **)dst = va_arg(*ap, const char *);
		return 0;
	case PA_WSTRING:
		*(const wchar_t **)dst = va_arg(*ap, const wchar_t *);
		return 0;
	case PA_POINTER:
		*(const void **)dst = va_arg(*ap, const void *);
		return 0;
	case PA_FLOAT:
		*(float *)dst = (float)va_arg(*ap, double);
		return 0;
	case PA_DOUBLE:
		if (argtype & PA_FLAG_LONG_DOUBLE)
			*(long double *)dst = va_arg(*ap, long double);
		else
			*(double *)dst = va_arg(*ap, double);
		return 0;
	default:
		return -1;
	}
}
