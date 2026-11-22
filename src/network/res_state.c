#include <pthread.h>
#include <resolv.h>
#include <stdlib.h>

static pthread_key_t res_key;
static pthread_once_t res_once = PTHREAD_ONCE_INIT;
static int res_key_ok;
static struct __res_state main_res_fallback;

static void res_tsd_dtor(void *p)
{
	if (p && p != &main_res_fallback) {
		res_nclose((res_state)p);
		free(p);
	}
}

static void make_res_key(void)
{
	if (pthread_key_create(&res_key, res_tsd_dtor) == 0)
		res_key_ok = 1;
}

struct __res_state *__res_state(void)
{
	struct __res_state *p;

	pthread_once(&res_once, make_res_key);
	if (!res_key_ok)
		return &main_res_fallback;
	p = pthread_getspecific(res_key);
	if (!p) {
		int i;
		p = calloc(1, sizeof *p);
		if (!p)
			return &main_res_fallback;
		p->_vcsock = -1;
		for (i = 0; i < MAXNS; i++)
			p->_u._ext.nssocks[i] = -1;
		if (pthread_setspecific(res_key, p) != 0) {
			free(p);
			return &main_res_fallback;
		}
	}
	return p;
}
