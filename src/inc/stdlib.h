#pragma once
#include <stddef.h>
void *malloc(size_t); void *calloc(size_t, size_t); void *realloc(void *, size_t); void free(void *);
_Noreturn void exit(int); int atoi(const char *); int abs(int);
void qsort(void *, size_t, size_t, int (*)(const void *, const void *));
