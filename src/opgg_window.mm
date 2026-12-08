#import <AppKit/AppKit.h>
#import <ApplicationServices/ApplicationServices.h>
#include "opgg_window.hpp"
#include <QProcess>
#include <cmath>

namespace {
pid_t opggPid() {
    NSArray<NSRunningApplication *> *apps =
        [NSRunningApplication runningApplicationsWithBundleIdentifier:@"desktop.op.gg"];
    return apps.firstObject ? apps.firstObject.processIdentifier : 0;
}
AXUIElementRef copyOpggWindow(pid_t pid) {
    if (!pid) return nullptr;
    AXUIElementRef app = AXUIElementCreateApplication(pid);
    CFTypeRef window = nullptr;
    if (AXUIElementCopyAttributeValue(app, kAXMainWindowAttribute, &window) != kAXErrorSuccess)
        AXUIElementCopyAttributeValue(app, kAXFocusedWindowAttribute, &window);
    CFRelease(app);
    if (window && CFGetTypeID(window) == AXUIElementGetTypeID()) return (AXUIElementRef)window;
    if (window) CFRelease(window);
    return nullptr;
}
}

bool openInstalledOpgg() {
    @autoreleasepool {
        NSURL *app = [[NSWorkspace sharedWorkspace]
            URLForApplicationWithBundleIdentifier:@"desktop.op.gg"];
        if (!app) return false;
        return QProcess::startDetached("/usr/bin/open", {QString::fromUtf8(app.path.UTF8String)});
    }
}

QRect installedOpggBounds() {
    @autoreleasepool {
        const pid_t pid = opggPid();
        if (!pid) return {};
        CFArrayRef windows = CGWindowListCopyWindowInfo(
            kCGWindowListOptionOnScreenOnly | kCGWindowListExcludeDesktopElements, kCGNullWindowID);
        if (!windows) return {};
        QRect largest;
        for (NSDictionary *window in (__bridge NSArray *)windows) {
            if ([window[(__bridge NSString *)kCGWindowOwnerPID] intValue] != pid ||
                [window[(__bridge NSString *)kCGWindowLayer] intValue] != 0) continue;
            CGRect frame;
            if (!CGRectMakeWithDictionaryRepresentation(
                    (__bridge CFDictionaryRef)window[(__bridge NSString *)kCGWindowBounds], &frame) ||
                frame.size.width < 250 || frame.size.height < 160) continue;
            QRect candidate(qRound(frame.origin.x), qRound(frame.origin.y),
                            qRound(frame.size.width), qRound(frame.size.height));
            if (candidate.width() * candidate.height() > largest.width() * largest.height()) largest = candidate;
        }
        CFRelease(windows);
        return largest;
    }
}

OpggPlacement placeInstalledOpgg(const QRect &frame) {
    if (!AXIsProcessTrusted()) return OpggPlacement::PermissionNeeded;
    @autoreleasepool {
        AXUIElementRef window = copyOpggWindow(opggPid());
        if (!window) return OpggPlacement::NoWindow;
        CFTypeRef fullScreen = nullptr;
        AXUIElementCopyAttributeValue(window, CFSTR("AXFullScreen"), &fullScreen);
        const bool runningFullScreen = fullScreen == kCFBooleanTrue;
        if (fullScreen) CFRelease(fullScreen);
        if (runningFullScreen) { CFRelease(window); return OpggPlacement::CouldNotResize; }

        CGPoint point = CGPointMake(frame.x(), frame.y());
        CGSize size = CGSizeMake(frame.width(), frame.height());
        AXValueRef position = AXValueCreate(kAXValueTypeCGPoint, &point);
        AXValueRef extent = AXValueCreate(kAXValueTypeCGSize, &size);
        const auto resized = AXUIElementSetAttributeValue(window, kAXSizeAttribute, extent);
        const auto moved = resized == kAXErrorSuccess
            ? AXUIElementSetAttributeValue(window, kAXPositionAttribute, position) : kAXErrorFailure;
        CFRelease(position);
        CFRelease(extent);
        CFTypeRef actualPosition = nullptr, actualExtent = nullptr;
        CGPoint pointNow{};
        CGSize sizeNow{};
        const bool verified = moved == kAXErrorSuccess &&
            AXUIElementCopyAttributeValue(window, kAXPositionAttribute, &actualPosition) == kAXErrorSuccess &&
            AXUIElementCopyAttributeValue(window, kAXSizeAttribute, &actualExtent) == kAXErrorSuccess &&
            actualPosition && actualExtent &&
            CFGetTypeID(actualPosition) == AXValueGetTypeID() && CFGetTypeID(actualExtent) == AXValueGetTypeID() &&
            AXValueGetValue((AXValueRef)actualPosition, kAXValueTypeCGPoint, &pointNow) &&
            AXValueGetValue((AXValueRef)actualExtent, kAXValueTypeCGSize, &sizeNow) &&
            std::abs(pointNow.x - point.x) <= 8 && std::abs(pointNow.y - point.y) <= 8 &&
            std::abs(sizeNow.width - size.width) <= 8 && std::abs(sizeNow.height - size.height) <= 8;
        if (actualPosition) CFRelease(actualPosition);
        if (actualExtent) CFRelease(actualExtent);
        CFRelease(window);
        return verified ? OpggPlacement::Arranged : OpggPlacement::CouldNotResize;
    }
}

void requestOpggWindowPermission() {
    NSDictionary *opts = @{(__bridge NSString *)kAXTrustedCheckOptionPrompt: @YES};
    AXIsProcessTrustedWithOptions((__bridge CFDictionaryRef)opts);
}
