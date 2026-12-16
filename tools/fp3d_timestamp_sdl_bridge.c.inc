/* Optional CDDA profiling API for SDL 3.4.18. One heap per live world,
 * reused only after its submission fence is signaled. No queue waits. */
#if defined(_WIN32) && !defined(SDL_PLATFORM_XBOXSERIES) && !defined(SDL_PLATFORM_XBOXONE)
#define CDDA_GPU_D3D12_TIMESTAMP_PROPERTY "cdda.gpu.d3d12.timestamps.v1"

typedef struct CDDA_TimestampStorage
{
    SDL_GPUDevice *device;
    ID3D12QueryHeap *heap;
    D3D12Buffer *download;
    Uint32 capacity;
} CDDA_TimestampStorage;

static bool SDLCALL D3D12_CDDA_Timestamps(
    SDL_GPUDevice *device, SDL_GPUCommandBuffer *command, void **storage,
    Uint32 operation, Uint32 count, Uint64 *output)
{
    D3D12CommandBuffer *cmd = (D3D12CommandBuffer *)command;
    CDDA_TimestampStorage *slot = storage ? (CDDA_TimestampStorage *)*storage : NULL;
    if (!device || !storage || (slot && slot->device != device)) {
        return false;
    }
    if (operation <= 2 && (!cmd || cmd->common.device != device ||
        (cmd->renderer->debug_mode &&
         (cmd->common.submitted || cmd->common.render_pass.in_progress ||
          cmd->common.compute_pass.in_progress || cmd->common.copy_pass.in_progress)))) {
        return false;
    }
    if (operation == 0) { // Allocate and return the recording queue's frequency.
        static const IID queryHeapId = { 0x0d9658ae, 0xed45, 0x469e, { 0xa6, 0x1d, 0x97, 0x0e, 0xc5, 0x83, 0xca, 0xb4 } };
        D3D12_QUERY_HEAP_DESC desc = { D3D12_QUERY_HEAP_TYPE_TIMESTAMP, count, 0 };
        if (slot || !output || count < 2 || count > 4096 ||
            FAILED(ID3D12CommandQueue_GetTimestampFrequency(cmd->renderer->commandQueue, output)) || !*output) {
            return false;
        }
        slot = (CDDA_TimestampStorage *)SDL_calloc(1, sizeof(*slot));
        if (!slot) {
            return false;
        }
        if (FAILED(ID3D12Device_CreateQueryHeap(cmd->renderer->device, &desc,
                                                D3D_GUID(queryHeapId), (void **)&slot->heap))) {
            SDL_free(slot);
            return false;
        }
        slot->download = D3D12_INTERNAL_CreateBuffer(cmd->renderer, 0, count * sizeof(Uint64),
                                                     D3D12_BUFFER_TYPE_DOWNLOAD, "CDDA timestamps");
        if (!slot->download) {
            ID3D12QueryHeap_Release(slot->heap);
            SDL_free(slot);
            return false;
        }
        slot->device = device;
        slot->capacity = count;
        *storage = slot;
        return true;
    }
    if (!slot || count > slot->capacity) {
        return false;
    }
    if (operation == 1 && count < slot->capacity) {
        ID3D12GraphicsCommandList_EndQuery(cmd->graphicsCommandList, slot->heap,
                                          D3D12_QUERY_TYPE_TIMESTAMP, count);
        return true;
    }
    if (operation == 2 && count) {
        ID3D12GraphicsCommandList_ResolveQueryData(cmd->graphicsCommandList, slot->heap,
            D3D12_QUERY_TYPE_TIMESTAMP, 0, count, slot->download->handle, 0);
        return true;
    }
    if (operation == 3 && output && count) {
        const D3D12_RANGE read = { 0, count * sizeof(Uint64) };
        const D3D12_RANGE written = { 0, 0 };
        void *mapped = NULL;
        if (FAILED(ID3D12Resource_Map(slot->download->handle, 0, &read, &mapped))) {
            return false;
        }
        SDL_memcpy(output, mapped, read.End);
        ID3D12Resource_Unmap(slot->download->handle, 0, &written);
        return true;
    }
    if (operation == 4) {
        D3D12_INTERNAL_DestroyBuffer(slot->download);
        ID3D12QueryHeap_Release(slot->heap);
        SDL_free(slot);
        *storage = NULL;
        return true;
    }
    return false;
}
#endif
