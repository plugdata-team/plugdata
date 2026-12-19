
#include <juce_core/juce_core.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include "OSUtils.h"

#import <Metal/Metal.h>
#include <objc/runtime.h>

#if JUCE_MAC
#import <Foundation/Foundation.h>
#import <Cocoa/Cocoa.h>
#import <QuartzCore/QuartzCore.h>
#include <Carbon/Carbon.h>
#import <string>
#include <raw_keyboard_input/raw_keyboard_input.mm>


static char insetTitlebarKey;
static IMP originalCloseButtonOrigin = nullptr;
static IMP originalTitlebarHeight = nullptr;

static bool usesInsetTitlebar(NSView* frameView)
{
    NSWindow* window = frameView.window;
    if (!window || (window.styleMask & NSWindowStyleMaskFullScreen) || window.level == NSPopUpMenuWindowLevel)
        return false;

    return [objc_getAssociatedObject(window, &insetTitlebarKey) boolValue];
}

static NSPoint insetCloseButtonOrigin(NSView* frameView, SEL selector)
{
    if (usesInsetTitlebar(frameView))
        return { 15, frameView.bounds.size.height - 26 };

    return reinterpret_cast<NSPoint (*)(id, SEL)>(originalCloseButtonOrigin)(frameView, selector);
}

static CGFloat insetTitlebarHeight(NSView* frameView, SEL selector)
{
    if (usesInsetTitlebar(frameView))
        return 34;

    return reinterpret_cast<CGFloat (*)(id, SEL)>(originalTitlebarHeight)(frameView, selector);
}

// These are private AppKit methods: if one is gone or its signature changed, keep the native layout
static IMP replaceFrameViewMethod(Class frameViewClass, SEL selector, char const* expectedReturnType, IMP replacement)
{
    Method method = class_getInstanceMethod(frameViewClass, selector);
    if (!method || method_getNumberOfArguments(method) != 2)
        return nullptr;

    char* returnType = method_copyReturnType(method);
    bool const matches = strcmp(returnType, expectedReturnType) == 0;
    free(returnType);

    return matches ? method_setImplementation(method, replacement) : nullptr;
}

// Installed once and never swapped back; the per-window flag decides which windows get the inset layout
static void installInsetTitlebarOverrides(Class frameViewClass)
{
    if (!originalCloseButtonOrigin)
        originalCloseButtonOrigin = replaceFrameViewMethod(frameViewClass, @selector(_closeButtonOrigin), @encode(NSPoint), reinterpret_cast<IMP>(insetCloseButtonOrigin));
    if (!originalTitlebarHeight)
        originalTitlebarHeight = replaceFrameViewMethod(frameViewClass, @selector(_titlebarHeight), @encode(CGFloat), reinterpret_cast<IMP>(insetTitlebarHeight));
}

int getStyleMask(bool nativeTitlebar) {
    
    unsigned int style = NSWindowStyleMaskTitled;
    
    style |= NSWindowStyleMaskMiniaturizable;
    style |= NSWindowStyleMaskClosable;
    style |= NSWindowStyleMaskResizable;
    
    if(!nativeTitlebar) {
        style |= NSWindowStyleMaskFullSizeContentView;
    }

    return style;
}

void OSUtils::setWindowMovable(juce::ComponentPeer* peer, bool canMove) {
    auto* view = static_cast<NSView*>(peer->getNativeHandle());
    
    if(!view) return;
    
    NSWindow* window = view.window;
    if(window)
    {
        [window setMovable: canMove];
    }
}

@interface NSWindow (Private)
- (void)_tileTitlebarAndRedisplay:(BOOL)redisplay;
@end

void OSUtils::enableInsetTitlebarButtons(juce::ComponentPeer* peer, bool enable) {
    NSWindow* window = static_cast<NSView*>(peer->getNativeHandle()).window;

    // Changing the style mask would break fullscreen: call this again once it has ended
    if (!window || (window.styleMask & NSWindowStyleMaskFullScreen))
        return;

    objc_setAssociatedObject(window, &insetTitlebarKey, @(enable), OBJC_ASSOCIATION_RETAIN_NONATOMIC);

    if(enable) {
        window.titlebarAppearsTransparent = true;
        window.titleVisibility = NSWindowTitleHidden;
        window.styleMask = getStyleMask(false);
    }
    else {
        window.titlebarAppearsTransparent = false;
        window.titleVisibility = NSWindowTitleVisible;
        window.styleMask = getStyleMask(true);
    }
    
    // Non-opaque window with a dropshadow has a negative impact on rendering performance
    window.opaque = TRUE;

    // Fixes shadow rendering bug by ensuring there is always something visible to draw a shadow behind
    window.backgroundColor = [NSColor windowBackgroundColor];
    
    // Only after the styleMask change: JUCE creates the window borderless, without these methods
    NSView* frameView = window.contentView.superview;
    installInsetTitlebarOverrides([frameView class]);

    if ([frameView respondsToSelector:@selector(_tileTitlebarAndRedisplay:)]) {
      [(id)frameView _tileTitlebarAndRedisplay:NO];
    }
    
    [window update];
}

static char fullScreenObserverKey;

void OSUtils::onFullScreenChange(juce::ComponentPeer* peer, std::function<void()> callback)
{
    NSWindow* window = static_cast<NSView*>(peer->getNativeHandle()).window;
    if (!window || objc_getAssociatedObject(window, &fullScreenObserverKey))
        return;

    objc_setAssociatedObject(window, &fullScreenObserverKey, @YES, OBJC_ASSOCIATION_RETAIN_NONATOMIC);

    // Runs after JUCE's own windowDidExitFullScreen:, which resets the style mask
    auto* center = [NSNotificationCenter defaultCenter];
    void (^notify)(NSNotification*) = ^(NSNotification*) { callback(); };
    id didEnter = [center addObserverForName:NSWindowDidEnterFullScreenNotification object:window queue:nil usingBlock:notify];
    id didExit = [center addObserverForName:NSWindowDidExitFullScreenNotification object:window queue:nil usingBlock:notify];
    __block id willClose = [center addObserverForName:NSWindowWillCloseNotification object:window queue:nil usingBlock:^(NSNotification*) {
        for (id observer in @[didEnter, didExit, willClose])
            [center removeObserver:observer];
    }];
}

void OSUtils::hideTitlebarButtons(juce::ComponentPeer* peer, bool hideMinimiseButton, bool hideMaximiseButton, bool hideCloseButton)
{
    auto* view = static_cast<NSView*>(peer->getNativeHandle());
    if(!view) return;
    
    NSWindow* nsWindow = [view window];
    NSButton *minimizeButton = [nsWindow standardWindowButton:NSWindowMiniaturizeButton];
    NSButton *maximizeButton = [nsWindow standardWindowButton:NSWindowZoomButton];
    NSButton *closeButton = [nsWindow standardWindowButton:NSWindowCloseButton];

        [minimizeButton setHidden: hideMinimiseButton ? YES : NO];
        [minimizeButton setEnabled: hideMinimiseButton ? NO : YES];
        [maximizeButton setHidden: hideMaximiseButton ? YES : NO];
        [maximizeButton setEnabled: hideMaximiseButton ? NO : YES];
        [closeButton setHidden: hideCloseButton ? YES : NO];
        [closeButton setEnabled: hideCloseButton ? NO : YES];
}

OSUtils::KeyboardLayout OSUtils::getKeyboardLayout()
{
    TISInputSourceRef source = TISCopyCurrentKeyboardInputSource();
    auto *s = (__bridge NSString *)(TISGetInputSourceProperty(source, kTISPropertyInputSourceID));
    auto const* locale = [[s substringWithRange:NSMakeRange(20, [s length]-20)] UTF8String];
    
    if(!strcmp(locale, "Belgian") || !strcmp(locale, "French") || !strcmp(locale, "ABC-AZERTY")) {
        return AZERTY;
    }
    
    return QWERTY;
}

// ObjC class names are shared by the whole process, so plugdata's binaries (standalone, VST3, AU...)
// can't declare classes statically: hosts may load several of them at once.
OSUtils::ScrollTracker::ScrollTracker()
{
    bool* gesturingFlag = &gesturing;
    observer = [NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskScrollWheel | NSEventMaskMagnify | NSEventMaskLeftMouseDown handler:^NSEvent* (NSEvent* event) {
        // A click also ends the gesture, in case its end event went to another window
        if (event.type == NSEventTypeLeftMouseDown || event.phase == NSEventPhaseEnded || event.phase == NSEventPhaseCancelled) {
            *gesturingFlag = false;
        } else if (event.phase == NSEventPhaseBegan) {
            *gesturingFlag = true;
        }
        return event;
    }];
}

OSUtils::ScrollTracker::~ScrollTracker()
{
    [NSEvent removeMonitor:static_cast<id>(observer)];
}

float OSUtils::MTLGetPixelScale(void* view) {
    auto* nsView = reinterpret_cast<NSView*>(view);
    
    CGFloat scale = 1.0;
        if ([nsView respondsToSelector:@selector(convertRectToBacking:)]) {
            NSRect backingRect = [nsView convertRectToBacking:[nsView bounds]];
            scale = backingRect.size.width / [nsView bounds].size.width;
        } else {
            // Fallback for macOS versions that do not support backing scale
            NSWindow *window = [nsView window];
            if (window) {
                scale = [window backingScaleFactor];
            }
        }
        return scale;
}

static NSView* passThroughHitTest(id, SEL, NSPoint)
{
    return nil;
}

// An NSView that lets mouse events through, registered under a random name (see ScrollTracker)
static Class getPassThroughViewClass()
{
    static Class viewClass = [] {
        auto const name = "plugdata_MTLView_" + juce::String::toHexString(juce::Random().nextInt64());
        Class cls = objc_allocateClassPair([NSView class], name.toRawUTF8(), 0);
        auto* hitTest = class_getInstanceMethod([NSView class], @selector(hitTest:));
        class_addMethod(cls, @selector(hitTest:), (IMP)passThroughHitTest, method_getTypeEncoding(hitTest));
        objc_registerClassPair(cls);
        return cls;
    }();
    return viewClass;
}

void* OSUtils::MTLCreateView(void* parent, int x, int y, int width, int height)
{
    NSView *childView = [[getPassThroughViewClass() alloc] initWithFrame:NSMakeRect(x, y, width, height)];

    CAMetalLayer* metalLayer = [CAMetalLayer new];
    metalLayer.device = MTLCreateSystemDefaultDevice();
    metalLayer.pixelFormat = MTLPixelFormatBGRA8Unorm;
    metalLayer.framebufferOnly = NO;
    metalLayer.presentsWithTransaction = NO;
    if (@available(macOS 10.13, *)) {
        metalLayer.displaySyncEnabled = YES;
    }
    childView.layer = metalLayer;
    childView.wantsLayer = YES;

    auto* parentView = reinterpret_cast<NSView*>(parent);
    [parentView addSubview:childView];

    // Now that the view is in a window, match the layer's point<->pixel scale to
    // the backing scale so the drawable is presented at the correct on-screen size.
    CGFloat const scale = childView.window ? childView.window.backingScaleFactor : 2.0;
    metalLayer.contentsScale = scale;
    metalLayer.drawableSize = CGSizeMake(width * scale, height * scale);

    return childView;
}

void* OSUtils::MTLGetLayer(void* view)
{
    return reinterpret_cast<NSView*>(view).layer;
}

void OSUtils::MTLDeleteView(void* view)
{
    auto* viewToRemove = reinterpret_cast<NSView*>(view);
    [viewToRemove removeFromSuperview];
    [viewToRemove release];
}

void OSUtils::MTLSetVisible(void* view, bool shouldBeVisible)
{
    auto* viewToShow = reinterpret_cast<NSView*>(view);
    
    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    [viewToShow setHidden:!shouldBeVisible];
    [CATransaction commit];
}


#endif

#if JUCE_IOS
#import <UIKit/UIKit.h>

void OSUtils::MTLSetVisible(void* view, bool shouldBeVisible)
{
    auto* viewToShow = reinterpret_cast<UIView*>(view);
    [viewToShow setHidden:!shouldBeVisible];
}


OSUtils::KeyboardLayout OSUtils::getKeyboardLayout()
{
    // This is only for keyboard shortcuts, so it doens't really matter much on iOS
    return QWERTY;
}

extern "C"
{
    void pd_error(const void *object, const char *fmt, ...);
}

juce::BorderSize<int> OSUtils::getSafeAreaInsets()
{    
    UIWindow* window = [[UIApplication sharedApplication] keyWindow];
    if (@available(iOS 11.0, *)) {
        UIEdgeInsets insets = window.safeAreaInsets;
        return juce::BorderSize<int>(insets.top + (isIPad() ? 18 : 0), insets.left, insets.bottom  - std::max<int>(0, insets.bottom - (isIPad() ? 20 : 0)), insets.right);
    }
    
    // Fallback for older iOS versions or devices without safeAreaInsets
    return juce::BorderSize<int>();
}

bool OSUtils::isIPad()
{
    return [UIDevice currentDevice].userInterfaceIdiom == UIUserInterfaceIdiomPad;
}

// Files the user picked outside our container (iCloud Drive, other apps) can't even be stat'ed without this.
// Access stays on for the rest of the session: Pd opens the patch, its abstractions and later saves by path.
void OSUtils::startAccessingSecurityScopedURL(juce::URL const& url)
{
    static NSMutableDictionary<NSString*, NSURL*>* accessedURLs = [[NSMutableDictionary alloc] init];

    auto const bookmark = url.getBookmarkData();
    if (bookmark.isEmpty())
        return;

    juce::MemoryOutputStream decoded;
    if (!juce::Base64::convertFromBase64(decoded, bookmark))
        return;

    BOOL isStale = NO;
    NSURL* resolved = [NSURL URLByResolvingBookmarkData:[NSData dataWithBytes:decoded.getData() length:decoded.getDataSize()]
                                                options:0
                                          relativeToURL:nil
                                    bookmarkDataIsStale:&isStale
                                                  error:nil];
    if (!resolved || accessedURLs[resolved.path])
        return;

    if ([resolved startAccessingSecurityScopedResource])
        accessedURLs[resolved.path] = resolved;
}

void OSUtils::showiOSNativeMenu(juce::ComponentPeer* peer, juce::String const& title, SmallArray<TouchPopupMenuItem> const& items, SmallArray<SmallArray<TouchPopupMenuItem>> const& sub, juce::Point<int> screenPosition)
{
    static std::function<void(UIViewController*, UIView*, juce::ComponentPeer*, NSString*, SmallArray<TouchPopupMenuItem>, SmallArray<SmallArray<TouchPopupMenuItem>>, juce::Point<int>)> presentMenu;
    
    presentMenu = [](UIViewController* viewController, UIView* view, juce::ComponentPeer* peer,
                                                 NSString* title,
                                                 SmallArray<TouchPopupMenuItem> items,
                                                 SmallArray<SmallArray<TouchPopupMenuItem>> subMenus, juce::Point<int> pos)
     {
         UIAlertController* alertController = [UIAlertController alertControllerWithTitle:title
                                                                                  message:nil
                                                                           preferredStyle:UIAlertControllerStyleActionSheet];
         for (auto item : items)
         {
             auto* nsTitle = (NSString* _Nonnull)[NSString stringWithUTF8String:item.title.toUTF8()];

             if (item.subMenuIndex >= 0)
             {
                 auto subItems = subMenus[item.subMenuIndex];
                 UIAlertAction* action = [UIAlertAction actionWithTitle:nsTitle
                                                                  style:UIAlertActionStyleDefault
                                                                handler:^(UIAlertAction*) {
                     presentMenu(viewController, view, peer, nsTitle, subItems, subMenus, pos);
                 }];
                 action.enabled = item.active;
                 [action setValue:[nsTitle stringByAppendingString:@"  ›"] forKey:@"title"];
                 [alertController addAction:action];
             }
             else
             {
                 UIAlertAction* action = [UIAlertAction actionWithTitle:nsTitle
                                                                  style:UIAlertActionStyleDefault
                                                                handler:^(UIAlertAction*) {
                     if (item.callback)
                         item.callback();
                 }];
                 action.enabled = item.active;
                 [alertController addAction:action];
             }
         }
         UIAlertAction* cancelAction = [UIAlertAction actionWithTitle:@"Cancel"
                                                                style:UIAlertActionStyleCancel
                                                              handler:nil];
         [alertController addAction:cancelAction];

         if (OSUtils::isIPad())
         {
             alertController.preferredContentSize = view.frame.size;
             if (auto* popoverController = alertController.popoverPresentationController)
             {
                 popoverController.sourceView = view;
                 popoverController.sourceRect = CGRectMake(pos.x, pos.y + 5.f, 20.0f, 5.0f);
                 popoverController.canOverlapSourceViewRect = YES;
             }
         }

         [viewController presentViewController:alertController animated:YES completion:nil];
     };
    
    auto* view = (UIView<CALayerDelegate>*)peer->getNativeHandle();
    UIViewController* viewController = nil;
    UIResponder* responder = view;
    while (responder) {
        if ([responder isKindOfClass:[UIViewController class]]) {
            viewController = (UIViewController*)responder;
            break;
        }
        responder = [responder nextResponder];
    }

    auto* nsTitle = (NSString* _Nonnull)[NSString stringWithUTF8String:title.toUTF8()];
    
    auto globalScale = juce::Desktop::getInstance().getGlobalScaleFactor();
    if (viewController)
        presentMenu(viewController, view, peer, nsTitle, items, sub, screenPosition * globalScale);
}

static IMP originalSceneWillConnect = nullptr;
static void (*openURLCallback)(juce::URL const&) = nullptr;

static void openURLContexts(NSSet<UIOpenURLContext*>* contexts)
{
    for (UIOpenURLContext* context in contexts)
    {
        NSURL* url = context.URL;
        if (!url.isFileURL)
            continue;

        [url startAccessingSecurityScopedResource];

        // The bookmark lets us access the file again after a restart, when it's opened from the recents
        juce::URL fileURL(juce::File(juce::String::fromUTF8(url.path.UTF8String)));
        if (NSData* bookmark = [url bookmarkDataWithOptions:0 includingResourceValuesForKeys:nil relativeToURL:nil error:nil])
            fileURL.setBookmarkData(juce::Base64::toBase64(bookmark.bytes, bookmark.length));

        juce::MessageManager::callAsync([fileURL] { openURLCallback(fileURL); });
    }
}

// Called when a file is opened while the app is running
static void sceneOpenURLContexts(id self, SEL selector, UIScene* scene, NSSet<UIOpenURLContext*>* contexts)
{
    openURLContexts(contexts);
}

// When opening a file launches the app, the file is only passed in here
static void sceneWillConnect(id self, SEL selector, UIScene* scene, UISceneSession* session, UISceneConnectionOptions* options)
{
    reinterpret_cast<void (*)(id, SEL, UIScene*, UISceneSession*, UISceneConnectionOptions*)>(originalSceneWillConnect)(self, selector, scene, session, options);
    openURLContexts(options.URLContexts);
}

// Adds file opening to JUCE's scene delegate, which doesn't support it
bool OSUtils::addOpenURLMethodToDelegate(void (*callback)(juce::URL const&))
{
    openURLCallback = callback;

    Class delegateClass = objc_getClass("JuceAppSceneDelegate");
    Method willConnect = class_getInstanceMethod(delegateClass, @selector(scene:willConnectToSession:options:));
    if (!willConnect)
        return false;

    originalSceneWillConnect = method_setImplementation(willConnect, (IMP)sceneWillConnect);
    return class_addMethod(delegateClass, @selector(scene:openURLContexts:), (IMP)sceneOpenURLContexts, "v@:@@");
}

@interface NVGMetalView : UIView

@property (nonatomic, strong) CAMetalLayer *metalLayer;

@end

@implementation NVGMetalView

+ (Class)layerClass {
    return [CAMetalLayer class];
}

- (instancetype)initWithFrame:(CGRect)frame {
    self = [super initWithFrame:frame];
    if (self) {
        [self commonInit];
    }
    return self;
}

- (instancetype)initWithCoder:(NSCoder *)aDecoder {
    self = [super initWithCoder:aDecoder];
    if (self) {
        [self commonInit];
    }
    return self;
}

// Always return NO to pass through touch events
- (BOOL)pointInside:(CGPoint)point withEvent:(UIEvent *)event {
    return NO;
}

- (void)commonInit {
    self.metalLayer = (CAMetalLayer *)self.layer;
    [self.metalLayer setPresentsWithTransaction:FALSE];
    [self.metalLayer setFramebufferOnly:FALSE];
}

@end

float OSUtils::MTLGetPixelScale(void* view) {
    return reinterpret_cast<UIView*>(view).window.screen.scale;
}

void* OSUtils::MTLCreateView(void* parent, int x, int y, int width, int height)
{
    // Create child view
    NVGMetalView *childView = [[NVGMetalView alloc] initWithFrame:CGRectMake(x, y, width, height)];
    UIView *parentView = reinterpret_cast<UIView*>(parent);
    
    // Add child view as a subview of parent view
    [parentView addSubview:childView];

    return childView;
}

void* OSUtils::MTLGetLayer(void* view)
{
    return reinterpret_cast<UIView*>(view).layer;
}

void OSUtils::MTLDeleteView(void* view)
{
    UIView *viewToRemove = reinterpret_cast<UIView*>(view);
    [viewToRemove removeFromSuperview];
    [viewToRemove release];
}

#endif



