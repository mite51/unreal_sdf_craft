#pragma once

#include "GpuPacing.h"

class ChunkSDFEngine;

// Set only while processing one side of a paired batch. Standalone
// refinement and the serial fallback have no worker override.
inline thread_local ChunkSDFEngine* SdfWorkerEngine = nullptr;
inline thread_local GpuPacing* SdfWorkerPacing = nullptr;
