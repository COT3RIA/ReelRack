#pragma once
// Platform capture code (Windows: GDI + Media Foundation, macOS: CoreGraphics + AVFoundation).
// Kept apart from JUCE to avoid name clashes with windows.h / Cocoa.
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace cap
{
    // Part of the primary screen (fractions 0..1) scaled into a top-down BGRA buffer of width x height
    class Screen
    {
    public:
        Screen();
        ~Screen();
        const uint8_t* grab (int width, int height, bool fill, double ax, double ay, double aw, double ah);
        // false on macOS while the host app has no "Screen Recording" permission (Windows: always true)
        bool permitted() const;
    private:
        struct Impl;
        std::unique_ptr<Impl> impl;
    };

    // Looping video file decoder. Create and use on one thread. The path is UTF-8.
    class Video
    {
    public:
        explicit Video (const std::string& path);
        ~Video();
        // true if a new frame was decoded; pixels are top-down BGRA
        bool read (double seconds, std::vector<uint8_t>& pixels, int& width, int& height);
    private:
        struct Impl;
        std::unique_ptr<Impl> impl;
    };
}
