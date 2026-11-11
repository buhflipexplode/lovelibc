#include <string.h>
#include "pthread_impl.h"
#include "libc.h"

void __reset_tls()
{
	pthread_t self = __pthread_self();
	struct tls_module *p;
	size_t i, n = self->dtv[0];
	if (n) for (p=libc.tls_head, i=1; p && i<=n; i++, p=p->next) {
		if (!p->size || !self->dtv[i]) continue;
		char *mem = (char *)(self->dtv[i] - DTP_OFFSET);
		if (p->len) memcpy(mem, p->image, p->len);
		if (p->size > p->len)
			memset(mem+p->len, 0, p->size - p->len);
	}
}
