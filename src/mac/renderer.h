#pragma once
#import <MetalKit/MetalKit.h>

#include <atomic>
#include <memory>
#include <unordered_map>

#include "../core/game.h"
#include "../core/world.h"
#include "canvas.h"

struct RenderStats {
    int chunksDrawn = 0;
    int chunksTotal = 0;
    uint64_t quadsDrawn = 0;
};

struct View {
    double alpha = 1;  // доля тика для сглаживания движения
    float width = 0, height = 0;
    float scale = 1;   // пикселей в точке экрана
    float distance = 0;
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
    void draw(id<MTLCommandBuffer> cmd, MTLRenderPassDescriptor* pass, const Game& game,
              const View& view, const Canvas& canvas, const std::vector<BoxItem>& boxes);
    void reset() { meshes_.clear(); }  // перед показом другого мира
    const Font& font() const { return font_; }

    const RenderStats& stats() const { return stats_; }

private:
    void drawTarget(id<MTLRenderCommandEncoder> enc, const Game& game, const View& view, const double eye[3]);
    void drawCanvas(id<MTLRenderCommandEncoder> enc, const Canvas& canvas);
    void buildFont();

    struct ChunkMesh {
        id<MTLBuffer> quads;
        uint32_t count;
    };

    id<MTLDevice> device_;
    id<MTLRenderPipelineState> skyPipeline_, blockPipeline_, targetPipeline_, hudPipeline_, textPipeline_, boxPipeline_;
    id<MTLTexture> atlas_;
    Font font_;
    id<MTLDepthStencilState> depthOn_, depthSky_, depthTest_, depthNone_;
    id<MTLBuffer> indices_;  // общий для всех чанков
    std::unordered_map<ChunkPos, ChunkMesh, ChunkPosHash> meshes_;
    RenderStats stats_;
};
