#define _IFUNC_ARG_HWCAP ((uint64_t)1 << 62)
#define _IFUNC_HWCAP_MAX 4

typedef struct __ifunc_arg_t {
	uint64_t _size;
	uint64_t _hwcap;
	uint64_t _hwcap2;
	uint64_t _hwcap3;
	uint64_t _hwcap4;
} __ifunc_arg_t;

enum {
	_IFUNC_ARG_AT_HWCAP = 1,
	_IFUNC_ARG_AT_HWCAP2 = 2,
	_IFUNC_ARG_AT_HWCAP3 = 3,
	_IFUNC_ARG_AT_HWCAP4 = 4
};

static __inline uint64_t __ifunc_hwcap(uint64_t __id, uint64_t __arg0, const uint64_t *__arg1)
{
	if (__arg0 & _IFUNC_ARG_HWCAP) {
		uint64_t __size = __arg1[0];
		if (__id > 0 && __id <= UINT64_MAX / sizeof(uint64_t)
		    && __id * sizeof(uint64_t) < __size)
			return __arg1[__id];
		return 0;
	}
	return __id == 1 ? __arg0 : 0;
}
