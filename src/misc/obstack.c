#include <limits.h>
#include <obstack.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
	DEFAULT_CHUNK_SIZE = 4096 - 4 * (int)sizeof(void *),
	CHUNK_GROWTH_SLACK = 100
};

int obstack_exit_failure = EXIT_FAILURE;

static void print_and_abort(void)
{
	fputs("memory exhausted\n", stderr);
	exit(obstack_exit_failure);
}

void (*obstack_alloc_failed_handler)(void) = print_and_abort;

static void obstack_fail(struct obstack *h)
{
	h->alloc_failed = 1;
	(*obstack_alloc_failed_handler)();
}

static struct _obstack_chunk *call_chunkfun(struct obstack *h, long size)
{
	if (h->use_extra_arg)
		return h->chunkfun(h->extra_arg, size);
	return ((struct _obstack_chunk *(*)(long))(void (*)(void))h->chunkfun)(size);
}

static void call_freefun(struct obstack *h, struct _obstack_chunk *chunk)
{
	if (h->use_extra_arg)
		h->freefun(h->extra_arg, chunk);
	else
		((void (*)(void *))(void (*)(void))h->freefun)(chunk);
}

static int default_alignment(void)
{
	struct max_align_probe {
		char c;
		union {
			long long ll;
			long double ld;
			void *p;
		} u;
	};
	return (int)offsetof(struct max_align_probe, u);
}

static int obstack_begin_worker(struct obstack *h, int size, int alignment,
	struct _obstack_chunk *(*chunkfun)(void *, long),
	void (*freefun)(void *, struct _obstack_chunk *),
	void *arg, int use_extra)
{
	if (alignment == 0)
		alignment = default_alignment();
	if (size == 0)
		size = DEFAULT_CHUNK_SIZE;

	h->chunk_size = size;
	h->alignment_mask = alignment - 1;
	h->chunkfun = chunkfun;
	h->freefun = freefun;
	h->extra_arg = arg;
	h->use_extra_arg = use_extra ? 1 : 0;

	struct _obstack_chunk *chunk = call_chunkfun(h, h->chunk_size);
	if (!chunk) {
		obstack_fail(h);
		return 0;
	}

	h->chunk = chunk;
	chunk->prev = 0;
	chunk->limit = h->chunk_limit = (char *)chunk + h->chunk_size;
	h->object_base = h->next_free =
		__PTR_ALIGN((char *)chunk, chunk->contents, h->alignment_mask);
	if ((size_t)(h->object_base - (char *)chunk) >
	    (size_t)(h->chunk_limit - (char *)chunk))
		h->object_base = h->next_free = h->chunk_limit;
	h->maybe_empty_object = 0;
	h->alloc_failed = 0;
	return 1;
}

int _obstack_begin(struct obstack *h, int size, int alignment,
	void *(*chunkfun)(long), void (*freefun)(void *))
{
	return obstack_begin_worker(h, size, alignment,
		(struct _obstack_chunk *(*)(void *, long))(void (*)(void))chunkfun,
		(void (*)(void *, struct _obstack_chunk *))(void (*)(void))freefun,
		0, 0);
}

int _obstack_begin_1(struct obstack *h, int size, int alignment,
	void *(*chunkfun)(void *, long), void (*freefun)(void *, void *), void *arg)
{
	return obstack_begin_worker(h, size, alignment,
		(struct _obstack_chunk *(*)(void *, long))(void (*)(void))chunkfun,
		(void (*)(void *, struct _obstack_chunk *))(void (*)(void))freefun,
		arg, 1);
}

void _obstack_newchunk(struct obstack *h, int length)
{
	struct _obstack_chunk *old_chunk = h->chunk;
	ptrdiff_t obj_size = h->next_free - h->object_base;

	if (length < 0 || obj_size < 0) {
		obstack_fail(h);
		return;
	}

	size_t hdr_pad = (size_t)h->alignment_mask + offsetof(struct _obstack_chunk, contents);
	size_t slack = ((size_t)obj_size >> 3) + CHUNK_GROWTH_SLACK;
	if ((size_t)length > (size_t)LONG_MAX - (size_t)obj_size ||
	    hdr_pad > (size_t)LONG_MAX - (size_t)obj_size - (size_t)length ||
	    slack > (size_t)LONG_MAX - (size_t)obj_size - (size_t)length - hdr_pad) {
		obstack_fail(h);
		return;
	}

	long new_size = (long)((size_t)obj_size + (size_t)length + hdr_pad + slack);
	if (new_size < h->chunk_size)
		new_size = h->chunk_size;

	struct _obstack_chunk *new_chunk = call_chunkfun(h, new_size);
	if (!new_chunk) {
		obstack_fail(h);
		return;
	}

	h->chunk = new_chunk;
	new_chunk->prev = old_chunk;
	new_chunk->limit = h->chunk_limit = (char *)new_chunk + new_size;

	char *object_base = __PTR_ALIGN((char *)new_chunk, new_chunk->contents,
		h->alignment_mask);
	if (obj_size > 0)
		memcpy(object_base, h->object_base, (size_t)obj_size);

	/*
	 * If the growing object occupied the very beginning of old_chunk and no
	 * zero-length object was previously finished at that same address
	 * (maybe_empty_object == 0), old_chunk holds no live finished objects and
	 * can be released immediately.
	 */
	if (!h->maybe_empty_object &&
	    h->object_base == __PTR_ALIGN((char *)old_chunk,
		old_chunk->contents, h->alignment_mask)) {
		new_chunk->prev = old_chunk->prev;
		call_freefun(h, old_chunk);
	}

	h->object_base = object_base;
	h->next_free = object_base + obj_size;
	h->maybe_empty_object = 0;
}

static int ptr_outside_chunk(const struct _obstack_chunk *lp, const void *obj)
{
	return (uintptr_t)lp >= (uintptr_t)obj || (uintptr_t)lp->limit < (uintptr_t)obj;
}

int _obstack_allocated_p(struct obstack *h, void *obj)
{
	struct _obstack_chunk *lp = h->chunk;
	while (lp && ptr_outside_chunk(lp, obj))
		lp = lp->prev;
	return lp != 0;
}

void (obstack_free)(struct obstack *h, void *obj)
{
	struct _obstack_chunk *lp = h->chunk;
	while (lp && ptr_outside_chunk(lp, obj)) {
		struct _obstack_chunk *plp = lp->prev;
		call_freefun(h, lp);
		lp = plp;
		h->maybe_empty_object = 1;
	}
	if (lp) {
		h->object_base = h->next_free = (char *)obj;
		h->chunk_limit = lp->limit;
		h->chunk = lp;
	} else if (obj != 0) {
		abort();
	} else {
		h->chunk = 0;
		h->object_base = 0;
		h->next_free = 0;
		h->chunk_limit = 0;
	}
}

weak_alias(obstack_free, _obstack_free);

int _obstack_memory_used(struct obstack *h)
{
	int nbytes = 0;
	for (struct _obstack_chunk *lp = h->chunk; lp; lp = lp->prev)
		nbytes += (int)(lp->limit - (char *)lp);
	return nbytes;
}
