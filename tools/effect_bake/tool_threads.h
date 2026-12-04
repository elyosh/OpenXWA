/* Thread pool and timer used by the explosion tools. */
#ifndef TOOL_THREADS_H
#define TOOL_THREADS_H

#define MAX_THREADS 64

/* Number of threads parallel_for uses (1 to MAX_THREADS), set from --threads. */
extern int g_threads;

/* Returns the current time in seconds, from an arbitrary origin. */
double now_s(void);

/* Work function for parallel_for. `thread` is the index of the worker running it (0 to thread count - 1), for
 * per-thread buffers. */
typedef void (*ItemFunc)(void* context, int item, int thread);

/* Runs func on items 0 to count - 1 with g_threads threads and returns when all are done. Items are handed out in
 * chunks, in no fixed order. */
void parallel_for(int count, ItemFunc func, void* context);

/* Same as parallel_for with at most max_threads threads, for items that each hold a lot of memory. */
void parallel_for_threads(int count, int max_threads, ItemFunc func, void* context);

#endif
