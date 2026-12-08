#pragma once
// Windows-only capture code, kept apart from JUCE to avoid name clashes with windows.h
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace win
{
    // Part of the primary screen (fractions 0..1) scaled into a top-down BGRA buffer of width x height
    class Screen
    {
    public:
        Screen();
        ~Screen();
        const uint8_t* grab (int width, int height, bool fill, double ax, double ay, double aw, double ah);
    private:
        struct Impl;
        std::unique_ptr<Impl> impl;
    };

    // Looping video file decoder (Media Foundation). Create and use on one thread.
    class Video
    {
    public:
        explicit Video (const std::wstring& path);
        ~Video();
        // true if a new frame was decoded; pixels are top-down BGRA
        bool read (double seconds, std::vector<uint8_t>& pixels, int& width, int& height);
    private:
        struct Impl;
        std::unique_ptr<Impl> impl;
    };
}
