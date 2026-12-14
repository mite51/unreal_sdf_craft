// Runtime host variant of CoarseDualMesh.cu. Use the idle refinement
// scratch until stage 2 starts. Both scans finish before the first read.
__global__ void countCells(CoarseGridGPU g,int last,unsigned* totals)
{
    totals[0]=g.d_cellVertexOffsets[last]+g.d_cellCounts[last];
    totals[1]=g.d_quadOffsets[last]+g.d_quadCounts[last];
}
__global__ void countEdges(AdaptiveMeshGPU mesh,int last)
{
    mesh.d_edgeConfirm[0]=mesh.d_heIsHead[last]+mesh.d_heEdgeIds[last];
}

extern "C" void launchStage1ScoutAndExtract(
    CoarseGridGPU& g, AdaptiveMeshGPU& mesh, const SDFSceneGPU& scene,
    const RefinementParams& params,
    int& outActiveBlocks, int& outVerts, int& outTris, int& outEdges,
    float& outScoutMs, float& outExtractMs, float& outBuildEdgesMs)
{
    cudaEvent_t ev0, ev1, ev2, ev3;
    cudaEventCreate(&ev0); cudaEventCreate(&ev1); cudaEventCreate(&ev2); cudaEventCreate(&ev3);

    cudaMemset(g.d_activeBlockCount, 0, sizeof(int));
    cudaMemset(g.d_blockToActiveId, 0xFF, g.maxBlocks * sizeof(int));

    int totalBlocks = g.blocksDim.x * g.blocksDim.y * g.blocksDim.z;
    cudaEventRecord(ev0);
    kScoutActiveBlocks<<<(totalBlocks + 255) / 256, 256>>>(g, scene);
    cudaEventRecord(ev1);


    int activeBlocks = 0;
    cudaMemcpy(&activeBlocks, g.d_activeBlockCount, sizeof(int), cudaMemcpyDeviceToHost);
    cudaEventElapsedTime(&outScoutMs, ev0, ev1);
    if (activeBlocks > g.maxActiveBlocks) activeBlocks = g.maxActiveBlocks;
    outActiveBlocks = activeBlocks;

    if (activeBlocks <= 0) {
        outVerts = outTris = outEdges = 0;
        outExtractMs = outBuildEdgesMs = 0.0f;
        cudaEventDestroy(ev0); cudaEventDestroy(ev1); cudaEventDestroy(ev2); cudaEventDestroy(ev3);
        return;
    }

    int totalCells = activeBlocks * SDF_BLOCK_SIZE_CUBED;

    int cellGrid = (totalCells + 255) / 256;
    cudaEventRecord(ev1);
    kBuildBlockToActiveMap<<<(activeBlocks + 255) / 256, 256>>>(g, activeBlocks);
    kMarkSurfaceCells<<<cellGrid, 256>>>(g, scene, activeBlocks, params.useManifoldCells);
    cub::DeviceScan::ExclusiveSum(mesh.d_cubTemp, mesh.cubTempBytes, g.d_cellCounts, g.d_cellVertexOffsets, totalCells);

    kSolveCoarseVertices<<<cellGrid, 256>>>(g, mesh, scene, activeBlocks, (int)params.baseMode, SdfCells);
    kCountCoarseQuads<<<cellGrid, 256>>>(g, activeBlocks);
    cub::DeviceScan::ExclusiveSum(mesh.d_cubTemp, mesh.cubTempBytes, g.d_quadCounts, g.d_quadOffsets, totalCells);
    // The emitter skips cells with zero quads and checks mesh capacity.
    kEmitCoarseTriangles<<<cellGrid, 256>>>(g, mesh, scene, activeBlocks, params.useFlexiDiag);
    countCells<<<1,1>>>(g,totalCells-1,mesh.d_edgeConfirm);
    cudaEventRecord(ev2);
    unsigned totals[2]{};
    cudaMemcpy(totals,mesh.d_edgeConfirm,sizeof(totals),cudaMemcpyDeviceToHost);
    int numVerts = (int)totals[0];
    if (numVerts > mesh.maxVerts) numVerts = mesh.maxVerts;
    int numTris = (int)totals[1] * 2;
    if (numTris > mesh.maxTris) numTris = mesh.maxTris;
    cudaEventElapsedTime(&outExtractMs, ev1, ev2);

    int numEdges = 0;
    cudaEventRecord(ev2);
    if (numTris > 0) {
        int numHE = numTris * 3;
        kEmitHalfEdges<<<(numTris + 255) / 256, 256>>>(mesh, numTris);
        cub::DeviceRadixSort::SortPairs(
            mesh.d_cubTemp, mesh.cubTempBytes,
            mesh.d_halfEdgeKeysIn, mesh.d_halfEdgeKeysOut,
            mesh.d_halfEdgeValsIn, mesh.d_halfEdgeValsOut,
            numHE
        );
        kMarkUniqueHalfEdges<<<(numHE + 255) / 256, 256>>>(mesh.d_halfEdgeKeysOut, mesh.d_heIsHead, numHE);
        cub::DeviceScan::ExclusiveSum(mesh.d_cubTemp, mesh.cubTempBytes, mesh.d_heIsHead, mesh.d_heEdgeIds, numHE);

        kBuildUniqueEdges<<<(numHE + 255) / 256, 256>>>(mesh, numHE);
        countEdges<<<1,1>>>(mesh,numHE-1);
        cudaEventRecord(ev3);
        cudaMemcpy(&numEdges,mesh.d_edgeConfirm,sizeof(numEdges),cudaMemcpyDeviceToHost);
        if (numEdges > mesh.maxEdges) numEdges = mesh.maxEdges;
        cudaEventElapsedTime(&outBuildEdgesMs, ev2, ev3);
    } else {
        outBuildEdgesMs = 0;
    }
    outVerts = numVerts;
    outTris  = numTris;
    outEdges = numEdges;

    cudaEventDestroy(ev0); cudaEventDestroy(ev1); cudaEventDestroy(ev2); cudaEventDestroy(ev3);
}
