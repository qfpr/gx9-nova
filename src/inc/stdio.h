#ifndef _NOVA_FREESTANDING_STDIO_H
#define _NOVA_FREESTANDING_STDIO_H
#include <stddef.h>
int printf(const char *fmt, ...);
int snprintf(char *buf, size_t n, const char *fmt, ...);
#endif
