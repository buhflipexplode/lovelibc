#define _GNU_SOURCE
#include <errno.h>
#include <netdb.h>
#include <pthread.h>
#include <signal.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
#include "pthread_impl.h"

enum {
	GAI_ST_QUEUED = 0,
	GAI_ST_RUNNING = 1,
	GAI_ST_DONE = 2,
	GAI_ST_CANCELED = 3
};

struct gai_item {
	struct gaicb *cb;
	int state;
	struct gai_item *next;
};

struct gai_batch {
	int nitems;
	int has_sev;
	struct sigevent sev;
	struct gai_item items[];
};

static pthread_mutex_t gai_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t gai_cond = PTHREAD_COND_INITIALIZER;
static struct gai_item *gai_active_head;

static void gai_link(struct gai_item *it)
{
	it->next = gai_active_head;
	gai_active_head = it;
}

static void gai_unlink(struct gai_item *it)
{
	struct gai_item **pp = &gai_active_head;
	while (*pp) {
		if (*pp == it) {
			*pp = it->next;
			it->next = 0;
			return;
		}
		pp = &(*pp)->next;
	}
}

static void gai_notify(const struct sigevent *sev)
{
	if (sev->sigev_notify == SIGEV_SIGNAL) {
		kill(getpid(), sev->sigev_signo);
	} else if (sev->sigev_notify == SIGEV_THREAD && sev->sigev_notify_function) {
		sev->sigev_notify_function(sev->sigev_value);
	}
}

static void *gai_worker(void *arg)
{
	struct gai_batch *b = arg;
	for (int i = 0; i < b->nitems; i++) {
		struct gai_item *it = &b->items[i];
		const char *name, *service;
		const struct addrinfo *req;
		struct gaicb *cb;
		struct addrinfo *res = 0;
		int rc;

		__pthread_mutex_lock(&gai_lock);
		if (it->state != GAI_ST_QUEUED || !it->cb) {
			__pthread_mutex_unlock(&gai_lock);
			continue;
		}
		it->state = GAI_ST_RUNNING;
		cb = it->cb;
		name = cb->ar_name;
		service = cb->ar_service;
		req = cb->ar_request;
		__pthread_mutex_unlock(&gai_lock);

		rc = getaddrinfo(name, service, req, &res);

		__pthread_mutex_lock(&gai_lock);
		cb->ar_result = res;
		__atomic_store_n(&cb->__return, rc, __ATOMIC_RELEASE);
		it->state = GAI_ST_DONE;
		gai_unlink(it);
		__private_cond_signal(&gai_cond, -1);
		__pthread_mutex_unlock(&gai_lock);
	}
	if (b->has_sev)
		gai_notify(&b->sev);
	free(b);
	return 0;
}

int getaddrinfo_a(int mode, struct gaicb *__restrict const list[], int nitems,
                  struct sigevent *__restrict sevp)
{
	int pending = 0;

	if ((mode != GAI_WAIT && mode != GAI_NOWAIT) || nitems < 0) {
		errno = EINVAL;
		return EAI_SYSTEM;
	}
	for (int i = 0; i < nitems; i++) {
		if (list[i]) {
			__atomic_store_n(&list[i]->__return, EAI_INPROGRESS, __ATOMIC_RELEASE);
			pending++;
		}
	}

	if (mode == GAI_WAIT) {
		for (int i = 0; i < nitems; i++) {
			struct gaicb *cb = list[i];
			struct addrinfo *res = 0;
			int rc;
			if (!cb) continue;
			rc = getaddrinfo(cb->ar_name, cb->ar_service, cb->ar_request, &res);
			cb->ar_result = res;
			__atomic_store_n(&cb->__return, rc, __ATOMIC_RELEASE);
		}
		return 0;
	}

	if (!pending) {
		if (sevp)
			gai_notify(sevp);
		return 0;
	}

	struct gai_batch *b = calloc(1, sizeof *b + (size_t)nitems * sizeof b->items[0]);
	if (!b)
		return EAI_MEMORY;
	b->nitems = nitems;
	if (sevp) {
		b->has_sev = 1;
		b->sev = *sevp;
	}

	__pthread_mutex_lock(&gai_lock);
	for (int i = 0; i < nitems; i++) {
		b->items[i].cb = list[i];
		b->items[i].state = list[i] ? GAI_ST_QUEUED : GAI_ST_DONE;
		if (list[i])
			gai_link(&b->items[i]);
	}

	pthread_attr_t attr;
	pthread_t td;
	pthread_attr_init(&attr);
	pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
	int err = __pthread_create(&td, &attr, gai_worker, b);
	pthread_attr_destroy(&attr);
	if (err) {
		for (int i = 0; i < nitems; i++) {
			if (b->items[i].cb)
				gai_unlink(&b->items[i]);
		}
		__pthread_mutex_unlock(&gai_lock);
		free(b);
		errno = err;
		return EAI_SYSTEM;
	}
	__pthread_mutex_unlock(&gai_lock);
	return 0;
}

int gai_error(struct gaicb *req)
{
	return __atomic_load_n(&req->__return, __ATOMIC_ACQUIRE);
}

int gai_cancel(struct gaicb *req)
{
	int found_running = 0;
	int canceled_any = 0;

	__pthread_mutex_lock(&gai_lock);
	if (!req) {
		struct gai_item *it = gai_active_head;
		while (it) {
			struct gai_item *next = it->next;
			if (it->state == GAI_ST_QUEUED && it->cb) {
				it->state = GAI_ST_CANCELED;
				__atomic_store_n(&it->cb->__return, EAI_CANCELED, __ATOMIC_RELEASE);
				gai_unlink(it);
				canceled_any = 1;
			} else if (it->state == GAI_ST_RUNNING) {
				found_running = 1;
			}
			it = next;
		}
		if (canceled_any)
			__private_cond_signal(&gai_cond, -1);
		__pthread_mutex_unlock(&gai_lock);
		if (found_running)
			return EAI_NOTCANCELED;
		return canceled_any ? EAI_CANCELED : EAI_ALLDONE;
	}

	for (struct gai_item *it = gai_active_head; it; it = it->next) {
		if (it->cb != req) continue;
		if (it->state == GAI_ST_QUEUED) {
			it->state = GAI_ST_CANCELED;
			__atomic_store_n(&req->__return, EAI_CANCELED, __ATOMIC_RELEASE);
			gai_unlink(it);
			__private_cond_signal(&gai_cond, -1);
			__pthread_mutex_unlock(&gai_lock);
			return EAI_CANCELED;
		}
		if (it->state == GAI_ST_RUNNING) {
			__pthread_mutex_unlock(&gai_lock);
			return EAI_NOTCANCELED;
		}
	}
	__pthread_mutex_unlock(&gai_lock);
	return EAI_ALLDONE;
}

int gai_suspend(const struct gaicb *const list[], int nitems, const struct timespec *timeout)
{
	struct timespec abs_ts;
	int have_deadline = 0;

	if (nitems < 0) {
		errno = EINVAL;
		return EAI_SYSTEM;
	}
	if (timeout) {
		if (timeout->tv_sec < 0 || timeout->tv_nsec < 0 || timeout->tv_nsec >= 1000000000L) {
			errno = EINVAL;
			return EAI_SYSTEM;
		}
		clock_gettime(CLOCK_REALTIME, &abs_ts);
		abs_ts.tv_sec += timeout->tv_sec;
		abs_ts.tv_nsec += timeout->tv_nsec;
		if (abs_ts.tv_nsec >= 1000000000L) {
			abs_ts.tv_sec++;
			abs_ts.tv_nsec -= 1000000000L;
		}
		have_deadline = 1;
	}

	__pthread_mutex_lock(&gai_lock);
	for (;;) {
		int any_non_null = 0;
		for (int i = 0; i < nitems; i++) {
			if (!list[i]) continue;
			any_non_null = 1;
			if (__atomic_load_n(&list[i]->__return, __ATOMIC_ACQUIRE) != EAI_INPROGRESS) {
				__pthread_mutex_unlock(&gai_lock);
				return 0;
			}
		}
		if (!any_non_null) {
			__pthread_mutex_unlock(&gai_lock);
			return EAI_ALLDONE;
		}
		int rc = have_deadline
			? __pthread_cond_timedwait(&gai_cond, &gai_lock, &abs_ts)
			: __pthread_cond_timedwait(&gai_cond, &gai_lock, 0);
		if (rc == ETIMEDOUT) {
			__pthread_mutex_unlock(&gai_lock);
			return EAI_AGAIN;
		}
		if (rc == EINTR) {
			__pthread_mutex_unlock(&gai_lock);
			return EAI_INTR;
		}
	}
}
