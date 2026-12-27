#import <Cocoa/Cocoa.h>
#import <ImageIO/ImageIO.h>
#import <MetalKit/MetalKit.h>
#import <QuartzCore/QuartzCore.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <thread>

#include "../core/generator.h"
#include "../core/save.h"
#include "../server/server.h"
#import "audio.h"
#include "hud.h"
#import "renderer.h"

namespace {
constexpr int kViewRadius = 12;  // в чанках
constexpr float kViewDistance = float(kViewRadius * kChunkSize);
constexpr float kMouseSensitivity = 0.0022f;

// Коды физических клавиш: работают в любой раскладке.
enum Key : unsigned short { kA = 0, kS = 1, kD = 2, kF = 3, kW = 13, kB = 11, kReturn = 36, kT = 17, kM = 46, kSpace = 49, kEsc = 53 };
constexpr unsigned short kDigits[kSlots] = {18, 19, 20, 21, 23, 22, 26, 28, 25};  // 1-9

NSString* shaderPath() { return [NSBundle.mainBundle pathForResource:@"world" ofType:@"metal"]; }

// Сервер внутри игры: у того, кто создал матч.
class LocalServer {
public:
    explicit LocalServer(ServerConfig config) : server_(config) {}
    ~LocalServer() {
        stop_ = true;
        if (thread_.joinable()) thread_.join();
    }
    bool start(std::string& error) {
        if (!server_.start(error)) return false;
        thread_ = std::thread([this] {
            auto next = std::chrono::steady_clock::now();
            while (!stop_) {
                server_.tick();
                next = std::max(next + std::chrono::milliseconds(50), std::chrono::steady_clock::now() - std::chrono::milliseconds(500));
                std::this_thread::sleep_until(next);
            }
        });
        return true;
    }
    uint16_t port() const { return server_.port(); }

private:
    Server server_;
    std::atomic<bool> stop_{false};
    std::thread thread_;
};

struct LaunchOptions {
    enum Mode { Flat, Join, Host } mode = Flat;
    std::string name = "Игрок", address = "127.0.0.1", password;
    int bots = 0;
};

NSString* savePath() {
    NSURL* folder = [NSFileManager.defaultManager URLForDirectory:NSApplicationSupportDirectory
                                                         inDomain:NSUserDomainMask
                                                appropriateForURL:nil
                                                           create:YES
                                                            error:nil];
    // Раньше игра называлась VoxelGame: забираем мир оттуда. Готовую папку перенос не затрёт.
    NSURL* old = [folder URLByAppendingPathComponent:@"VoxelGame"];
    folder = [folder URLByAppendingPathComponent:@"BetterFights"];
    [NSFileManager.defaultManager moveItemAtURL:old toURL:folder error:nil];
    [NSFileManager.defaultManager createDirectoryAtURL:folder withIntermediateDirectories:YES attributes:nil error:nil];
    return [folder URLByAppendingPathComponent:@"flat.world"].path;
}

// Адрес этого Mac в домашней сети, чтобы сказать его друзьям.
std::string localAddress() {
    std::string result;
    ifaddrs* list = nullptr;
    if (getifaddrs(&list) != 0) return result;
    for (ifaddrs* i = list; i && result.empty(); i = i->ifa_next) {
        if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || !(i->ifa_flags & IFF_UP) || (i->ifa_flags & IFF_LOOPBACK)) continue;
        if (std::string_view(i->ifa_name).substr(0, 2) != "en") continue;
        char text[INET_ADDRSTRLEN] = "";
        inet_ntop(AF_INET, &reinterpret_cast<sockaddr_in*>(i->ifa_addr)->sin_addr, text, sizeof text);
        result = text;
    }
    freeifaddrs(list);
    return result;
}

// То, во что сейчас играем: одиночный мир или матч.
struct Session {
    std::unique_ptr<LocalServer> server;
    std::unique_ptr<MatchClient> match;
    std::unique_ptr<World> flatWorld;
    std::unique_ptr<Game> flatGame;
    std::string path;  // куда сохранять плоский мир, пусто: никуда

    ~Session() { save(); }
    void save() {
        if (path.empty() || !flatGame) return;
        if (!saveWorld(path, *flatWorld, flatGame->player)) NSLog(@"Не удалось сохранить мир: %s", path.c_str());
    }

    World& world() { return match ? match->world() : *flatWorld; }
    Game& game() { return match ? match->game() : *flatGame; }

    static std::unique_ptr<Session> open(const LaunchOptions& o, std::string& error) {
        auto s = std::make_unique<Session>();
        if (o.mode == LaunchOptions::Flat) {
            s->flatWorld = std::make_unique<World>(kViewRadius);
            s->flatGame = std::make_unique<Game>(*s->flatWorld);
            NSString* file = savePath();
            if (!loadWorld(file.UTF8String, *s->flatWorld, s->flatGame->player) &&
                [NSFileManager.defaultManager fileExistsAtPath:file]) {
                // Файл не читается: не затираем его, а откладываем в сторону.
                NSString* aside = [file stringByAppendingFormat:@".broken-%.0f", NSDate.date.timeIntervalSince1970];
                [NSFileManager.defaultManager moveItemAtPath:file toPath:aside error:nil];
            }
            s->path = file.UTF8String;
            return s;
        }
        std::string host = o.address;
        uint16_t port = kDefaultPort;
        if (o.mode == LaunchOptions::Host) {
            ServerConfig config;
            config.bots = o.bots;
            config.password = o.password;
            s->server = std::make_unique<LocalServer>(config);
            if (!s->server->start(error)) return nullptr;
            host = "127.0.0.1";
        } else if (const size_t colon = host.rfind(':'); colon != std::string::npos && host.find(':') == colon) {
            port = uint16_t(std::atoi(host.c_str() + colon + 1));
            host.resize(colon);
        }
        auto connection = Connection::dial(host, port, error);
        if (!connection) return nullptr;
        s->match = std::make_unique<MatchClient>(std::move(connection), o.name, kViewRadius, o.password);
        if (const std::string own = localAddress(); s->server && !own.empty()) s->match->hint = ". Адрес для друзей: " + own;
        return s;
    }
};
}  // namespace

@interface GameView : MTKView <MTKViewDelegate, NSWindowDelegate, NSTextFieldDelegate>
- (void)play:(std::unique_ptr<Session>)session;
@property(nonatomic, copy) void (^onDisconnect)(NSString* reason);
@end

@implementation GameView {
    std::unique_ptr<Session> _session;
    ShopState _shop;
    std::unique_ptr<Audio> _audio;
    NSTextField* _chat;
    double _savedAt, _stepped;
    std::unique_ptr<Renderer> _renderer;
    id<MTLCommandQueue> _queue;
    bool _keys[128];
    bool _tapped[128];  // нажаты с прошлого тика: короткое нажатие не теряется
    GameInput _mouse;
    bool _sneak, _sprint, _captured;
    double _scroll, _accumulator;
    double _lastTime, _statsTime, _cpuSum;
    int _frames;
    std::shared_ptr<std::atomic<double>> _gpuMs;
}

- (instancetype)initWithFrame:(NSRect)rect device:(id<MTLDevice>)device error:(NSString**)error {
    if (!(self = [super initWithFrame:rect device:device])) return nil;
    _renderer = std::make_unique<Renderer>(device, shaderPath(), error);
    if (!_renderer->ok()) return nil;
    _audio = std::make_unique<Audio>();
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

- (void)play:(std::unique_ptr<Session>)session {
    _renderer->reset();
    _session = std::move(session);
    _shop = {};
    _accumulator = 0;
    _lastTime = CACurrentMediaTime();
}

// --- чат

- (void)openChat {
    std::fill(std::begin(_keys), std::end(_keys), false);
    _mouse = {};
    _shop.open = false;
    _chat = [NSTextField textFieldWithString:@""];
    _chat.placeholderString = @"Сообщение всем, Enter отправит";
    _chat.font = [NSFont fontWithName:@"AvenirNext-DemiBold" size:14];
    _chat.frame = NSMakeRect(16, 100, 360, 26);
    _chat.delegate = self;
    [self addSubview:_chat];
    [self.window makeFirstResponder:_chat];
}

- (void)closeChat {
    NSTextField* field = _chat;
    _chat = nil;
    [field removeFromSuperview];
    [self.window makeFirstResponder:self];
}

- (BOOL)control:(NSControl*)control textView:(NSTextView*)view doCommandBySelector:(SEL)command {
    if (command == @selector(insertNewline:)) {
        if (_session && _session->match && _chat.stringValue.length) _session->match->say(_chat.stringValue.UTF8String);
        [self closeChat];
        return YES;
    }
    if (command == @selector(cancelOperation:)) {
        [self closeChat];
        return YES;
    }
    return NO;
}

- (void)playSounds {
    MatchClient* match = _session->match.get();
    const Player& p = _session->game().player;
    if (match) {
        for (const auto& h : match->heard) _audio->play(h.sound, h.pos, p);
        match->heard.clear();
    }
    if (p.onGround && !p.sneaking) _stepped += std::hypot(p.vel[0], p.vel[2]);
}

- (void)buySelected {
    if (_shop.open && _session->match) _session->match->buy(Offer(_shop.selected));
}

- (void)capture:(bool)on {
    if (on == _captured) return;
    _captured = on;
    CGAssociateMouseAndMouseCursorPosition(!on);
    if (on) {
        [NSCursor hide];
    } else {
        [NSCursor unhide];
        std::fill(std::begin(_keys), std::end(_keys), false);
        std::fill(std::begin(_tapped), std::end(_tapped), false);
        _sneak = _sprint = false;
        _mouse = {};
    }
}

- (void)mouseDown:(NSEvent*)e {
    if (!_captured) return [self capture:true];  // первый клик только захватывает мышь
    if (_shop.open) return [self buySelected];
    _mouse.attackHeld = true;
    ++_mouse.attackClicks;
}
- (void)mouseUp:(NSEvent*)e { _mouse.attackHeld = false; }
- (void)rightMouseDown:(NSEvent*)e {
    if (!_captured || _shop.open) return;
    _mouse.useHeld = true;
    ++_mouse.useClicks;
}
- (void)rightMouseUp:(NSEvent*)e { _mouse.useHeld = false; }
- (void)scrollWheel:(NSEvent*)e {
    if (!_captured || !_session || e.momentumPhase != NSEventPhaseNone) return;
    // Трекпад шлёт много мелких сдвигов, колесо мыши один на щелчок.
    if (e.hasPreciseScrollingDeltas) {
        _scroll += e.scrollingDeltaY / 30;
    } else if (e.scrollingDeltaY != 0) {
        _scroll = e.scrollingDeltaY > 0 ? 1 : -1;
    }
    const int steps = int(_scroll);
    _scroll -= steps;
    if (_shop.open) {
        _shop.selected = std::clamp(_shop.selected - steps, 0, int(Offer::Count) - 1);
        return;
    }
    Game* _game = &_session->game();
    _game->slot = ((_game->slot - steps) % kSlots + kSlots) % kSlots;
}
- (void)mouseMoved:(NSEvent*)e {
    if (_captured && _session && !_shop.open) _session->game().player.look(float(e.deltaX) * kMouseSensitivity, float(e.deltaY) * kMouseSensitivity);
}
- (void)mouseDragged:(NSEvent*)e { [self mouseMoved:e]; }
- (void)rightMouseDragged:(NSEvent*)e { [self mouseMoved:e]; }

- (void)keyDown:(NSEvent*)e {
    if (e.keyCode == kEsc && _shop.open) {
        _shop.open = false;
        return;
    }
    if (e.keyCode == kEsc) return [self capture:false];
    if (!_captured || !_session) return;
    if (e.isARepeat) return;
    if (e.keyCode == kM) _audio->muted = !_audio->muted;
    if (e.keyCode == kT && _session->match) return [self openChat];
    Game* _game = &_session->game();
    MatchClient* match = _session->match.get();
    if (e.keyCode == kB && match) _shop.open = !_shop.open && match->nearShop();
    if (e.keyCode == kReturn) [self buySelected];
    if (e.keyCode == kF && !match) _game->setCreative(!_game->creative());
    for (int i = 0; i < kSlots; ++i)
        if (e.keyCode == kDigits[i]) _game->slot = i;
    if (e.keyCode < 128) _keys[e.keyCode] = _tapped[e.keyCode] = true;
}
- (void)keyUp:(NSEvent*)e {
    if (e.keyCode < 128) _keys[e.keyCode] = false;
}
- (void)flagsChanged:(NSEvent*)e {
    _sneak = _captured && (e.modifierFlags & NSEventModifierFlagShift);
    _sprint = _captured && (e.modifierFlags & NSEventModifierFlagControl);
}

- (void)windowDidResignKey:(NSNotification*)n { [self capture:false]; }
- (void)windowWillClose:(NSNotification*)n { [self capture:false]; }

- (void)mtkView:(MTKView*)view drawableSizeWillChange:(CGSize)size {}

- (void)tick {
    GameInput in = _mouse;
    if (_shop.open) in.attackHeld = in.useHeld = false, in.attackClicks = in.useClicks = 0;
    auto down = [&](Key k) { return _keys[k] || _tapped[k]; };
    in.forward = float(down(kW)) - float(down(kS));
    in.right = float(down(kD)) - float(down(kA));
    in.jump = down(kSpace);
    in.sneak = _sneak;
    in.sprint = _sprint;
    if (_session->match) _session->match->tick(in);
    else {
        Game& game = _session->game();
        game.tick(in);
        for (const Action& a : game.actions) {
            const double at[3] = {a.x + 0.5, a.y + 0.5, a.z + 0.5};
            if (a.kind == Action::Break) _audio->play(Sound::Break, at, game.player);
            if (a.kind == Action::Place) _audio->play(Sound::Place, at, game.player);
        }
        game.actions.clear();
    }
    [self playSounds];
    if (_stepped > 1.1) {
        _stepped = 0;
        _audio->play(Sound::Step, _session->game().player.pos, _session->game().player);
    }
    _mouse.attackClicks = _mouse.useClicks = 0;
    std::fill(std::begin(_tapped), std::end(_tapped), false);
}

- (void)drawInMTKView:(MTKView*)view {
    if (!_session) return;
    const double start = CACurrentMediaTime();
    const double dt = std::min(start - _lastTime, 0.25);
    _lastTime = start;

    MatchClient* match = _session->match.get();
    Game* _game = &_session->game();
    World* _world = &_session->world();
    Player& player = _game->player;
    if (match) {
        match->update();
        if (!match->nearShop()) _shop.open = false;
        if (!match->connected()) {
            NSString* reason = match->refusal().empty() ? @"Связь с сервером прервалась" : @(match->refusal().c_str());
            [self capture:false];
            if (_chat) [self closeChat];
            [self play:nullptr];
            // Не из самого кадра: окно с вопросом останавливает его.
            dispatch_async(dispatch_get_main_queue(), ^{ self.onDisconnect(reason); });
            return;
        }
    } else {
        _world->update(player.pos[0], player.pos[2]);
        if (start - _savedAt > 30) _savedAt = start, _session->save();
    }
    for (_accumulator += dt; _accumulator >= kTick; _accumulator -= kTick) [self tick];
    _renderer->sync(*_world);
    double cpu = CACurrentMediaTime() - start;

    // Получение drawable может ждать экран, поэтому в замер не входит.
    MTLRenderPassDescriptor* pass = view.currentRenderPassDescriptor;
    if (pass) {
        const double encodeStart = CACurrentMediaTime();
        id<MTLCommandBuffer> cmd = [_queue commandBuffer];
        const CGSize size = view.drawableSize;
        View v;
        v.alpha = _accumulator / kTick;
        v.width = float(size.width);
        v.height = float(size.height);
        v.scale = float(size.width / std::max(view.bounds.size.width, 1.0));
        v.distance = kViewDistance;
        Canvas canvas(_renderer->font(), v.width / v.scale, v.height / v.scale, v.scale);
        drawHud(canvas, *_game, match, _shop, v.alpha);
        std::vector<BoxItem> boxes;
        if (match) boxes = matchBoxes(*match, v.alpha, start);
        _renderer->draw(cmd, pass, *_game, v, canvas, boxes);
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
            stringWithFormat:@"BetterFights   %s   %.0f FPS   CPU %.2f мс   GPU %.2f мс   чанки %d/%d   грани %llu   %.0f %.0f %.0f%@",
                             itemName(_game->hotbar[_game->slot]), _frames / (start - _statsTime), _cpuSum / _frames * 1000, _gpuMs->load(),
                             s.chunksDrawn, s.chunksTotal, s.quadsDrawn, player.pos[0],
                             player.pos[1], player.pos[2], _game->creative() ? @"   творческий режим" : @""];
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
    GameView* _view;
}

// Стартовое окно. Возвращает false, если выбрали выход.
- (BOOL)ask:(NSString*)message into:(LaunchOptions&)o {
    NSUserDefaults* saved = NSUserDefaults.standardUserDefaults;
    NSUserDefaults* old = [[NSUserDefaults alloc] initWithSuiteName:@"local.voxel-game"];  // прежнее имя игры
    for (NSString* key in @[ @"name", @"address", @"bots" ])
        if (![saved objectForKey:key] && [old objectForKey:key]) [saved setObject:[old objectForKey:key] forKey:key];
    NSTextField* name = [NSTextField textFieldWithString:[saved stringForKey:@"name"] ?: @"Игрок"];
    NSTextField* address = [NSTextField textFieldWithString:[saved stringForKey:@"address"] ?: @"127.0.0.1"];
    NSTextField* password = [NSSecureTextField textFieldWithString:@""];
    password.placeholderString = @"можно не указывать";
    NSPopUpButton* bots = [NSPopUpButton new];
    [bots addItemWithTitle:@"без ботов, ждать друзей"];
    for (int i = 1; i <= 7; ++i) [bots addItemWithTitle:[NSString stringWithFormat:@"%d", i]];
    [bots selectItemAtIndex:std::clamp<NSInteger>([saved objectForKey:@"bots"] ? [saved integerForKey:@"bots"] : 3, 0, 7)];
    NSGridView* grid = [NSGridView gridViewWithViews:@[
        @[ [NSTextField labelWithString:@"Имя"], name ],
        @[ [NSTextField labelWithString:@"Адрес сервера"], address ],
        @[ [NSTextField labelWithString:@"Пароль матча"], password ],
        @[ [NSTextField labelWithString:@"Боты в своём матче"], bots ],
    ]];
    [name.widthAnchor constraintEqualToConstant:240].active = YES;
    grid.frame = NSMakeRect(0, 0, grid.fittingSize.width, grid.fittingSize.height);

    NSAlert* alert = [NSAlert new];
    alert.messageText = @"BetterFights";
    alert.informativeText = message;
    alert.accessoryView = grid;
    [alert addButtonWithTitle:@"Подключиться"];
    [alert addButtonWithTitle:@"Создать матч"];
    [alert addButtonWithTitle:@"Плоский мир"];
    [alert addButtonWithTitle:@"Выйти"];
    const NSModalResponse choice = [alert runModal];
    [saved setObject:name.stringValue forKey:@"name"];
    [saved setObject:address.stringValue forKey:@"address"];
    o.name = name.stringValue.UTF8String;
    o.address = [address.stringValue stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceCharacterSet].UTF8String;
    [saved setInteger:bots.indexOfSelectedItem forKey:@"bots"];
    o.bots = int(bots.indexOfSelectedItem);
    o.password = password.stringValue.UTF8String;
    o.mode = choice == NSAlertFirstButtonReturn    ? LaunchOptions::Join
             : choice == NSAlertSecondButtonReturn ? LaunchOptions::Host
                                                   : LaunchOptions::Flat;
    return choice != NSAlertThirdButtonReturn + 1;
}

- (void)choose:(NSString*)message {
    for (;;) {
        LaunchOptions options;
        if (![self ask:message into:options]) return [NSApp terminate:nil];
        std::string error;
        if (auto session = Session::open(options, error)) {
            [_view play:std::move(session)];
            [_window makeKeyAndOrderFront:nil];
            [_window makeFirstResponder:_view];
            return;
        }
        message = @(error.c_str());
    }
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
    _window.title = @"BetterFights";
    _window.contentMinSize = NSMakeSize(960, 700);
    _window.acceptsMouseMovedEvents = YES;
    _window.contentView = view;
    _window.delegate = view;
    [_window center];
    _view = view;
    __weak AppDelegate* weak = self;
    view.onDisconnect = ^(NSString* reason) { [weak choose:reason]; };
    [NSApp activateIgnoringOtherApps:YES];
    // --connect адрес: сразу в матч, без вопросов.
    NSArray<NSString*>* args = NSProcessInfo.processInfo.arguments;
    if (args.count == 3 && [args[1] isEqualToString:@"--connect"]) {
        LaunchOptions options;
        options.mode = LaunchOptions::Join;
        options.address = args[2].UTF8String;
        options.name = ([NSUserDefaults.standardUserDefaults stringForKey:@"name"] ?: @"Игрок").UTF8String;
        std::string failure;
        if (auto session = Session::open(options, failure)) {
            [_view play:std::move(session)];
            [_window makeKeyAndOrderFront:nil];
            [_window makeFirstResponder:_view];
            return;
        }
        return [self choose:@(failure.c_str())];
    }
    [self choose:@"Матч «Маяки» по сети или спокойная стройка в одиночку."];
}

- (void)applicationWillTerminate:(NSNotification*)n { [_view play:nullptr]; }  // плоский мир сохранится
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication*)app { return YES; }
@end

// Рисует один вид без окна и пишет PNG: проверить картинку и время кадра.
static int screenshot(NSString* path, bool matchShot, bool shopShot) {
    id<MTLDevice> device = MTLCreateSystemDefaultDevice();
    NSString* error = @"Metal недоступен";
    if (!device) return fprintf(stderr, "%s\n", error.UTF8String), 1;
    Renderer renderer(device, shaderPath(), &error);
    if (!renderer.ok()) return fprintf(stderr, "%s\n", error.UTF8String), 1;

    std::string failure;
    LaunchOptions options;
    std::unique_ptr<Server> server;
    std::unique_ptr<MatchClient> rival;
    Session session;
    ShopState shop{shopShot, 1};
    const double loadStart = CACurrentMediaTime();
    if (matchShot) {
        server = std::make_unique<Server>(ServerConfig{0, true, 2, 1, 0, ""});
        if (!server->start(failure)) return fprintf(stderr, "%s\n", failure.c_str()), 1;
        auto join = [&](const char* name) {
            return std::make_unique<MatchClient>(Connection::dial("127.0.0.1", server->port(), failure), name, kViewRadius);
        };
        session.match = join("Аня");
        rival = join("Боря");
        MatchClient& me = *session.match;
        auto run = [&](int ticks) {
            for (int i = 0; i < ticks; ++i) {
                for (MatchClient* c : {&me, rival.get()}) c->update(), c->tick({});
                server->tick();
                renderer.sync(me.world());
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
        };
        while (!me.ready() || !rival->ready()) run(1);
        run(130);
        for (int r = 0; r < kResources; ++r) server->debugGive(me.id(), Resource(r), 12 - 3 * r);
        const Spot s = teamSpawn(me.team), b = teamShop(me.team);
        server->debugTeleport(me.id(), shopShot ? b.x - 2.5 : s.x + 4.5, s.y, shopShot ? b.z + 0.5 : s.z + 0.5);
        server->debugTeleport(rival->id(), s.x + 0.2, s.y, s.z + 1.6);
        run(3);
        for (int i = 0; i < 2; ++i) me.buy(Offer::Felt);
        rival->game().player.yaw = 1.1f;
        me.game().player.pitch = -0.12f;
        me.game().player.yaw = teamYaw(me.team);
        run(10);
        if (!shopShot) {
            server->debugGive(me.id(), Brass, 40);
            const double back[3] = {me.game().player.pos[0], me.game().player.pos[1], me.game().player.pos[2]};
            server->debugTeleport(me.id(), b.x - 2.5, b.y, b.z + 0.5);
            run(3);
            for (const Offer o : {Offer::Bow, Offer::Arrows, Offer::Bomb}) me.buy(o);
            run(3);
            server->debugTeleport(me.id(), back[0], back[1], back[2]);
            run(3);
            me.game().player.pitch = -0.12f;
            auto act = [&](Item item, int hold) {
                for (int i = 0; i < kSlots; ++i)
                    if (me.game().hotbar[i] == item) me.game().slot = i;
                GameInput in;
                in.useHeld = true;
                in.useClicks = 1;
                for (int i = 0; i < hold; ++i) me.tick(in), in.useClicks = 0, run(0), me.update(), server->tick();
            };
            me.game().player.yaw += 0.35f;
            act(items::Bomb, 1);
            run(41);
            me.game().player.yaw -= 0.2f;
            act(items::Bow, 20);
            run(2);
            me.say("Держитесь у маяка!");
            run(2);
        }
    } else {
        session.flatWorld = std::make_unique<World>(kViewRadius);
        World& world = *session.flatWorld;
        do {
            world.update(0, 0);
            renderer.sync(world);
            std::this_thread::sleep_for(std::chrono::microseconds(200));
        } while (!world.idle());
        renderer.sync(world);
        session.flatGame = std::make_unique<Game>(world);
        // Небольшая постройка, чтобы на снимке были все блоки, рамка и ход ломания.
        Game& game = *session.flatGame;
        for (int i = 0; i < kSlots; ++i)
            for (int h = 0; h <= i % 3; ++h) world.setBlock(i - 3, kGroundY + h, -6, kHotbar[i]);
        for (int x = 2; x < 5; ++x) world.setBlock(x, kGroundY - 1, -2, blocks::Air);
        world.setBlock(0, kGroundY, -3, blocks::Amber);
        renderer.sync(world);
        game.player.teleport(0.9, kGroundY, 0.9);
        game.player.yaw = -0.05f;
        game.player.pitch = -0.33f;
        GameInput hold;
        hold.attackHeld = true;
        for (int i = 0; i < 32; ++i) game.tick(hold);
    }
    Game& game = session.game();
    printf("загрузка за %.0f мс\n", (CACurrentMediaTime() - loadStart) * 1000);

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

    View view;
    view.width = W;
    view.height = H;
    view.scale = 2;
    view.distance = kViewDistance;
    Canvas canvas(renderer.font(), view.width / view.scale, view.height / view.scale, view.scale);
    drawHud(canvas, game, session.match.get(), shop, view.alpha);
    std::vector<BoxItem> boxes;
    if (session.match) boxes = matchBoxes(*session.match, view.alpha, 0.4);
    id<MTLCommandQueue> queue = [device newCommandQueue];
    double cpu = 0, gpu = 0;
    constexpr int kFrames = 60;
    for (int i = 0; i < kFrames; ++i) {
        @autoreleasepool {
            id<MTLCommandBuffer> cmd = [queue commandBuffer];
            const double t = CACurrentMediaTime();
            renderer.draw(cmd, pass, game, view, canvas, boxes);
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
        const std::string_view mode = argc == 3 ? argv[1] : "";
        if (mode == "--screenshot") return screenshot(@(argv[2]), false, false);
        if (mode == "--screenshot-match") return screenshot(@(argv[2]), true, false);
        if (mode == "--screenshot-shop") return screenshot(@(argv[2]), true, true);

        NSApplication* app = NSApplication.sharedApplication;
        app.activationPolicy = NSApplicationActivationPolicyRegular;
        NSMenu* bar = [NSMenu new];
        NSMenuItem* item = [bar addItemWithTitle:@"" action:nil keyEquivalent:@""];
        NSMenu* menu = [NSMenu new];
        [menu addItemWithTitle:@"Завершить BetterFights" action:@selector(terminate:) keyEquivalent:@"q"];
        item.submenu = menu;
        app.mainMenu = bar;
        AppDelegate* delegate = [AppDelegate new];
        app.delegate = delegate;
        [app run];
    }
    return 0;
}
