/* ARM state only. The nano library on this toolchain mixes ARM and Thumb
   and its linker-generated interworking pointers lack bFLT relocations. */
#include <stdint.h>
#include <string.h>

size_t strlen(const char *s)
{
    const char *p = s;
    while (*p)
    {
        ++p;
    }
    return p - s;
}

void *memmove(void *dst, const void *src, size_t n)
{
    unsigned char *d = dst;
    const unsigned char *s = src;
    if ((uintptr_t)d <= (uintptr_t)s)
    {
        for (size_t i = 0; i < n; ++i)
        {
            d[i] = s[i];
        }
    }
    else
    {
        while (n)
        {
            --n;
            d[n] = s[n];
        }
    }
    return dst;
}

char *strchr(const char *s, int c)
{
    for (;; ++s)
    {
        if (*s == (char)c)
        {
            return (char *)s;
        }
        if (!*s)
        {
            return NULL;
        }
    }
}

int strncmp(const char *s, const char *t, size_t n)
{
    while (n--)
    {
        if (!*s || *s != *t)
        {
            return (unsigned char)*s - (unsigned char)*t;
        }
        ++s;
        ++t;
    }
    return 0;
}

int strcmp(const char *s, const char *t)
{
    return strncmp(s, t, SIZE_MAX);
}

char *strstr(const char *s, const char *needle)
{
    size_t n = strlen(needle);
    do
    {
        if (!strncmp(s, needle, n))
        {
            return (char *)s;
        }
    } while (*s++);
    return NULL;
}

char *strcpy(char *d, const char *s)
{
    return memcpy(d, s, strlen(s) + 1);
}

#ifdef CAMERA_SYSTEM
char *strncpy(char *d, const char *s, size_t n)
{
    size_t i = 0;
    while (i < n && s[i])
    {
        d[i] = s[i];
        ++i;
    }
    memset(d + i, 0, n - i);
    return d;
}
#endif

char *strcat(char *d, const char *s)
{
    strcpy(d + strlen(d), s);
    return d;
}
