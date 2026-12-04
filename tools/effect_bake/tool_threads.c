/* Thread pool and timer (tool_threads.h). */
#include "tool_threads.h"

#include <SDL3/SDL.h>

int g_threads = 1;

double now_s(void) {
	return (double)SDL_GetPerformanceCounter() / (double)SDL_GetPerformanceFrequency();
}

typedef struct ItemPool {
	ItemFunc      func;
	void*         context;
	int           count, chunk;
	SDL_AtomicInt next; /* next item to hand out */
} ItemPool;

typedef struct PoolThread {
	ItemPool* pool;
	int       index;
} PoolThread;

/* Worker loop: takes chunks of items until none are left. Taking one item at a time, the shared counter cost more than
 * the small items themselves. */
static int SDLCALL run_items(void* user) {
	const PoolThread* thread = user;
	ItemPool*         pool   = thread->pool;
	for (;;) {
		const int first = SDL_AddAtomicInt(&pool->next, pool->chunk);
		if (first >= pool->count)
			break;
		const int end = first + pool->chunk < pool->count ? first + pool->chunk : pool->count;
		for (int item = first; item < end; ++item)
			pool->func(pool->context, item, thread->index);
	}
	return 0;
}

void parallel_for(int count, ItemFunc func, void* context) {
	parallel_for_threads(count, g_threads, func, context);
}

void parallel_for_threads(int count, int max_threads, ItemFunc func, void* context) {
	max_threads           = max_threads < 1 ? 1 : max_threads > MAX_THREADS ? MAX_THREADS : max_threads;
	const int threads     = max_threads < count ? max_threads : count;
	/* about 8 chunks per thread, so the threads finish at about the same time */
	const int chunk       = threads > 0 && count / (8 * threads) > 1 ? count / (8 * threads) : 1;
	ItemPool  pool        = { func, context, count, chunk };
	SDL_SetAtomicInt(&pool.next, 0);
	PoolThread  args[MAX_THREADS];
	SDL_Thread* handles[MAX_THREADS];
	for (int i = 1; i < threads; ++i) {
		args[i]    = (PoolThread) { &pool, i };
		handles[i] = SDL_CreateThread(run_items, "items", &args[i]);
	}
	/* the calling thread works too */
	args[0] = (PoolThread) { &pool, 0 };
	run_items(&args[0]);
	for (int i = 1; i < threads; ++i)
		SDL_WaitThread(handles[i], NULL);
}
