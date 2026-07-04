#ifndef AURORA_STD_H
#define AURORA_STD_H

#include <stddef.h>
#include <stdint.h>

typedef uint64_t u64;
typedef uint32_t u32;
typedef uint16_t u16;
typedef uint8_t  u8;

typedef int64_t i64;
typedef int32_t i32;
typedef int16_t i16;
typedef int8_t  i8;

typedef unsigned char uchar;
typedef size_t        usize;

typedef float  f32;
typedef double f64;

/* 0 for success. Positive for warnings. Negative for fatal errors (the function couldn't continue). */
typedef int aurora_err;
#define AURORA_OK (0)

#ifndef AURORA_DEBUG_CHECKS_ENABLED
#  define AURORA_DEBUG_CHECKS_ENABLED (true)
#  pragma info "Debug checks are enabled"
#endif

#define AURORA_ARRLEN(arr) ((sizeof(arr) / sizeof((arr)[0])))

#endif // AURORA_STD_H