#import <Cocoa/Cocoa.h>
#import <ImageIO/ImageIO.h>
#import <MetalKit/MetalKit.h>
#import <QuartzCore/QuartzCore.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <thread>

#include "../core/generator.h"
#import "renderer.h"

namespace {
constexpr int kViewRadius = 12;  // в чанках
constexpr float kViewDistance = float(kViewRadius * kChunkSize);
constexpr float kMouseSensitivity = 0.0022f;

// Коды физических клавиш: работают в любой раскладке.
enum Key : unsigned short { kA = 0, kS = 1, kD = 2, kF = 3, kC = 8, kW = 13, kSpace = 49, kEsc = 53 };

NSString* shaderPath() { return [NSBundle.mainBundle pathForResource:@"world" ofType:@"metal"]; }
}  // namespace

@interface GameView : MTKView <MTKViewDelegate, NSWindowDelegate>
@end

@implementation GameView {
    std::unique_ptr<World> _world;
    std::unique_ptr<Renderer> _renderer;
    Player _player;
    id<MTLCommandQueue> _queue;
    bool _keys[128];
    bool _fast, _captured;
    double _lastTime, _statsTime, _cpuSum;
    int _frames;
    std::shared_ptr<std::atomic<double>> _gpuMs;
}

- (instancetype)initWithFrame:(NSRect)rect device:(id<MTLDevice>)device error:(NSString**)error {
    if (!(self = [super initWithFrame:rect device:device])) return nil;
    _renderer = std::make_unique<Renderer>(device, shaderPath(), error);
    if (!_renderer->ok()) return nil;
    _world = std::make_unique<World>(kViewRadius);
    _queue = [device newCommandQueue];
    _gpuMs = std::make_shared<std::atomic<double>>(0);
    _lastTime = _statsTime = CACurrentMediaTime();
    self.colorPixelFormat = Renderer::kColor;
    self.depthStencilPixelFormat = Renderer::kDepth;
    self.sampleCount = Renderer::kSamples;
    self.preferredFramesPerSecond = NSScreen.mainScreen.maximumFramesPerSecond;
    self.delegate = self;
    return self;
}

- (BOOL)acceptsFirstResponder { return YES; }

- (void)capture:(bool)on {
    if (on == _captured) return;
    _captured = on;
    CGAssociateMouseAndMouseCursorPosition(!on);
    if (on) {
        [NSCursor hide];
    } else {
        [NSCursor unhide];
        std::fill(std::begin(_keys), std::end(_keys), false);
        _fast = false;
    }
}

- (void)mouseDown:(NSEvent*)e { [self capture:true]; }
- (void)mouseMoved:(NSEvent*)e {
    if (_captured) _player.look(float(e.deltaX) * kMouseSensitivity, float(e.deltaY) * kMouseSensitivity);
}
- (void)mouseDragged:(NSEvent*)e { [self mouseMoved:e]; }
- (void)rightMouseDragged:(NSEvent*)e { [self mouseMoved:e]; }

- (void)keyDown:(NSEvent*)e {
    if (e.keyCode == kEsc) return [self capture:false];
    if (!_captured) return;
    if (e.keyCode == kF && !e.isARepeat) _player.flying = !_player.flying;
    if (e.keyCode < 128) _keys[e.keyCode] = true;
}
- (void)keyUp:(NSEvent*)e {
    if (e.keyCode < 128) _keys[e.keyCode] = false;
}
- (void)flagsChanged:(NSEvent*)e {
    _fast = _captured && (e.modifierFlags & NSEventModifierFlagShift);
}

- (void)windowDidResignKey:(NSNotification*)n { [self capture:false]; }
- (void)windowWillClose:(NSNotification*)n { [self capture:false]; }

- (void)mtkView:(MTKView*)view drawableSizeWillChange:(CGSize)size {}

- (void)drawInMTKView:(MTKView*)view {
    const double start = CACurrentMediaTime();
    const double dt = std::min(start - _lastTime, 0.05);
    _lastTime = start;

    PlayerInput in;
    in.forward = float(_keys[kW]) - float(_keys[kS]);
    in.right = float(_keys[kD]) - float(_keys[kA]);
    in.up = float(_keys[kSpace]) - float(_keys[kC]);
    in.jump = _keys[kSpace];
    in.fast = _fast;
    _world->update(_player.pos[0], _player.pos[2]);
    _player.step(dt, in, *_world);
    _renderer->sync(*_world);
    double cpu = CACurrentMediaTime() - start;

    // Получение drawable может ждать экран, поэтому в замер не входит.
    MTLRenderPassDescriptor* pass = view.currentRenderPassDescriptor;
    if (pass) {
        const double encodeStart = CACurrentMediaTime();
        id<MTLCommandBuffer> cmd = [_queue commandBuffer];
        const CGSize size = view.drawableSize;
        _renderer->draw(cmd, pass, _player, float(size.width / size.height), kViewDistance);
        [cmd presentDrawable:view.currentDrawable];
        auto gpuMs = _gpuMs;
        [cmd addCompletedHandler:^(id<MTLCommandBuffer> b) {
            gpuMs->store((b.GPUEndTime - b.GPUStartTime) * 1000);
        }];
        [cmd commit];
        cpu += CACurrentMediaTime() - encodeStart;
    }

    _cpuSum += cpu;
    ++_frames;
    if (start - _statsTime >= 0.5) {
        const RenderStats& s = _renderer->stats();
        self.window.title = [NSString
            stringWithFormat:@"Voxel Game   %.0f FPS   CPU %.2f мс   GPU %.2f мс   чанки %d/%d   грани %llu   %.0f %.0f %.0f%@",
                             _frames / (start - _statsTime), _cpuSum / _frames * 1000, _gpuMs->load(),
                             s.chunksDrawn, s.chunksTotal, s.quadsDrawn, _player.pos[0],
                             _player.pos[1], _player.pos[2], _player.flying ? @"   полёт" : @""];
        _statsTime = start;
        _cpuSum = 0;
        _frames = 0;
    }
}
@end

@interface AppDelegate : NSObject <NSApplicationDelegate>
@end

@implementation AppDelegate {
    NSWindow* _window;
}

- (void)applicationDidFinishLaunching:(NSNotification*)n {
    const NSRect rect = NSMakeRect(0, 0, 1280, 800);
    NSString* error = @"Metal недоступен";
    id<MTLDevice> device = MTLCreateSystemDefaultDevice();
    GameView* view = device ? [[GameView alloc] initWithFrame:rect device:device error:&error] : nil;
    if (!view) {
        NSAlert* alert = [NSAlert new];
        alert.messageText = @"Не удалось запустить игру";
        alert.informativeText = error;
        [alert runModal];
        [NSApp terminate:nil];
        return;
    }
    _window = [[NSWindow alloc] initWithContentRect:rect
                                          styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                                                    NSWindowStyleMaskMiniaturizable |
                                                    NSWindowStyleMaskResizable
                                            backing:NSBackingStoreBuffered
                                              defer:NO];
    _window.releasedWhenClosed = NO;
    _window.title = @"Voxel Game";
    _window.contentMinSize = NSMakeSize(480, 300);
    _window.acceptsMouseMovedEvents = YES;
    _window.contentView = view;
    _window.delegate = view;
    [_window center];
    [_window makeKeyAndOrderFront:nil];
    [_window makeFirstResponder:view];
    [NSApp activateIgnoringOtherApps:YES];
}

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication*)app { return YES; }
@end

// Рисует один вид без окна и пишет PNG: проверить картинку и время кадра.
static int screenshot(NSString* path) {
    id<MTLDevice> device = MTLCreateSystemDefaultDevice();
    NSString* error = @"Metal недоступен";
    if (!device) return fprintf(stderr, "%s\n", error.UTF8String), 1;
    Renderer renderer(device, shaderPath(), &error);
    if (!renderer.ok()) return fprintf(stderr, "%s\n", error.UTF8String), 1;

    World world(kViewRadius);
    const double loadStart = CACurrentMediaTime();
    do {
        world.update(0, 0);
        renderer.sync(world);
        std::this_thread::sleep_for(std::chrono::microseconds(200));
    } while (!world.idle());
    renderer.sync(world);
    printf("мир загружен за %.0f мс\n", (CACurrentMediaTime() - loadStart) * 1000);

    constexpr NSUInteger W = 2560, H = 1600;
    auto texture = [&](MTLPixelFormat format, bool resolve) {
        MTLTextureDescriptor* d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format
                                                                                     width:W
                                                                                    height:H
                                                                                 mipmapped:NO];
        d.usage = MTLTextureUsageRenderTarget;
        d.storageMode = resolve ? MTLStorageModeShared : MTLStorageModePrivate;
        if (!resolve) {
            d.textureType = MTLTextureType2DMultisample;
            d.sampleCount = Renderer::kSamples;
        }
        return [device newTextureWithDescriptor:d];
    };
    id<MTLTexture> target = texture(Renderer::kColor, true);
    MTLRenderPassDescriptor* pass = [MTLRenderPassDescriptor new];
    pass.colorAttachments[0].texture = texture(Renderer::kColor, false);
    pass.colorAttachments[0].resolveTexture = target;
    pass.colorAttachments[0].storeAction = MTLStoreActionMultisampleResolve;
    pass.depthAttachment.texture = texture(Renderer::kDepth, false);

    Player player;
    player.pos[1] = kGroundY + 5;
    player.yaw = 0.35f;
    player.pitch = -0.22f;
    id<MTLCommandQueue> queue = [device newCommandQueue];
    double cpu = 0, gpu = 0;
    constexpr int kFrames = 60;
    for (int i = 0; i < kFrames; ++i) {
        @autoreleasepool {
            id<MTLCommandBuffer> cmd = [queue commandBuffer];
            const double t = CACurrentMediaTime();
            renderer.draw(cmd, pass, player, float(W) / H, kViewDistance);
            cpu += CACurrentMediaTime() - t;
            [cmd commit];
            [cmd waitUntilCompleted];
            if (cmd.error) return fprintf(stderr, "%s\n", cmd.error.localizedDescription.UTF8String), 1;
            gpu += cmd.GPUEndTime - cmd.GPUStartTime;
        }
    }
    const RenderStats& s = renderer.stats();
    printf("%lux%lu: CPU %.3f мс, GPU %.3f мс, чанки %d/%d, грани %llu\n", W, H, cpu / kFrames * 1000,
           gpu / kFrames * 1000, s.chunksDrawn, s.chunksTotal, s.quadsDrawn);

    std::vector<uint8_t> pixels(W * H * 4);
    [target getBytes:pixels.data() bytesPerRow:W * 4 fromRegion:MTLRegionMake2D(0, 0, W, H) mipmapLevel:0];
    CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef ctx = CGBitmapContextCreate(pixels.data(), W, H, 8, W * 4, space,
                                             uint32_t(kCGImageAlphaNoneSkipFirst) | uint32_t(kCGBitmapByteOrder32Little));
    CGImageRef image = CGBitmapContextCreateImage(ctx);
    CGImageDestinationRef file = CGImageDestinationCreateWithURL(
        (__bridge CFURLRef)[NSURL fileURLWithPath:path], (__bridge CFStringRef)UTTypePNG.identifier, 1, nullptr);
    bool saved = false;
    if (file) {
        CGImageDestinationAddImage(file, image, nullptr);
        saved = CGImageDestinationFinalize(file);
        CFRelease(file);
    }
    CGImageRelease(image);
    CGContextRelease(ctx);
    CGColorSpaceRelease(space);
    if (!saved) fprintf(stderr, "не удалось записать PNG\n");
    return saved ? 0 : 1;
}

int main(int argc, const char* argv[]) {
    @autoreleasepool {
        if (argc == 3 && std::string_view(argv[1]) == "--screenshot") return screenshot(@(argv[2]));

        NSApplication* app = NSApplication.sharedApplication;
        app.activationPolicy = NSApplicationActivationPolicyRegular;
        NSMenu* bar = [NSMenu new];
        NSMenuItem* item = [bar addItemWithTitle:@"" action:nil keyEquivalent:@""];
        NSMenu* menu = [NSMenu new];
        [menu addItemWithTitle:@"Завершить Voxel Game" action:@selector(terminate:) keyEquivalent:@"q"];
        item.submenu = menu;
        app.mainMenu = bar;
        AppDelegate* delegate = [AppDelegate new];
        app.delegate = delegate;
        [app run];
    }
    return 0;
}
