// Runtime host variant of VulkanExport.cu. The exporter already skips
// invisible triangles and bounds-checks every output. Read the count last.
__global__ void countExport(unsigned* counts,const unsigned* offsets,int last)
{
    counts[0]=counts[last]+offsets[last];
}

extern "C" void launchStage4VulkanExport(
    AdaptiveMeshGPU& mesh, const SDFSceneGPU& scene, const VulkanExportBuffersGPU& outBufs,
    const RefinementParams& params, unsigned int& outRenderVertCount, float& outExportMs)
{
    outRenderVertCount = 0;
    if (mesh.numTris <= 0) { outExportMs = 0.0f; return; }

    cudaEvent_t ev0, ev1;
    cudaEventCreate(&ev0); cudaEventCreate(&ev1);
    cudaEventRecord(ev0);

    int threads = 256;
    int blocks = (mesh.numTris + threads - 1) / threads;
    unsigned int* d_counts  = mesh.d_edgeConfirm;
    unsigned int* d_offsets = mesh.d_edgeScan;

    kCountVisibleChunkTris<<<blocks, threads>>>(mesh, outBufs.chunkOriginX, outBufs.chunkOriginZ, d_counts, mesh.numTris);
    cub::DeviceScan::ExclusiveSum(mesh.d_cubTemp, mesh.cubTempBytes, d_counts, d_offsets, mesh.numTris);

    kExportVulkanChunkTris<<<blocks, threads>>>(mesh, scene, outBufs, d_offsets, params, mesh.numTris);
    countExport<<<1,1>>>(d_counts,d_offsets,mesh.numTris-1);
    cudaEventRecord(ev1);
    unsigned visibleTris = 0;
    cudaMemcpy(&visibleTris,d_counts,sizeof(unsigned),cudaMemcpyDeviceToHost);
    if (visibleTris > outBufs.maxOutVerts / 3) visibleTris = outBufs.maxOutVerts / 3;
    outRenderVertCount = visibleTris * 3;
    cudaEventElapsedTime(&outExportMs, ev0, ev1);
    cudaEventDestroy(ev0); cudaEventDestroy(ev1);
}
