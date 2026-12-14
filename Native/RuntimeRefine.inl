// Runtime variant of the host launcher from Reference/src/mesh/AdaptiveRefine.cu.
// Kernel order, refinement parameters and budget stay identical.
#include <vector>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

#include "AdaptiveWorker.h"
#include "Submission.h"
#include "RoundGraph.cuh"
#include <windows.h>

namespace {
// A normal 1 ms sleep can last an entire Windows timer tick (~15 ms).
// Keep a high-resolution timer local to this chunk, without changing the
// process timer period. If unavailable, retain stream pacing alone.
class RoundPause {
    HANDLE timer;
public:
    explicit RoundPause(bool enabled)
        : timer(enabled ? CreateWaitableTimerExW(nullptr, nullptr,
                CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_MODIFY_STATE | SYNCHRONIZE) : nullptr) {}
    RoundPause(const RoundPause&) = delete;
    RoundPause& operator=(const RoundPause&) = delete;
    ~RoundPause() { if (timer) CloseHandle(timer); }

    void wait(unsigned us) const {
        if (!us) return;
        LARGE_INTEGER due{};
        due.QuadPart = -10LL * us; // relative time in 100 ns units
        if (timer && SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE))
            WaitForSingleObject(timer, 2);
    }
};
}

struct StageSpan { cudaEvent_t first,last; float* total; };

extern "C" void launchStage2And3Refine(
    AdaptiveMeshGPU& mesh, const SDFSceneGPU& scene, const RefinementParams& params,
    KernelTimings& timings)
{
    if (mesh.numTris <= 0 || mesh.numEdges <= 0 || params.maxRounds <= 0) return;

    // Stage 1 is complete. Refinement never uses the half-edge sort buffers.
    // Each holds 3*maxTris words, more than maxVerts in ChunkSDFEngine.
    unsigned int* d_counter = mesh.d_halfEdgeValsIn;
    // Word zero is the split count. Keep the previous round's per-pass
    // flip counts beside it until the next required split-budget readback.
    const int passes = params.useOhtakeFlips ? std::max(0, params.flipsPerRound) : 0;
    const bool batch = passes < mesh.maxTris * 3;
    std::vector<unsigned> counts(batch ? passes + 1 : 1);
    bool pending = false;
    auto collect = [&]() {
        unsigned total = 0;
        if (pending) {
            for (int f = 1; f <= passes; ++f) total += counts[f];
            timings.totalFlips += int(total);
            pending = false;
        }
        return int(total);
    };
    // Keep small partitions fully batched. On larger meshes, break up
    // the first pair of flip passes so graphics can run between submissions.
    // The threshold comes from the packaged 1440p edit replay.
    constexpr int pacingEdges = 45000;
    const char* setting = std::getenv("SDF_EDIT_PACING");
    const bool pace = !setting || std::strcmp(setting, "0") != 0;
    const char* pairSetting = std::getenv("SDF_PAIR_PACING");
    const bool paceRounds = pace && SdfWorkerPacing &&
        (!pairSetting || std::strcmp(pairSetting, "0") != 0);
    RoundPause pause(paceRounds);
    std::vector<StageSpan> spans;
    // A failed graph launch or progress read can unwind before collection.
    struct ReleaseEvents {
        std::vector<StageSpan>& spans;
        ~ReleaseEvents() {
            for(auto& s:spans) {
                if(s.first) cudaEventDestroy(s.first);
                if(s.last) cudaEventDestroy(s.last);
            }
        }
    } release{spans};
    auto startSpan = [&](float& sum) {
        spans.push_back({nullptr,nullptr,&sum});
        auto& span=spans.back();
        cudaEventCreate(&span.first);
        cudaEventCreate(&span.last);
        cudaEventRecord(span.first);
    };

    const bool incremental = SdfCells.scores != nullptr;
    const bool verify = incremental && SdfCells.verify;
    unsigned* counters = SdfCells.counters;
    const bool trackFlips = incremental && passes > 1;
    const char* flipMode=std::getenv("SDF_WARP_FLIPS");
    // The compact kernel is faster in isolation. In the packaged replay
    // its frame-time benefit came with higher edit latency, so opt in.
    const bool warpFlips=trackFlips && flipMode && std::strcmp(flipMode,"1")==0;
    const char* control=std::getenv("SDF_GPU_ROUNDS");
    const bool device=incremental && passes<=2 && mesh.maxTris>=4 &&
        mesh.numTris<params.maxTrisBudget && (!control || std::strcmp(control,"0")!=0);
    // The runtime consumes only the total. Keep stage samples for audits
    // and host-controlled refinement, without recording 8 events per round
    // on the normal GPU path. RuntimeEngine adds the other stages later.
    const bool aggregate=device && !verify && queuedSubmission();
    if(aggregate) startSpan(timings.totalMs);
    auto begin=[&](float& sum) { if(!aggregate) startSpan(sum); };
    auto end=[&]() { if(!aggregate) cudaEventRecord(spans.back().last); };
    DeviceRounds* state=device ? reinterpret_cast<DeviceRounds*>(d_counter+4) : nullptr;
    DeviceRounds progress{mesh.numEdges,mesh.numTris,mesh.numVerts,0,0,0,0,DeviceRounds::Running};
    // The scan prefix up to the last live edge is independent of the tail.
    const int capacity=device ? progress.capacity(mesh,params.maxTrisBudget) : 0;
    int room=std::min(capacity,(mesh.numEdges+5)/6);
    if (std::getenv("SDF_TEST_ROUND_GROW")) room=0;
    bool resume=false;
    int edgeLimit=mesh.numEdges+3*room;
    if (device) {
        startRounds<<<1,1>>>(state,progress);
        cudaMemsetAsync(mesh.d_edgeConfirm,0,edgeLimit*sizeof(unsigned));
    }

    RoundGraph graph;
    const char* graphMode=std::getenv("SDF_ROUND_GRAPH");
    bool replay=aggregate && (!graphMode || std::strcmp(graphMode,"0")!=0);
    const bool singleRound=graphMode && std::strcmp(graphMode,"1")==0;
    auto enqueueRound=[&](int round,int& allowedSplits,int& flipsThisRound) {
        // --- 2a. Evaluate edges & triangle interiors ---
        begin(timings.evalEdgesMs);
        const int vertexLimit=mesh.numVerts+room;
        const int triLimit=mesh.numTris+2*room;
        const int launchEdges=device ? edgeLimit : mesh.numEdges;
        const int edgeGrid=(launchEdges+255)/256;
        int triGrid=((device ? triLimit : mesh.numTris)+255)/256;
        int vertGrid=((device ? vertexLimit : mesh.numVerts)+255)/256;
        // Extraction scratch is idle. The key buffer holds 3*maxTris
        // uint64s, enough for maxEdges float3s with the engine capacities.
        AdaptiveMeshGPU oracle=mesh;
        if (verify) {
            oracle.d_eError=reinterpret_cast<float*>(mesh.d_heIsHead);
            oracle.d_eSplitPos=reinterpret_cast<float3*>(mesh.d_halfEdgeKeysIn);
            oracle.d_eFlags=reinterpret_cast<uint8_t*>(mesh.d_heEdgeIds);
        }
        if (!resume) {
            if (verify) {
                snapshotFlags<<<edgeGrid,256>>>(mesh,oracle.d_eFlags,state);
                kEvalEdges<<<edgeGrid,256>>>(oracle,scene,params,mesh.numEdges,state);
            }
            if (!incremental)
                kEvalEdges<<<edgeGrid,256>>>(mesh,scene,params,mesh.numEdges,state);
            else if (round==0)
                kScoreEdges<true><<<edgeGrid,256>>>(mesh,scene,params,mesh.numEdges,SdfCells,state);
            else
                kScoreEdges<false><<<edgeGrid,256>>>(mesh,scene,params,mesh.numEdges,SdfCells,state);
            if (verify) checkScores<<<edgeGrid,256>>>(mesh,oracle.d_eError,counters,state);
            if (params.useCentroidCheck) {
                kEvalTriInteriors<<<triGrid, 256>>>(mesh, scene, params, mesh.numTris,state);
            }
        }
        resume=false;
        end();

        // --- 2b. Independent-set 2-to-4 splits ---
        begin(timings.splitMs);
        kTriVoteSplit<<<triGrid, 256>>>(mesh, params.errorThreshold, mesh.numTris,state);
        kConfirmSplits<<<edgeGrid, 256>>>(mesh, params.errorThreshold, mesh.numEdges,state);
        cub::DeviceScan::ExclusiveSum(mesh.d_cubTemp, mesh.cubTempBytes,
                                      mesh.d_edgeConfirm, mesh.d_edgeScan, device ? edgeLimit : mesh.numEdges);

        finishSplitCount<<<1,1>>>(mesh,params.maxTrisBudget,d_counter,state,edgeLimit);
        allowedSplits=room;
        if (!device) {
            cudaMemcpy(counts.data(), d_counter, (pending ? counts.size() : 1) * sizeof(unsigned), cudaMemcpyDeviceToHost);
            collect();
            DeviceRounds host{mesh.numEdges,mesh.numTris,mesh.numVerts};
            host.choose(mesh,params.maxTrisBudget,int(counts[0]));
            allowedSplits=host.allowed;
        }

        if (allowedSplits > 0) {
            // Centroid boosts, both votes and the budget are final. Finish
            // every selected projection before changing any incident face.
            if (incremental) {
                int grid=(allowedSplits+255)/256;
                gatherSplits<<<edgeGrid,256>>>(mesh,allowedSplits,state);
                kProjectSplits<<<device ? 512 : (allowedSplits+7)/8,32>>>(mesh,scene,allowedSplits,counters,state);
                if (verify) checkProjections<<<grid,256>>>(mesh,allowedSplits,oracle.d_eSplitPos,oracle.d_eFlags,counters,state);
            }
            kApplySplits<<<edgeGrid, 256>>>(
                mesh, scene, mesh.numEdges, mesh.numVerts, mesh.numTris, allowedSplits,state);
            if (device) advanceMesh<<<1,1>>>(state);
            else {
                mesh.numVerts += allowedSplits;
                mesh.numTris  += allowedSplits * 2;
                mesh.numEdges += allowedSplits * 3;
                timings.totalSplits += allowedSplits;
                triGrid=(mesh.numTris+255)/256;
                vertGrid=(mesh.numVerts+255)/256;
            }
        }
        end();
        if (!device) timings.roundsExecuted++;

        // --- 2c. Parallel Ohtake edge flips ---
        if (params.useOhtakeFlips && params.flipsPerRound > 0) {
            begin(timings.flipMs);
            if (batch) cudaMemsetAsync(d_counter + 1, 0, passes * sizeof(unsigned));
            for (int f = 0; f < passes; ++f) {
                const unsigned* previous = batch && f ? d_counter + f : nullptr;
                cudaMemsetAsync(mesh.d_edgeHashKeys, 0xFF, mesh.edgeHashCapacity * sizeof(uint64_t));
                const int edges=device ? edgeLimit : mesh.numEdges;
                const int grid=(edges+255)/256;
                kBuildEdgeHashTable<<<grid,256>>>(mesh,mesh.numEdges,previous,state);
                const bool compact=trackFlips && f>0;
                if (compact) {
                    cudaMemsetAsync(mesh.d_halfEdgeValsOut,0,sizeof(unsigned));
                    gatherFlips<<<grid,256>>>(mesh,previous,counters,state);
                }
                if (compact && warpFlips) {
                    // The resident count can change without a host readback.
                    // One full warp per block, with a stride for larger lists.
                    kWarpFlips<<<2048,32>>>(mesh,scene,params,mesh.numEdges,previous,state);
                } else {
                    int width=compact ? 32 : 256;
                    kEvalFlips<<<(edges+width-1)/width,width>>>(mesh,scene,params,mesh.numEdges,previous,trackFlips,compact,state);
                }
                if (verify && compact) {
                    AdaptiveMeshGPU reference=mesh;
                    reference.d_flipGain=reinterpret_cast<float*>(mesh.d_heIsHead);
                    kEvalFlips<<<grid,256>>>(reference,scene,params,mesh.numEdges,previous,false,false,state);
                    checkGains<<<grid,256>>>(mesh,previous,reference.d_flipGain,counters,state);
                }
                kTriVoteFlip<<<triGrid, 256>>>(mesh, mesh.numTris, previous,state);
                cudaMemsetAsync(mesh.d_vertVote, 0xFF, (device ? vertexLimit : mesh.numVerts) * sizeof(int));
                kVertVoteFlip<<<grid, 256>>>(mesh, mesh.numEdges, previous,state);
                if (!batch) cudaMemset(d_counter, 0, sizeof(unsigned));
                kApplyFlips<<<grid, 256>>>(mesh, mesh.numEdges,
                    batch ? d_counter + 1 + f : d_counter, previous, trackFlips,state);
                if (pace && batch && f == 0 && passes > 1 &&
                    (device ? progress.edges : mesh.numEdges) >= pacingEdges) {
                    // A warp can finish the short recheck in one field query.
                    // During a paced edit with fresh GPU headroom, let the
                    // first pass flow into that recheck every other round.
                    // Keep the original break for serial and busy workers.
                    const bool joined=warpFlips && device && paceRounds && !(round&1) &&
                        SdfWorkerPacing->framePaced(GpuPacing::nowMs());
                    if (!joined) cudaStreamSynchronize(nullptr);
                }
                if (batch) continue;
                unsigned int nf = 0;
                cudaMemcpy(&nf, d_counter, sizeof(unsigned int), cudaMemcpyDeviceToHost);
                flipsThisRound += (int)nf;
                if (nf == 0) break;
            }
            end();
            pending = batch && !device;
            if (!batch) timings.totalFlips += flipsThisRound;
        }

        // --- 2d. Ohtake Dual-Primal centroid-plane QEF vertex snapping & relaxation ---
        if (params.useOhtakeQEF) {
            begin(timings.ohtakeSnapMs);
            kZeroVertexAccumulators<<<vertGrid, 256>>>(mesh, mesh.numVerts,state);
            kAccumulateOhtakeDualPlanes<<<triGrid, 256>>>(mesh, scene, mesh.numTris,state);
            kSolveOhtakeVertices<<<vertGrid, 256>>>(mesh, scene, params, mesh.numVerts,state);
            end();
        }

        if (device) finishRound<<<1,1>>>(state,d_counter+1,passes,params.maxTrisBudget);
    };

    for (int round = 0; round < params.maxRounds; ++round) {
        if (mesh.numTris >= params.maxTrisBudget) break;
        int allowedSplits=0, flipsThisRound=0;
        auto emit=[&]() { enqueueRound(round,allowedSplits,flipsThisRound); };
        // The seed and a resumed split have different kernels. Keep large
        // rounds explicit so graphics can run between their flip passes.
        if(replay && round>0 && !resume && (!pace || progress.edges<pacingEdges))
            graph.submit(emit);
        else
            emit();
        if (device) {
            // Reuse an existing pacing wait when Unreal has not reserved
            // headroom. Converged rounds guard all subsequent geometry writes.
            bool last=round+1==params.maxRounds;
            const bool yield=paceRounds && !SdfWorkerPacing->framePaced(GpuPacing::nowMs());
            // Limit the queue to two small rounds per worker while gaming.
            // A single-round checkpoint remains available for comparisons.
            const bool checkpoint=pace && progress.edges<pacingEdges &&
                ((replay && singleRound) || (round&1));
            if (last || yield || checkpoint) {
                auto result=cudaMemcpy(&progress,state,sizeof(progress),cudaMemcpyDeviceToHost);
                if (result!=cudaSuccess) throw std::runtime_error(cudaGetErrorString(result));
                if (progress.status==DeviceRounds::Grow) {
                    if (room==capacity) throw std::runtime_error("Invalid refinement capacity");
                    const int oldLimit=edgeLimit;
                    replay=false; // A captured scan uses the previous grid.
                    room=capacity;
                    edgeLimit=mesh.numEdges+3*room;
                    cudaMemsetAsync(mesh.d_edgeConfirm+oldLimit,0,(edgeLimit-oldLimit)*sizeof(unsigned));
                    progress.status=DeviceRounds::Running;
                    startRounds<<<1,1>>>(state,progress);
                    // Preserve the first evaluation, including centroid boosts
                    // and the optional projection oracle. Re-vote and rescan.
                    round=progress.rounds-1;
                    resume=true;
                    continue;
                }
                if (last || !progress.active()) break;
                if (yield) pause.wait(SdfWorkerPacing->request(GpuPacing::nowMs()));
            }
            continue;
        }

        // Only a round without splits needs the flip total to decide
        // convergence. Flush the final round before reusing scratch.
        const bool needCounts = !allowedSplits || round + 1 == params.maxRounds ||
                                mesh.numTris >= params.maxTrisBudget;
        // Keep the next edge evaluation from queuing behind vertex solving
        // on both streams. Wait only on this worker's stream. Rounds needing
        // a counter readback already have a synchronization point.
        // When Unreal has reserved GPU time for this batch, avoid waiting
        // twice. Keep the large flip-pass break and all count readbacks.
        if (paceRounds && !needCounts && !SdfWorkerPacing->framePaced(GpuPacing::nowMs())) {
            cudaStreamSynchronize(nullptr);
            // Give graphics time to submit between bursts of paired CUDA work.
            pause.wait(SdfWorkerPacing->request(GpuPacing::nowMs()));
        }
        if (pending && needCounts) {
            cudaMemcpy(counts.data(), d_counter, counts.size() * sizeof(unsigned), cudaMemcpyDeviceToHost);
            flipsThisRound = collect();
        }
        if (allowedSplits == 0 && flipsThisRound == 0) {
            break; // Converged!
        }
    }

    if (device) {
        mesh.numEdges=progress.edges;
        mesh.numVerts=progress.verts;
        mesh.numTris=progress.tris;
        timings.totalSplits+=progress.splits;
        timings.totalFlips+=progress.flips;
        timings.roundsExecuted+=progress.rounds;
    }

    // --- Stage 3 (Optional): Flat-region edge collapse ---
    if (params.useFlatCollapse && mesh.numEdges > 0) {
        begin(timings.collapseMs);
        int* d_redirect = reinterpret_cast<int*>(mesh.d_halfEdgeValsOut);
        cudaMemset(d_redirect, 0xFF, mesh.numVerts * sizeof(int));
        cudaMemset(mesh.d_vertVote, 0xFF, mesh.numVerts * sizeof(int));
        cudaMemset(d_counter, 0, sizeof(unsigned int));

        kMarkFlatCollapseCandidates<<<(mesh.numEdges + 255) / 256, 256>>>(mesh, scene, params, mesh.numEdges);
        kVoteCollapseVerts<<<(mesh.numEdges + 255) / 256, 256>>>(mesh, mesh.numEdges);
        kPropagateCollapseConflict<<<(mesh.numTris + 255) / 256, 256>>>(mesh, mesh.numTris);
        kFinalizeCollapseMap<<<(mesh.numEdges + 255) / 256, 256>>>(mesh, mesh.numEdges, d_redirect, d_counter);
        kApplyVertRedirect<<<(mesh.numTris + 255) / 256, 256>>>(mesh, d_redirect, mesh.numTris);

        unsigned int nc = 0;
        cudaMemcpy(&nc, d_counter, sizeof(unsigned int), cudaMemcpyDeviceToHost);
        timings.totalCollapses = (int)nc;
        end();
    }

    // Wait once for all stage timing samples, preserving the actual control
    // dependencies (split budget, flip convergence and collapse count).
    if(aggregate) cudaEventRecord(spans.back().last);
    if (!spans.empty()) cudaEventSynchronize(spans.back().last);
    for (auto& span : spans) {
        float ms = 0;
        cudaEventElapsedTime(&ms, span.first, span.last);
        *span.total += ms;
    }
}
