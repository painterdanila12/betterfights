#import "renderer.h"

#include <simd/simd.h>

#include <cmath>

namespace {
// Совпадают со структурами в shaders/world.metal.
struct Frame {
    simd_float4x4 viewProj;
    simd_float4 right, up, forward, sun;
};
static_assert(sizeof(Frame) == 128);
struct ChunkInfo {
    simd_float4 offset, pattern;
};
static_assert(sizeof(ChunkInfo) == 32);

constexpr float kNear = 0.05f;
constexpr float kFov = 75.f * float(M_PI) / 180.f;  // по вертикали
constexpr uint32_t kMaxQuads = kChunkVolume * 3;    // худший случай: шахматный чанк
}  // namespace

Renderer::Renderer(id<MTLDevice> device, NSString* shaderPath, NSString** error) : device_(device) {
    NSError* err = nil;
    NSString* source = [NSString stringWithContentsOfFile:shaderPath
                                                 encoding:NSUTF8StringEncoding
                                                    error:&err];
    id<MTLLibrary> lib = source ? [device newLibraryWithSource:source options:nil error:&err] : nil;
    if (!lib) {
        *error = err.localizedDescription;
        return;
    }

    auto pipeline = [&](NSString* vs, NSString* fs) -> id<MTLRenderPipelineState> {
        MTLRenderPipelineDescriptor* d = [MTLRenderPipelineDescriptor new];
        d.vertexFunction = [lib newFunctionWithName:vs];
        d.fragmentFunction = [lib newFunctionWithName:fs];
        d.colorAttachments[0].pixelFormat = kColor;
        d.depthAttachmentPixelFormat = kDepth;
        d.rasterSampleCount = kSamples;
        return [device newRenderPipelineStateWithDescriptor:d error:&err];
    };
    skyPipeline_ = pipeline(@"skyVertex", @"skyFragment");
    id<MTLRenderPipelineState> block =
        skyPipeline_ ? pipeline(@"blockVertex", @"blockFragment") : nil;
    if (!block) {
        *error = err.localizedDescription;
        return;
    }

    MTLDepthStencilDescriptor* depth = [MTLDepthStencilDescriptor new];
    depth.depthCompareFunction = MTLCompareFunctionEqual;  // для неба: только пустые пиксели
    depthSky_ = [device newDepthStencilStateWithDescriptor:depth];
    depth.depthCompareFunction = MTLCompareFunctionGreater;  // обратная глубина: точнее вдали
    depth.depthWriteEnabled = YES;
    depthOn_ = [device newDepthStencilStateWithDescriptor:depth];

    indices_ = [device newBufferWithLength:kMaxQuads * 6 * sizeof(uint32_t)
                                   options:MTLResourceStorageModeShared];
    auto* out = static_cast<uint32_t*>(indices_.contents);
    for (uint32_t q = 0; q < kMaxQuads; ++q)
        for (uint32_t i : {0u, 1u, 2u, 0u, 2u, 3u}) *out++ = q * 4 + i;

    blockPipeline_ = block;
}

void Renderer::sync(World& world) {
    for (const ChunkPos& p : world.takeUnloaded()) meshes_.erase(p);
    for (auto& m : world.takeMeshes()) {
        if (m.quads.empty()) {
            meshes_.erase(m.pos);
            continue;
        }
        // Память общая с видеокартой, отдельной загрузки не нужно. Старый буфер
        // доживёт до конца кадра: его держит командный буфер.
        id<MTLBuffer> buffer = [device_ newBufferWithBytes:m.quads.data()
                                                    length:m.quads.size() * sizeof(Quad)
                                                   options:MTLResourceStorageModeShared];
        meshes_[m.pos] = {buffer, uint32_t(m.quads.size())};
    }
}

void Renderer::draw(id<MTLCommandBuffer> cmd, MTLRenderPassDescriptor* pass, const Player& player,
                    float aspect, float viewDistance) {
    const float sy = std::sin(player.yaw), cy = std::cos(player.yaw);
    const float sp = std::sin(player.pitch), cp = std::cos(player.pitch);
    const simd_float3 forward = {sy * cp, sp, -cy * cp};
    const simd_float3 right = {cy, 0, sy};
    const simd_float3 up = simd_cross(right, forward);
    const float t = std::tan(kFov / 2);

    const simd_float4 rowX = simd_make_float4(right / (t * aspect), 0);
    const simd_float4 rowY = simd_make_float4(up / t, 0);
    const simd_float4 rowW = simd_make_float4(forward, 0);

    Frame frame;
    frame.viewProj = simd_matrix_from_rows(rowX, rowY, simd_make_float4(0, 0, 0, kNear), rowW);
    frame.right = simd_make_float4(right * t * aspect, 0);
    frame.up = simd_make_float4(up * t, 0);
    frame.forward = rowW;
    frame.sun = simd_make_float4(simd_normalize(simd_make_float3(0.45f, 0.62f, -0.64f)), viewDistance);

    const simd_float4 planes[5] = {rowW + rowX, rowW - rowX, rowW + rowY, rowW - rowY, rowW};
    const double eye[3] = {player.pos[0], player.pos[1] + Player::kEyeHeight, player.pos[2]};

    pass.colorAttachments[0].loadAction = MTLLoadActionDontCare;  // небо закрасит всё
    pass.depthAttachment.loadAction = MTLLoadActionClear;
    pass.depthAttachment.clearDepth = 0;
    pass.depthAttachment.storeAction = MTLStoreActionDontCare;

    id<MTLRenderCommandEncoder> enc = [cmd renderCommandEncoderWithDescriptor:pass];
    [enc setVertexBytes:&frame length:sizeof(frame) atIndex:0];
    [enc setFragmentBytes:&frame length:sizeof(frame) atIndex:0];

    stats_ = {};
    stats_.chunksTotal = int(meshes_.size());
    [enc setRenderPipelineState:blockPipeline_];
    [enc setDepthStencilState:depthOn_];
    [enc setFrontFacingWinding:MTLWindingCounterClockwise];
    [enc setCullMode:MTLCullModeBack];
    for (const auto& [pos, mesh] : meshes_) {
        // Вычитаем камеру в double: далеко от начала мира картинка не дрожит.
        const simd_float3 offset = {float(double(pos.x) * kChunkSize - eye[0]),
                                    float(double(pos.y) * kChunkSize - eye[1]),
                                    float(double(pos.z) * kChunkSize - eye[2])};
        const simd_float3 mid = offset + kChunkSize * 0.5f;
        bool visible = true;
        for (const simd_float4& p : planes) {
            const float extent = simd_reduce_add(simd_abs(p.xyz)) * kChunkSize * 0.5f;
            if (simd_dot(p.xyz, mid) < -extent) {
                visible = false;
                break;
            }
        }
        if (!visible) continue;

        const ChunkInfo info = {simd_make_float4(offset, 0),
                                {float((pos.x & 7) * kChunkSize), float((pos.y & 7) * kChunkSize),
                                 float((pos.z & 7) * kChunkSize), 0}};
        [enc setVertexBuffer:mesh.quads offset:0 atIndex:1];
        [enc setVertexBytes:&info length:sizeof(info) atIndex:2];
        [enc drawIndexedPrimitives:MTLPrimitiveTypeTriangle
                        indexCount:mesh.count * 6
                         indexType:MTLIndexTypeUInt32
                       indexBuffer:indices_
                 indexBufferOffset:0];
        ++stats_.chunksDrawn;
        stats_.quadsDrawn += mesh.count;
    }

    // Небо последним, только там, где не нарисованы блоки (глубина осталась 0).
    [enc setRenderPipelineState:skyPipeline_];
    [enc setDepthStencilState:depthSky_];
    [enc setCullMode:MTLCullModeNone];
    [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
    [enc endEncoding];
}
