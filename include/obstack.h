#ifndef _OBSTACK_H
#define _OBSTACK_H

#ifdef __cplusplus
extern "C" {
#endif

#include <features.h>
#include <string.h>
#define __NEED___isoc_va_list
#include <bits/alltypes.h>

#ifndef __PTRDIFF_TYPE__
#include <stddef.h>
#define PTR_INT_TYPE ptrdiff_t
#else
#define PTR_INT_TYPE __PTRDIFF_TYPE__
#endif

struct _obstack_chunk {
	char *limit;
	struct _obstack_chunk *prev;
	char contents[4];
};

struct obstack {
	long chunk_size;
	struct _obstack_chunk *chunk;
	char *object_base;
	char *next_free;
	char *chunk_limit;
	union {
		PTR_INT_TYPE tempint;
		void *tempptr;
	} temp;
	int alignment_mask;
	struct _obstack_chunk *(*chunkfun)(void *, long);
	void (*freefun)(void *, struct _obstack_chunk *);
	void *extra_arg;
	unsigned use_extra_arg : 1;
	unsigned maybe_empty_object : 1;
	unsigned alloc_failed : 1;
};

extern void (*obstack_alloc_failed_handler)(void);
extern int obstack_exit_failure;

#ifndef __obstack_free
#define __obstack_free obstack_free
#endif

void _obstack_newchunk(struct obstack *, int);
int _obstack_begin(struct obstack *, int, int,
	void *(*)(long), void (*)(void *));
int _obstack_begin_1(struct obstack *, int, int,
	void *(*)(void *, long), void (*)(void *, void *), void *);
int _obstack_memory_used(struct obstack *);
void __obstack_free(struct obstack *, void *);
int obstack_printf(struct obstack *__restrict, const char *__restrict, ...);
int obstack_vprintf(struct obstack *__restrict, const char *__restrict, __isoc_va_list);

#define __BPTR_ALIGN(B, P, A) \
	((B) + ((((P) - (B)) + (A)) & ~(PTR_INT_TYPE)(A)))

#define __PTR_ALIGN(B, P, A) \
	((char *)(((PTR_INT_TYPE)(P) + (A)) & ~(PTR_INT_TYPE)(A)))

#define obstack_init(h) \
	_obstack_begin((h), 0, 0, \
		(void *(*)(long))obstack_chunk_alloc, \
		(void (*)(void *))obstack_chunk_free)

#define obstack_begin(h, size) \
	_obstack_begin((h), (size), 0, \
		(void *(*)(long))obstack_chunk_alloc, \
		(void (*)(void *))obstack_chunk_free)

#define obstack_specify_allocation(h, size, alignment, chunkfun, freefun) \
	_obstack_begin((h), (size), (alignment), \
		(void *(*)(long))(chunkfun), \
		(void (*)(void *))(freefun))

#define obstack_specify_allocation_with_arg(h, size, alignment, chunkfun, freefun, arg) \
	_obstack_begin_1((h), (size), (alignment), \
		(void *(*)(void *, long))(chunkfun), \
		(void (*)(void *, void *))(freefun), (arg))

#define obstack_chunkfun(h, newchunkfun) \
	((h)->chunkfun = (struct _obstack_chunk *(*)(void *, long))(newchunkfun))

#define obstack_freefun(h, newfreefun) \
	((h)->freefun = (void (*)(void *, struct _obstack_chunk *))(newfreefun))

#define obstack_chunk_size(h) ((h)->chunk_size)
#define obstack_alignment_mask(h) ((h)->alignment_mask)

#define obstack_base(h) ((void *)(h)->object_base)
#define obstack_next_free(h) ((h)->next_free)
#define obstack_object_size(h) ((unsigned)((h)->next_free - (h)->object_base))
#define obstack_room(h) ((unsigned)((h)->chunk_limit - (h)->next_free))
#define obstack_memory_used(h) _obstack_memory_used(h)

#define obstack_1grow_fast(h, achar) (*((h)->next_free)++ = (achar))
#define obstack_blank_fast(h, n) ((h)->next_free += (n))

#ifdef __GNUC__

#define obstack_empty_p(h) \
	__extension__ ({ \
		const struct obstack *__o = (h); \
		(__o->chunk->prev == 0 && \
		 __o->next_free == __PTR_ALIGN((const char *)__o->chunk, \
			__o->chunk->contents, __o->alignment_mask)); \
	})

#define obstack_make_room(h, length) \
	__extension__ ({ \
		struct obstack *__o = (h); \
		int __len = (length); \
		if (__o->chunk_limit - __o->next_free < __len) \
			_obstack_newchunk(__o, __len); \
		(void)0; \
	})

#define obstack_grow(h, where, length) \
	__extension__ ({ \
		struct obstack *__o = (h); \
		int __len = (length); \
		const void *__w = (where); \
		if (__o->chunk_limit - __o->next_free < __len) \
			_obstack_newchunk(__o, __len); \
		if (__len > 0) \
			memcpy(__o->next_free, __w, (size_t)__len); \
		__o->next_free += __len; \
		(void)0; \
	})

#define obstack_grow0(h, where, length) \
	__extension__ ({ \
		struct obstack *__o = (h); \
		int __len = (length); \
		const void *__w = (where); \
		if (__o->chunk_limit - __o->next_free < __len + 1) \
			_obstack_newchunk(__o, __len + 1); \
		if (__len > 0) \
			memcpy(__o->next_free, __w, (size_t)__len); \
		__o->next_free[__len] = 0; \
		__o->next_free += __len + 1; \
		(void)0; \
	})

#define obstack_1grow(h, achar) \
	__extension__ ({ \
		struct obstack *__o = (h); \
		if (__o->next_free + 1 > __o->chunk_limit) \
			_obstack_newchunk(__o, 1); \
		obstack_1grow_fast(__o, (achar)); \
	})

#define obstack_ptr_grow_fast(h, aptr) \
	__extension__ ({ \
		struct obstack *__o = (h); \
		const void *__p = (aptr); \
		memcpy(__o->next_free, &__p, sizeof(void *)); \
		__o->next_free += sizeof(void *); \
	})

#define obstack_ptr_grow(h, aptr) \
	__extension__ ({ \
		struct obstack *__o = (h); \
		const void *__p = (aptr); \
		if (__o->chunk_limit - __o->next_free < (PTR_INT_TYPE)sizeof(void *)) \
			_obstack_newchunk(__o, (int)sizeof(void *)); \
		memcpy(__o->next_free, &__p, sizeof(void *)); \
		__o->next_free += sizeof(void *); \
	})

#define obstack_int_grow_fast(h, aint) \
	__extension__ ({ \
		struct obstack *__o = (h); \
		int __i = (aint); \
		memcpy(__o->next_free, &__i, sizeof(int)); \
		__o->next_free += sizeof(int); \
	})

#define obstack_int_grow(h, aint) \
	__extension__ ({ \
		struct obstack *__o = (h); \
		int __i = (aint); \
		if (__o->chunk_limit - __o->next_free < (PTR_INT_TYPE)sizeof(int)) \
			_obstack_newchunk(__o, (int)sizeof(int)); \
		memcpy(__o->next_free, &__i, sizeof(int)); \
		__o->next_free += sizeof(int); \
	})

#define obstack_blank(h, length) \
	__extension__ ({ \
		struct obstack *__o = (h); \
		int __len = (length); \
		if (__o->chunk_limit - __o->next_free < __len) \
			_obstack_newchunk(__o, __len); \
		obstack_blank_fast(__o, __len); \
	})

#define obstack_finish(h) \
	__extension__ ({ \
		struct obstack *__o = (h); \
		void *__val = (void *)__o->object_base; \
		if (__o->next_free == __val) \
			__o->maybe_empty_object = 1; \
		__o->next_free = __PTR_ALIGN((char *)__o->chunk, \
			__o->next_free, __o->alignment_mask); \
		if ((size_t)__o->next_free - (size_t)__o->chunk > \
		    (size_t)__o->chunk_limit - (size_t)__o->chunk) \
			__o->next_free = __o->chunk_limit; \
		__o->object_base = __o->next_free; \
		__val; \
	})

#define obstack_alloc(h, length) \
	__extension__ ({ \
		struct obstack *__h = (h); \
		obstack_blank(__h, (length)); \
		obstack_finish(__h); \
	})

#define obstack_copy(h, where, length) \
	__extension__ ({ \
		struct obstack *__h = (h); \
		obstack_grow(__h, (where), (length)); \
		obstack_finish(__h); \
	})

#define obstack_copy0(h, where, length) \
	__extension__ ({ \
		struct obstack *__h = (h); \
		obstack_grow0(__h, (where), (length)); \
		obstack_finish(__h); \
	})

#define obstack_free(h, obj) \
	__extension__ ({ \
		struct obstack *__o = (h); \
		void *__obj = (void *)(obj); \
		if ((const char *)__obj > (const char *)__o->chunk && \
		    (const char *)__obj < (const char *)__o->chunk_limit) \
			__o->next_free = __o->object_base = (char *)__obj; \
		else \
			__obstack_free(__o, __obj); \
	})

#else

#define obstack_empty_p(h) \
	((h)->chunk->prev == 0 && \
	 (h)->next_free == __PTR_ALIGN((char *)(h)->chunk, \
		(h)->chunk->contents, (h)->alignment_mask))

#define obstack_make_room(h, length) \
	((h)->temp.tempint = (length), \
	 (((h)->chunk_limit - (h)->next_free < (h)->temp.tempint) \
	  ? (_obstack_newchunk((h), (h)->temp.tempint), 0) : 0), \
	 (void)0)

#define obstack_grow(h, where, length) \
	((h)->temp.tempint = (length), \
	 (((h)->chunk_limit - (h)->next_free < (h)->temp.tempint) \
	  ? (_obstack_newchunk((h), (h)->temp.tempint), 0) : 0), \
	 memcpy((h)->next_free, (where), (size_t)(h)->temp.tempint), \
	 (h)->next_free += (h)->temp.tempint, \
	 (void)0)

#define obstack_grow0(h, where, length) \
	((h)->temp.tempint = (length), \
	 (((h)->chunk_limit - (h)->next_free < (h)->temp.tempint + 1) \
	  ? (_obstack_newchunk((h), (h)->temp.tempint + 1), 0) : 0), \
	 memcpy((h)->next_free, (where), (size_t)(h)->temp.tempint), \
	 (h)->next_free[(h)->temp.tempint] = 0, \
	 (h)->next_free += (h)->temp.tempint + 1, \
	 (void)0)

#define obstack_1grow(h, achar) \
	((((h)->next_free + 1 > (h)->chunk_limit) \
	  ? (_obstack_newchunk((h), 1), 0) : 0), \
	 obstack_1grow_fast((h), (achar)))

#define obstack_ptr_grow_fast(h, aptr) \
	((h)->temp.tempptr = (void *)(aptr), \
	 memcpy((h)->next_free, &(h)->temp.tempptr, sizeof(void *)), \
	 (h)->next_free += sizeof(void *), \
	 (void)0)

#define obstack_ptr_grow(h, aptr) \
	((((h)->chunk_limit - (h)->next_free < (PTR_INT_TYPE)sizeof(void *)) \
	  ? (_obstack_newchunk((h), (int)sizeof(void *)), 0) : 0), \
	 obstack_ptr_grow_fast((h), (aptr)))

#define obstack_int_grow_fast(h, aint) \
	((h)->temp.tempint = (aint), \
	 memcpy((h)->next_free, &(h)->temp.tempint, sizeof(int)), \
	 (h)->next_free += sizeof(int), \
	 (void)0)

#define obstack_int_grow(h, aint) \
	((((h)->chunk_limit - (h)->next_free < (PTR_INT_TYPE)sizeof(int)) \
	  ? (_obstack_newchunk((h), (int)sizeof(int)), 0) : 0), \
	 obstack_int_grow_fast((h), (aint)))

#define obstack_blank(h, length) \
	((h)->temp.tempint = (length), \
	 (((h)->chunk_limit - (h)->next_free < (h)->temp.tempint) \
	  ? (_obstack_newchunk((h), (h)->temp.tempint), 0) : 0), \
	 obstack_blank_fast((h), (h)->temp.tempint))

#define obstack_finish(h) \
	((h)->temp.tempptr = (void *)(h)->object_base, \
	 (((h)->next_free == (char *)(h)->temp.tempptr) \
	  ? ((h)->maybe_empty_object = 1) : 0), \
	 (h)->next_free = __PTR_ALIGN((char *)(h)->chunk, \
		(h)->next_free, (h)->alignment_mask), \
	 (((size_t)(h)->next_free - (size_t)(h)->chunk > \
	   (size_t)(h)->chunk_limit - (size_t)(h)->chunk) \
	  ? ((h)->next_free = (h)->chunk_limit) : 0), \
	 (h)->object_base = (h)->next_free, \
	 (h)->temp.tempptr)

#define obstack_alloc(h, length) \
	(obstack_blank((h), (length)), obstack_finish(h))

#define obstack_copy(h, where, length) \
	(obstack_grow((h), (where), (length)), obstack_finish(h))

#define obstack_copy0(h, where, length) \
	(obstack_grow0((h), (where), (length)), obstack_finish(h))

#define obstack_free(h, obj) \
	((h)->temp.tempptr = (void *)(obj), \
	 (((const char *)(h)->temp.tempptr > (const char *)(h)->chunk && \
	   (const char *)(h)->temp.tempptr < (const char *)(h)->chunk_limit) \
	  ? (void)((h)->next_free = (h)->object_base = (char *)(h)->temp.tempptr) \
	  : __obstack_free((h), (h)->temp.tempptr)))

#endif

#ifdef __cplusplus
}
#endif

#endif
