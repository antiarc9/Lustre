#pragma once

#include <cstdint>
#include <string>
#include <vector>

// Small DDS reader for tint mask files: the top mip only, as one mask value per pixel (0..1), resampled to size x size.
// Formats: BC1, BC2, BC3, BC4, BC5 (red), uncompressed 8/16/24/32-bit (luminance, alpha, RGB, RGBA by bit masks), DX10 R8G8B8A8 / B8G8R8A8 / R8 / A8.
// Not: BC7, BC6H, float formats (returns false with a reason).
// The mask is the alpha channel when it varies more than the colour, else the brightest colour channel (tint masks are white shapes on black).
namespace Lustre::Dds
{
    bool DecodeMask(const std::vector<std::uint8_t>& file, std::uint32_t size, std::vector<float>& mask, std::string& info);
}
