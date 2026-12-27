#pragma once
#import <MetalKit/MetalKit.h>

#include <atomic>
#include <memory>
#include <unordered_map>

#include "../core/player.h"
#include "../core/world.h"

struct RenderStats {
    int chunksDrawn = 0;
    int chunksTotal = 0;
    uint64_t quadsDrawn = 0;
};

class Renderer {
public:
    static constexpr MTLPixelFormat kColor = MTLPixelFormatBGRA8Unorm;
    static constexpr MTLPixelFormat kDepth = MTLPixelFormatDepth32Float;
    static constexpr int kSamples = 4;

    // При ошибке пишет причину в error, и ok() возвращает false.
    Renderer(id<MTLDevice> device, NSString* shaderPath, NSString** error);
    bool ok() const { return blockPipeline_ != nil; }

    // Забирает у мира готовые меши и выгруженные чанки.
    void sync(World& world);
    void draw(id<MTLCommandBuffer> cmd, MTLRenderPassDescriptor* pass, const Player& player,
              float aspect, float viewDistance);

    const RenderStats& stats() const { return stats_; }

private:
    struct ChunkMesh {
        id<MTLBuffer> quads;
        uint32_t count;
    };

    id<MTLDevice> device_;
    id<MTLRenderPipelineState> skyPipeline_, blockPipeline_;
    id<MTLDepthStencilState> depthOn_, depthSky_;
    id<MTLBuffer> indices_;  // общий для всех чанков
    std::unordered_map<ChunkPos, ChunkMesh, ChunkPosHash> meshes_;
    RenderStats stats_;
};
