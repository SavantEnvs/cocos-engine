// Stand-in for native/cocos/base/Log.h when compiling the WAV reader (tinysndfile.cpp) for the
// fuzz harness: the real logger pulls in the engine's container/allocator layer (boost from
// cocos-engine-external). tinysndfile only uses the logging macros; route them to stderr.
#pragma once
#include <cstdio>
#define CC_LOG_DEBUG(formats, ...)   ((void)0)
#define CC_LOG_INFO(formats, ...)    ((void)0)
#define CC_LOG_WARNING(formats, ...) fprintf(stderr, formats, ##__VA_ARGS__)
#define CC_LOG_ERROR(formats, ...)   fprintf(stderr, formats, ##__VA_ARGS__)
#define CC_LOG_FATAL(formats, ...)   fprintf(stderr, formats, ##__VA_ARGS__)
