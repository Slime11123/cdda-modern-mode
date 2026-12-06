/*
 * CDDA's versioned SDL3 D3D12 native-compute bridge. Injected into SDL's D3D12
 * translation unit in a separately built SDL distribution. This is not a
 * public (upstream) SDL API. Only use between completed SDL GPU passes.
 */
#if defined(_WIN32) && !defined(SDL_PLATFORM_XBOXSERIES) && !defined(SDL_PLATFORM_XBOXONE)
#define CDDA_GPU_D3D12_FSR_BRIDGE_PROPERTY "cdda.gpu.d3d12.fsr-record.v1"
#define CDDA_GPU_D3D12_FG_BRIDGE_PROPERTY "cdda.gpu.d3d12.fsr-generate.v1"

typedef bool (SDLCALL *CDDA_FsrRecord)(void *userdata, void *nativeDevice, void *nativeCommandList,
                                      void *const *nativeTextures);

static bool D3D12_CDDA_NativeRecord(
    SDL_GPUDevice *device,
    SDL_GPUCommandBuffer *commandBuffer,
    SDL_GPUTexture *const *textures,
    const Uint32 *dimensions,
    CDDA_FsrRecord record,
    void *userdata,
    bool frameGeneration)
{
    D3D12CommandBuffer *cmd = (D3D12CommandBuffer *)commandBuffer;
    D3D12Texture *images[5] = {0};
    void *native[5] = {0};
    D3D12_RESOURCE_STATES states[5];
    bool ok;
    // The generic SDL GPU layer only resets in-progress/submitted bookkeeping
    // on command-buffer acquisition in debug builds. A recycled release-mode
    // command buffer can therefore still carry 'submitted=true' from last frame.
    if (!cmd || !textures || !dimensions || !record || cmd->common.device != device ||
        (cmd->renderer->debug_mode &&
         (cmd->common.submitted || cmd->common.render_pass.in_progress ||
          cmd->common.compute_pass.in_progress || cmd->common.copy_pass.in_progress))) {
        SDL_LogWarn(SDL_LOG_CATEGORY_GPU, "CDDA FSR bridge: busy or mismatched command buffer");
        return SDL_SetError("CDDA native FSR recording requires an idle SDL GPU command buffer");
    }
    for (Uint32 i = 0; i < SDL_arraysize(images); ++i) {
        if (!textures[i] && i == 3) {
            continue; // Optional reactive mask.
        }
        if (!textures[i]) {
            return SDL_SetError("CDDA native FSR required texture is missing");
        }
        D3D12TextureContainer *input = (D3D12TextureContainer *)textures[i];
        const SDL_GPUTextureCreateInfo *info = &input->header.info;
        const SDL_GPUTextureFormat expected[5] = {
            SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREFORMAT_D32_FLOAT,
            SDL_GPU_TEXTUREFORMAT_R16G16_FLOAT, SDL_GPU_TEXTUREFORMAT_R8_UNORM,
            SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM
        };
        const Uint32 extentIndex = (i == 4 || (frameGeneration && i == 0)) ? 2 : 0;
        if (info->type != SDL_GPU_TEXTURETYPE_2D || info->num_levels != 1 ||
            info->layer_count_or_depth != 1 || info->sample_count != SDL_GPU_SAMPLECOUNT_1 ||
            info->width != dimensions[extentIndex] || info->height != dimensions[extentIndex + 1] ||
            info->format != expected[i] || !(info->usage & SDL_GPU_TEXTUREUSAGE_SAMPLER) ||
            (i == 4 && !(info->usage & SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE))) {
            SDL_LogWarn(SDL_LOG_CATEGORY_GPU,
                        "CDDA FSR bridge texture %u: %ux%u fmt=%d usage=%u type=%d mips=%u layers=%u samples=%d, expected %ux%u fmt=%d",
                        i, info->width, info->height, info->format, info->usage, info->type,
                        info->num_levels, info->layer_count_or_depth, info->sample_count,
                        dimensions[extentIndex], dimensions[extentIndex + 1], expected[i]);
            return SDL_SetError("CDDA native FSR texture usage or format does not match bridge contract");
        }
        images[i] = input->activeTexture;
        native[i] = images[i]->resource;
        states[i] = i == 4 ? D3D12_RESOURCE_STATE_UNORDERED_ACCESS :
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        for (Uint32 j = 0; j < i; ++j) {
            if (images[j] == images[i]) {
                return SDL_SetError("CDDA native FSR inputs and output must not alias");
            }
        }
    }
    for (Uint32 i = 0; i < SDL_arraysize(images); ++i) {
        if (images[i]) {
            D3D12_INTERNAL_TextureTransitionFromDefaultUsage(cmd, states[i], images[i]);
            D3D12_INTERNAL_TrackTexture(cmd, images[i]);
        }
    }
    ok = record(userdata, cmd->renderer->device, cmd->graphicsCommandList, native);
    for (Uint32 i = 0; i < SDL_arraysize(images); ++i) {
        if (images[i]) {
            D3D12_INTERNAL_TextureTransitionToDefaultUsage(cmd, states[i], images[i]);
        }
    }
    // FidelityFX may select its own heaps while recording. SDL sets root
    // signatures and pipeline state on binds; restore its active heaps here.
    D3D12DescriptorHeap *view = cmd->gpuDescriptorHeaps[D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV];
    D3D12DescriptorHeap *sampler = cmd->gpuDescriptorHeaps[D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER];
    if (view && sampler) {
        ID3D12DescriptorHeap *heaps[2] = {view->handle, sampler->handle};
        ID3D12GraphicsCommandList_SetDescriptorHeaps(cmd->graphicsCommandList, 2, heaps);
    } else {
        // An SDL list with only clears/copies has not yet allocated its heaps.
        ID3D12GraphicsCommandList_SetDescriptorHeaps(cmd->graphicsCommandList, 0, NULL);
    }
    return ok;
}

static bool SDLCALL D3D12_CDDA_FsrRecord(
    SDL_GPUDevice *device, SDL_GPUCommandBuffer *commandBuffer,
    SDL_GPUTexture *const *textures, const Uint32 *dimensions,
    CDDA_FsrRecord record, void *userdata)
{
    return D3D12_CDDA_NativeRecord(device, commandBuffer, textures, dimensions, record, userdata, false);
}

static bool SDLCALL D3D12_CDDA_FgRecord(
    SDL_GPUDevice *device, SDL_GPUCommandBuffer *commandBuffer,
    SDL_GPUTexture *const *textures, const Uint32 *dimensions,
    CDDA_FsrRecord record, void *userdata)
{
    return D3D12_CDDA_NativeRecord(device, commandBuffer, textures, dimensions, record, userdata, true);
}
#endif
