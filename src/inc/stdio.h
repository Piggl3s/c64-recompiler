#pragma once
#include <stddef.h>
#include <stdarg.h>
typedef struct MiniFile FILE;
FILE *fopen(const char *, const char *); int fclose(FILE *);
int fputc(int, FILE *); int fputs(const char *, FILE *); size_t fwrite(const void *, size_t, size_t, FILE *); size_t fread(void *, size_t, size_t, FILE *);
int fprintf(FILE *, const char *, ...); int snprintf(char *, size_t, const char *, ...);
int vsnprintf(char *, size_t, const char *, va_list);
