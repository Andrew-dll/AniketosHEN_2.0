#pragma once

#include <stddef.h>
#include <stdint.h>

#define JOIN_HELPER(x, y) x##y
#define JOIN(x, y) JOIN_HELPER(x, y)

#define TYPE_PAD(size) char JOIN(_pad_, __COUNTER__)[(size)]
#define TYPE_VARIADIC_BEGIN(name) name { union {
#define TYPE_BEGIN(name, size) name { union { TYPE_PAD(size)
#define TYPE_END(...) }; } __VA_ARGS__
#define TYPE_FIELD(field, offset) struct { TYPE_PAD(offset); field; }

#ifdef __cplusplus
#define TYPE_STATIC_ASSERT(condition, message) static_assert(condition, message)
#else
#define TYPE_STATIC_ASSERT(condition, message) _Static_assert(condition, message)
#endif

#define TYPE_CHECK_SIZE(name, size) \
    TYPE_STATIC_ASSERT(sizeof(name) == (size), "Size of " #name " != " #size)

#define TYPE_CHECK_FIELD_OFFSET(name, member, offset) \
    TYPE_STATIC_ASSERT(offsetof(name, member) == (offset), "Offset of " #name "." #member " != " #offset)

#define TYPE_CHECK_FIELD_SIZE(name, member, size) \
    TYPE_STATIC_ASSERT(sizeof(((name *)0)->member) == (size), "Size of " #name "." #member " != " #size)

#define COUNT_OF(x) ((sizeof(x) / sizeof((x)[0])) / ((size_t)(!(sizeof(x) % sizeof((x)[0])))))

#define KCALL_REL32(k, src, dest) \
    do { *(uint32_t *)((k) + (src) + 1) = (uint32_t)((dest) - (src) - (k) - 5); } while (0)
