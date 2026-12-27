#import "renderer.h"

#import <CoreText/CoreText.h>

#include <simd/simd.h>

#include <cmath>

#include "renderer_constants.h"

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

    auto pipeline = [&](NSString* vs, NSString* fs, bool blend) -> id<MTLRenderPipelineState> {
        MTLRenderPipelineDescriptor* d = [MTLRenderPipelineDescriptor new];
        d.vertexFunction = [lib newFunctionWithName:vs];
        d.fragmentFunction = [lib newFunctionWithName:fs];
        d.colorAttachments[0].pixelFormat = kColor;
        if (blend) {
            MTLRenderPipelineColorAttachmentDescriptor* c = d.colorAttachments[0];
            c.blendingEnabled = YES;
            c.sourceRGBBlendFactor = MTLBlendFactorSourceAlpha;
            c.destinationRGBBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
        }
        d.depthAttachmentPixelFormat = kDepth;
        d.rasterSampleCount = kSamples;
        return [device newRenderPipelineStateWithDescriptor:d error:&err];
    };
    skyPipeline_ = pipeline(@"skyVertex", @"skyFragment", false);
    if (skyPipeline_) targetPipeline_ = pipeline(@"targetVertex", @"targetFragment", true);
    if (targetPipeline_) hudPipeline_ = pipeline(@"hudVertex", @"hudFragment", true);
    if (hudPipeline_) textPipeline_ = pipeline(@"textVertex", @"textFragment", true);
    if (textPipeline_) boxPipeline_ = pipeline(@"boxVertex", @"boxFragment", false);
    id<MTLRenderPipelineState> block = boxPipeline_ ? pipeline(@"blockVertex", @"blockFragment", false) : nil;
    if (!block) {
        *error = err.localizedDescription;
        return;
    }

    MTLDepthStencilDescriptor* depth = [MTLDepthStencilDescriptor new];
    depth.depthCompareFunction = MTLCompareFunctionEqual;  // для неба: только пустые пиксели
    depthSky_ = [device newDepthStencilStateWithDescriptor:depth];
    depth.depthCompareFunction = MTLCompareFunctionAlways;
    depthNone_ = [device newDepthStencilStateWithDescriptor:depth];
    depth.depthCompareFunction = MTLCompareFunctionGreater;
    depthTest_ = [device newDepthStencilStateWithDescriptor:depth];
    depth.depthCompareFunction = MTLCompareFunctionGreater;  // обратная глубина: точнее вдали
    depth.depthWriteEnabled = YES;
    depthOn_ = [device newDepthStencilStateWithDescriptor:depth];

    indices_ = [device newBufferWithLength:kMaxQuads * 6 * sizeof(uint32_t)
                                   options:MTLResourceStorageModeShared];
    auto* out = static_cast<uint32_t*>(indices_.contents);
    for (uint32_t q = 0; q < kMaxQuads; ++q)
        for (uint32_t i : {0u, 1u, 2u, 0u, 2u, 3u}) *out++ = q * 4 + i;

    buildFont();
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

void Renderer::draw(id<MTLCommandBuffer> cmd, MTLRenderPassDescriptor* pass, const Game& game,
                    const View& view, const Canvas& canvas, const std::vector<BoxItem>& boxes) {
    const Player& player = game.player;
    const float aspect = view.width / view.height;
    const float sy = std::sin(player.yaw), cy = std::cos(player.yaw);
    const float sp = std::sin(player.pitch), cp = std::cos(player.pitch);
    const simd_float3 forward = {sy * cp, sp, -cy * cp};
    const simd_float3 right = {cy, 0, sy};
    const simd_float3 up = simd_cross(right, forward);
    const float t = std::tan(kFov * float(player.fovScale(view.alpha)) / 2);

    const simd_float4 rowX = simd_make_float4(right / (t * aspect), 0);
    const simd_float4 rowY = simd_make_float4(up / t, 0);
    const simd_float4 rowW = simd_make_float4(forward, 0);

    Frame frame;
    frame.viewProj = simd_matrix_from_rows(rowX, rowY, simd_make_float4(0, 0, 0, kNear), rowW);
    frame.right = simd_make_float4(right * t * aspect, 0);
    frame.up = simd_make_float4(up * t, 0);
    frame.forward = rowW;
    frame.sun = simd_make_float4(simd_normalize(simd_make_float3(0.45f, 0.62f, -0.64f)), view.distance);

    const simd_float4 planes[5] = {rowW + rowX, rowW - rowX, rowW + rowY, rowW - rowY, rowW};
    double eye[3];
    player.eye(view.alpha, eye);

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

    if (!boxes.empty()) {
        id<MTLBuffer> buffer = [device_ newBufferWithBytes:boxes.data()
                                                    length:boxes.size() * sizeof(BoxItem)
                                                   options:MTLResourceStorageModeShared];
        [enc setRenderPipelineState:boxPipeline_];
        [enc setCullMode:MTLCullModeNone];
        [enc setVertexBuffer:buffer offset:0 atIndex:1];
        [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:36 instanceCount:boxes.size()];
    }

    // Небо последним, только там, где не нарисованы блоки (глубина осталась 0).
    [enc setRenderPipelineState:skyPipeline_];
    [enc setDepthStencilState:depthSky_];
    [enc setCullMode:MTLCullModeNone];
    [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
    if (game.canAct) drawTarget(enc, game, view, eye);
    drawCanvas(enc, canvas);
    [enc endEncoding];
}

void Renderer::drawTarget(id<MTLRenderCommandEncoder> enc, const Game& game, const View& view, const double eye[3]) {
    const auto hit = game.target(view.alpha);
    if (!hit) return;
    const simd_float4 target = {float(hit->block[0] - eye[0]), float(hit->block[1] - eye[1]),
                                float(hit->block[2] - eye[2]), float(game.breaking(*hit))};
    [enc setRenderPipelineState:targetPipeline_];
    [enc setDepthStencilState:depthTest_];
    [enc setVertexBytes:&target length:sizeof(target) atIndex:1];
    [enc setFragmentBytes:&target length:sizeof(target) atIndex:1];
    [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:36];
}

void Renderer::drawCanvas(id<MTLRenderCommandEncoder> enc, const Canvas& canvas) {
    [enc setDepthStencilState:depthNone_];
    auto draw = [&](id<MTLRenderPipelineState> pipeline, const auto& list) {
        if (list.empty()) return;
        id<MTLBuffer> buffer = [device_ newBufferWithBytes:list.data()
                                                    length:list.size() * sizeof(list[0])
                                                   options:MTLResourceStorageModeShared];
        [enc setRenderPipelineState:pipeline];
        [enc setVertexBuffer:buffer offset:0 atIndex:0];
        [enc setFragmentBuffer:buffer offset:0 atIndex:0];
        [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4 instanceCount:list.size()];
    };
    draw(hudPipeline_, canvas.rects);
    [enc setFragmentTexture:atlas_ atIndex:0];
    draw(textPipeline_, canvas.glyphs);
}

// Рисует буквы в одну текстуру: латиница, кириллица и несколько знаков.
void Renderer::buildFont() {
    std::vector<char32_t> codes;
    for (char32_t c = 32; c < 127; ++c) codes.push_back(c);
    for (char32_t c = 0x401; c <= 0x457; ++c) codes.push_back(c);
    for (char32_t c : {U'×', U'«', U'»', U'№', U'–', U'…', U'ґ', U'Ґ'}) codes.push_back(c);
    constexpr size_t kCell = 64, kColumns = 16;
    const size_t w = kCell * kColumns, h = kCell * ((codes.size() + kColumns - 1) / kColumns);

    std::vector<uint8_t> pixels(w * h);
    CGColorSpaceRef gray = CGColorSpaceCreateDeviceGray();
    CGContextRef ctx = CGBitmapContextCreate(pixels.data(), w, h, 8, w, gray, kCGImageAlphaNone);
    CTFontRef font = CTFontCreateWithName(CFSTR("AvenirNext-DemiBold"), 40, nullptr);
    CGColorRef white = CGColorCreateGenericGray(1, 1);
    NSDictionary* style = @{(id)kCTFontAttributeName : (__bridge id)font,
                            (id)kCTForegroundColorAttributeName : (__bridge id)white};
    for (size_t i = 0; i < codes.size(); ++i) {
        const auto unit = unichar(codes[i]);
        NSAttributedString* text =
            [[NSAttributedString alloc] initWithString:[NSString stringWithCharacters:&unit length:1] attributes:style];
        CTLineRef line = CTLineCreateWithAttributedString((__bridge CFAttributedStringRef)text);
        const size_t col = i % kColumns, row = i / kColumns;
        CGContextSetTextPosition(ctx, CGFloat(col * kCell + 8), CGFloat(h - (row + 1) * kCell + 18));
        CTLineDraw(line, ctx);
        font_.glyphs[codes[i]] = {
            {float(col * kCell) / float(w), float(row * kCell) / float(h), float(kCell) / float(w), float(kCell) / float(h)},
            float(CTLineGetTypographicBounds(line, nullptr, nullptr, nullptr)) / 40};
        CFRelease(line);
    }
    CGColorRelease(white);
    CFRelease(font);
    CGContextRelease(ctx);
    CGColorSpaceRelease(gray);

    MTLTextureDescriptor* d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR8Unorm
                                                                                 width:w height:h mipmapped:NO];
    atlas_ = [device_ newTextureWithDescriptor:d];
    [atlas_ replaceRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:0 withBytes:pixels.data() bytesPerRow:w];
}
