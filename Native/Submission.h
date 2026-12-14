#pragma once
#include <cstdlib>
#include <cstring>

inline bool queuedSubmission()
{
    const char* value=std::getenv("SDF_QUEUE_SUBMISSION");
    return !value || std::strcmp(value,"0")!=0;
}
