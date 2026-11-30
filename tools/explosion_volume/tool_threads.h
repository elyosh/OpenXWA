/*
 * Threads and time for the explosion tools: a parallel loop over items, and a clock.
 */
#ifndef TOOL_THREADS_H
#define TOOL_THREADS_H

#define MAX_THREADS 64

/* How many threads parallel_for uses, from 1 to MAX_THREADS. The tools set it from --threads. */
extern int g_threads;

/* The time in seconds, from an arbitrary start. */
double now_s(void);

/* What parallel_for calls for each item. `thread` is the index of the thread that runs it, from 0 to the number of
 * threads - 1, so an item can use a buffer of its thread's. */
typedef void (*ItemFunc)(void* context, int item, int thread);

/* Calls func for every item from 0 to count - 1 on g_threads threads, and returns when all are done. The threads take
 * the items a chunk at a time, in no fixed order. */
void parallel_for(int count, ItemFunc func, void* context);

/* The same on at most max_threads threads, for items that each hold a lot of memory, such as a whole file. */
void parallel_for_threads(int count, int max_threads, ItemFunc func, void* context);

#endif
