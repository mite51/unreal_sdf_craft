#pragma once
#include <set>
#include <utility>

// Keep the landscape's exact promotion margin even for evicted columns.
// Only the serial editing thread records invalidations, never mesh workers.
using SdfDirtyColumns = std::set<std::pair<int,int>>;
inline thread_local SdfDirtyColumns* SdfRecording = nullptr;
struct SdfRecordEdit
{
    SdfDirtyColumns* previous = SdfRecording;
    explicit SdfRecordEdit(SdfDirtyColumns& dirty)
    {
        dirty.clear();
        SdfRecording = &dirty;
    }
    ~SdfRecordEdit() { SdfRecording = previous; }
};
