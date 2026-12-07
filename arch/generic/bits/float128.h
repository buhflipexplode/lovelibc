#ifndef _BITS_FLOAT128_H
#define _BITS_FLOAT128_H

/* Provide a _Float128 typedef when the compiler does not expose it as a
 * built-in keyword (Clang where _Float128 is still a normal identifier,
 * GCC < 7 in C, GCC < 13 in C++). */
#if !defined(__DEFINED__Float128) \
	&& (defined(__FLOAT128__) || defined(__FLT128_MANT_DIG__) \
		|| (defined(__LDBL_MANT_DIG__) && __LDBL_MANT_DIG__ == 113))
# if defined(__clang__)
#  ifndef __is_identifier
#   define __DEFINED__Float128
#  elif __is_identifier(_Float128)
#   define __DEFINED__Float128
#  endif
# elif !defined(__GNUC__) || (defined(__cplusplus) ? __GNUC__ < 13 : __GNUC__ < 7)
#  define __DEFINED__Float128
# endif
# ifdef __DEFINED__Float128
#  if defined(__FLOAT128__) || defined(__SIZEOF_FLOAT128__)
__extension__ typedef __float128 _Float128;
#  else
typedef long double _Float128;
#  endif
# endif
#endif

#endif
