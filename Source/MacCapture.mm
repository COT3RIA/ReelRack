// macOS capture: the screen through CoreGraphics, video files through AVFoundation.
// No JUCE headers here (Cocoa and JUCE both define names that clash).
#import <Cocoa/Cocoa.h>
#import <AVFoundation/AVFoundation.h>
#import <CoreMedia/CoreMedia.h>
#import <CoreVideo/CoreVideo.h>
#include <dlfcn.h>
#include <cstring>
#include "Capture.h"

namespace cap
{
// CGDisplayCreateImageForRect is deprecated (and hidden by newer SDKs) but still works at runtime,
// so it is looked up by name instead of being linked.
typedef CGImageRef (*GrabRectFn) (CGDirectDisplayID, CGRect);

struct Screen::Impl
{
    CGColorSpaceRef colours = nullptr;
    CGContextRef context = nullptr;
    std::vector<uint8_t> buffer;
    int w = 0, h = 0;
    GrabRectFn grabRect = nullptr;
    bool asked = false, allowed = true;
    int frames = 0;

    void release()
    {
        if (context != nullptr) { CGContextRelease (context); context = nullptr; }
        if (colours != nullptr) { CGColorSpaceRelease (colours); colours = nullptr; }
    }
};

Screen::Screen() : impl (new Impl()) {}
Screen::~Screen() { impl->release(); }
bool Screen::permitted() const { return impl->allowed; }

const uint8_t* Screen::grab (int width, int height, bool fill, double ax, double ay, double aw, double ah)
{
    @autoreleasepool
    {
        auto& s = *impl;

        if (s.grabRect == nullptr)
        {
            s.grabRect = (GrabRectFn) dlsym (RTLD_DEFAULT, "CGDisplayCreateImageForRect");
            if (s.grabRect == nullptr) return nullptr;
        }

        // without the permission macOS only gives the wallpaper, so ask once and keep checking now and then
        if (! s.asked)
        {
            s.asked = true;
            if (! CGPreflightScreenCaptureAccess()) CGRequestScreenCaptureAccess();
        }
        if (s.frames++ % 60 == 0) s.allowed = CGPreflightScreenCaptureAccess();

        if (s.w != width || s.h != height || s.context == nullptr)
        {
            s.release();
            s.buffer.assign ((size_t) width * (size_t) height * 4, 0);
            s.colours = CGColorSpaceCreateWithName (kCGColorSpaceSRGB);
            // premultiplied first + 32-bit little endian = BGRA in memory, rows top-down
            s.context = CGBitmapContextCreate (s.buffer.data(), (size_t) width, (size_t) height, 8, (size_t) width * 4,
                                               s.colours, (CGBitmapInfo) ((uint32_t) kCGImageAlphaPremultipliedFirst
                                                                          | (uint32_t) kCGBitmapByteOrder32Little));
            if (s.context == nullptr) { s.release(); return nullptr; }
            s.w = width;
            s.h = height;
        }

        const CGDirectDisplayID display = CGMainDisplayID();
        const CGRect bounds = CGDisplayBounds (display);
        const int fullW = (int) bounds.size.width, fullH = (int) bounds.size.height;
        const int left = (int) (ax * fullW), top = (int) (ay * fullH);
        int sw = (int) (aw * fullW), sh = (int) (ah * fullH);
        if (sw < 2 || sh < 2 || left < 0 || top < 0 || left > fullW - sw || top > fullH - sh) return nullptr;
        int sx = 0, sy = 0, cw = sw, ch = sh, dx = 0, dy = 0, dw = width, dh = height;

        if (fill)
        {
            if ((long long) sw * height > (long long) sh * width) { cw = sh * width / height; sx = (sw - cw) / 2; }
            else                                                  { ch = sw * height / width; sy = (sh - ch) / 2; }
        }
        else
        {
            if ((long long) sw * height > (long long) sh * width) { dh = width * sh / sw; dy = (height - dh) / 2; }
            else                                                  { dw = height * sw / sh; dx = (width - dw) / 2; }
        }
        if (cw < 1 || ch < 1 || dw < 1 || dh < 1) return nullptr;

        const CGRect source = CGRectMake (bounds.origin.x + left + sx, bounds.origin.y + top + sy, cw, ch);
        CGImageRef image = s.grabRect (display, source);
        if (image == nullptr) return nullptr;

        CGContextSetRGBFillColor (s.context, 0, 0, 0, 1);
        CGContextFillRect (s.context, CGRectMake (0, 0, width, height));
        CGContextSetInterpolationQuality (s.context, kCGInterpolationHigh);
        // the bitmap context has its origin at the bottom left, so flip the target rectangle
        CGContextDrawImage (s.context, CGRectMake (dx, height - dy - dh, dw, dh), image);
        CGImageRelease (image);

        // the screenshot has no mouse pointer, so draw it into the frame
        @try
        {
            NSCursor* cursor = [NSCursor currentSystemCursor];
            NSImage* picture = cursor.image;
            CGEventRef event = CGEventCreate (nullptr);
            if (picture != nil && event != nullptr)
            {
                const CGPoint mouse = CGEventGetLocation (event); // top-left origin, like the capture area
                const NSPoint hot = cursor.hotSpot;
                const double scale = (double) dw / (double) cw;
                const double x = dx + (mouse.x - hot.x - (left + sx)) * scale;
                const double y = dy + (mouse.y - hot.y - (top + sy)) * scale;
                const double cwid = picture.size.width * scale, chei = picture.size.height * scale;
                NSRect rect = NSMakeRect (0, 0, picture.size.width, picture.size.height);
                CGImageRef cursorImage = [picture CGImageForProposedRect: &rect context: nil hints: nil];
                if (cursorImage != nullptr)
                    CGContextDrawImage (s.context, CGRectMake (x, height - (y + chei), cwid, chei), cursorImage);
            }
            if (event != nullptr) CFRelease (event);
        }
        @catch (NSException*) {}

        return s.buffer.data();
    }
}

struct Video::Impl
{
    std::string path;
    AVAsset* asset = nil;
    AVAssetReader* reader = nil;
    AVAssetReaderOutput* output = nil;
    bool ok = false;
    double loopStart = 0.0, position = -1.0;

    // creates a fresh reader that starts at the beginning of the file (used again to loop)
    bool open()
    {
        @autoreleasepool
        {
            reader = nil;
            output = nil;
            if (asset == nil)
            {
                NSString* text = [NSString stringWithUTF8String: path.c_str()];
                if (text == nil) return false;
                asset = [AVURLAsset URLAssetWithURL: [NSURL fileURLWithPath: text] options: nil];
            }
            NSArray<AVAssetTrack*>* tracks = [asset tracksWithMediaType: AVMediaTypeVideo];
            if (tracks.count == 0) return false;

            NSDictionary* settings = @{ (id) kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_32BGRA) };
            // the composition applies the rotation of phone videos
            AVAssetReaderVideoCompositionOutput* out =
                [AVAssetReaderVideoCompositionOutput assetReaderVideoCompositionOutputWithVideoTracks: tracks videoSettings: settings];
            out.videoComposition = [AVVideoComposition videoCompositionWithPropertiesOfAsset: asset];

            NSError* error = nil;
            AVAssetReader* r = [[AVAssetReader alloc] initWithAsset: asset error: &error];
            if (r == nil || ! [r canAddOutput: out]) return false;
            [r addOutput: out];
            if (! [r startReading]) return false;
            reader = r;
            output = out;
            return true;
        }
    }
};

Video::Video (const std::string& path) : impl (new Impl())
{
    impl->path = path;
    impl->ok = ! path.empty() && impl->open();
}

Video::~Video()
{
    if (impl->reader != nil) [impl->reader cancelReading];
    impl->reader = nil;
    impl->output = nil;
    impl->asset = nil;
}

bool Video::read (double seconds, std::vector<uint8_t>& pixels, int& width, int& height)
{
    auto& v = *impl;
    if (! v.ok || v.position >= seconds - v.loopStart) return false;

    @autoreleasepool
    {
        CMSampleBufferRef sample = nullptr;

        // skip a few frames if we are behind
        for (int i = 0; i < 4 && v.position < seconds - v.loopStart; ++i)
        {
            CMSampleBufferRef next = [v.output copyNextSampleBuffer];
            if (next == nullptr)
            {
                // end of the file: start again from the beginning
                if (v.reader != nil) [v.reader cancelReading];
                if (! v.open()) { v.ok = false; break; }
                v.loopStart = seconds;
                v.position = -1.0;
                break;
            }
            if (sample != nullptr) CFRelease (sample);
            sample = next;
            v.position = CMTimeGetSeconds (CMSampleBufferGetPresentationTimeStamp (next));
        }

        if (sample == nullptr) return false;

        bool good = false;
        CVImageBufferRef buffer = CMSampleBufferGetImageBuffer (sample);
        if (buffer != nullptr && CVPixelBufferLockBaseAddress (buffer, kCVPixelBufferLock_ReadOnly) == kCVReturnSuccess)
        {
            const size_t w = CVPixelBufferGetWidth (buffer), h = CVPixelBufferGetHeight (buffer);
            const size_t step = CVPixelBufferGetBytesPerRow (buffer);
            const auto* data = static_cast<const uint8_t*> (CVPixelBufferGetBaseAddress (buffer));
            if (data != nullptr && w > 0 && h > 0 && step >= w * 4)
            {
                pixels.resize (w * 4 * h);
                for (size_t y = 0; y < h; ++y)
                    std::memcpy (pixels.data() + w * 4 * y, data + step * y, w * 4);
                width = (int) w;
                height = (int) h;
                good = true;
            }
            CVPixelBufferUnlockBaseAddress (buffer, kCVPixelBufferLock_ReadOnly);
        }
        CFRelease (sample);
        return good;
    }
}
}
