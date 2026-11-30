#include "Dds.h"

#include <DirectXTex.h>

#include <algorithm>
#include <cstring>
#include <format>

namespace
{
    struct Image
    {
        std::uint32_t w = 0, h = 0;
        std::vector<std::uint8_t> rgba;  // w * h * 4
    };

    std::uint32_t U32(const std::uint8_t* p) { return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) | (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24); }
    std::uint16_t U16(const std::uint8_t* p) { return static_cast<std::uint16_t>(p[0] | (p[1] << 8)); }

    void Color565(std::uint16_t c, std::uint8_t out[3])
    {
        out[0] = static_cast<std::uint8_t>(((c >> 11) & 31) * 255 / 31);
        out[1] = static_cast<std::uint8_t>(((c >> 5) & 63) * 255 / 63);
        out[2] = static_cast<std::uint8_t>((c & 31) * 255 / 31);
    }

    // BC1 colour block (8 bytes) -> 16 RGBA; `alphaBit` = BC1 rules (3-colour mode gives transparent black)
    void ColorBlock(const std::uint8_t* b, std::uint8_t px[16][4], bool bc1)
    {
        const std::uint16_t c0 = U16(b), c1 = U16(b + 2);
        std::uint8_t pal[4][4];
        Color565(c0, pal[0]);
        Color565(c1, pal[1]);
        pal[0][3] = pal[1][3] = 255;
        if (c0 > c1 || !bc1) {
            for (int k = 0; k < 3; ++k) {
                pal[2][k] = static_cast<std::uint8_t>((2 * pal[0][k] + pal[1][k]) / 3);
                pal[3][k] = static_cast<std::uint8_t>((pal[0][k] + 2 * pal[1][k]) / 3);
            }
            pal[2][3] = pal[3][3] = 255;
        } else {
            for (int k = 0; k < 3; ++k) pal[2][k] = static_cast<std::uint8_t>((pal[0][k] + pal[1][k]) / 2);
            pal[2][3] = 255;
            pal[3][0] = pal[3][1] = pal[3][2] = pal[3][3] = 0;
        }
        const std::uint32_t idx = U32(b + 4);
        for (int i = 0; i < 16; ++i) std::memcpy(px[i], pal[(idx >> (2 * i)) & 3], 4);
    }

    // BC3/BC4 alpha block (8 bytes) -> 16 values
    void AlphaBlock(const std::uint8_t* b, std::uint8_t out[16])
    {
        const int a0 = b[0], a1 = b[1];
        int pal[8];
        pal[0] = a0;
        pal[1] = a1;
        if (a0 > a1) {
            for (int i = 1; i < 7; ++i) pal[i + 1] = ((7 - i) * a0 + i * a1) / 7;
        } else {
            for (int i = 1; i < 5; ++i) pal[i + 1] = ((5 - i) * a0 + i * a1) / 5;
            pal[6] = 0;
            pal[7] = 255;
        }
        std::uint64_t bits = 0;
        for (int i = 0; i < 6; ++i) bits |= static_cast<std::uint64_t>(b[2 + i]) << (8 * i);
        for (int i = 0; i < 16; ++i) out[i] = static_cast<std::uint8_t>(pal[(bits >> (3 * i)) & 7]);
    }

    enum class Kind { BC1, BC2, BC3, BC4, BC5, Masks, RGBA8, BGRA8, R8, A8, Unsupported };

    bool DecodeBlocks(const std::uint8_t* data, std::size_t bytes, Kind kind, Image& img)
    {
        const std::uint32_t bw = (img.w + 3) / 4, bh = (img.h + 3) / 4;
        const std::size_t blockBytes = kind == Kind::BC1 || kind == Kind::BC4 ? 8 : 16;
        if (bytes < static_cast<std::size_t>(bw) * bh * blockBytes) return false;
        img.rgba.assign(static_cast<std::size_t>(img.w) * img.h * 4, 0);
        std::uint8_t px[16][4];
        std::uint8_t a[16];
        std::uint8_t g[16];
        for (std::uint32_t by = 0; by < bh; ++by) {
            for (std::uint32_t bx = 0; bx < bw; ++bx) {
                const std::uint8_t* b = data + (static_cast<std::size_t>(by) * bw + bx) * blockBytes;
                switch (kind) {
                case Kind::BC1:
                    ColorBlock(b, px, true);
                    break;
                case Kind::BC2:
                    ColorBlock(b + 8, px, false);
                    for (int i = 0; i < 16; ++i) px[i][3] = static_cast<std::uint8_t>(((b[i / 2] >> (4 * (i & 1))) & 15) * 17);
                    break;
                case Kind::BC3:
                    ColorBlock(b + 8, px, false);
                    AlphaBlock(b, a);
                    for (int i = 0; i < 16; ++i) px[i][3] = a[i];
                    break;
                case Kind::BC4:
                    AlphaBlock(b, a);
                    for (int i = 0; i < 16; ++i) px[i][0] = px[i][1] = px[i][2] = a[i], px[i][3] = 255;
                    break;
                case Kind::BC5:
                    AlphaBlock(b, a);
                    AlphaBlock(b + 8, g);
                    for (int i = 0; i < 16; ++i) px[i][0] = a[i], px[i][1] = g[i], px[i][2] = 0, px[i][3] = 255;
                    break;
                default:
                    return false;
                }
                for (int i = 0; i < 16; ++i) {
                    const std::uint32_t x = bx * 4 + static_cast<std::uint32_t>(i % 4), y = by * 4 + static_cast<std::uint32_t>(i / 4);
                    if (x < img.w && y < img.h) std::memcpy(&img.rgba[(static_cast<std::size_t>(y) * img.w + x) * 4], px[i], 4);
                }
            }
        }
        return true;
    }

    int Shift(std::uint32_t mask)
    {
        if (!mask) return -1;
        int s = 0;
        while (!(mask & 1)) mask >>= 1, ++s;
        return s;
    }

    std::uint8_t Channel(std::uint32_t v, std::uint32_t mask)
    {
        if (!mask) return 0;
        const int s = Shift(mask);
        const std::uint32_t m = mask >> s;
        return static_cast<std::uint8_t>(((v >> s) & m) * 255 / m);
    }

    void MaskFromImage(const Image& img, std::uint32_t size, std::vector<float>& mask, std::string& info)
    {
        const std::size_t count = static_cast<std::size_t>(img.w) * img.h;
        // alpha or colour?
        int aLo = 255, aHi = 0, cLo = 255, cHi = 0;
        for (std::size_t i = 0; i < count; i += 7) {
            const std::uint8_t* p = &img.rgba[i * 4];
            const int c = std::max({ p[0], p[1], p[2] });
            aLo = std::min<int>(aLo, p[3]), aHi = std::max<int>(aHi, p[3]);
            cLo = std::min(cLo, c), cHi = std::max(cHi, c);
        }
        const bool useAlpha = (aHi - aLo) > (cHi - cLo);
        mask.assign(static_cast<std::size_t>(size) * size, 0.0f);
        for (std::uint32_t y = 0; y < size; ++y) {
            const float fy = (static_cast<float>(y) + 0.5f) * static_cast<float>(img.h) / static_cast<float>(size) - 0.5f;
            const int y0 = std::clamp(static_cast<int>(fy), 0, static_cast<int>(img.h) - 1), y1 = std::min(y0 + 1, static_cast<int>(img.h) - 1);
            const float ty = std::clamp(fy - static_cast<float>(y0), 0.0f, 1.0f);
            for (std::uint32_t x = 0; x < size; ++x) {
                const float fx = (static_cast<float>(x) + 0.5f) * static_cast<float>(img.w) / static_cast<float>(size) - 0.5f;
                const int x0 = std::clamp(static_cast<int>(fx), 0, static_cast<int>(img.w) - 1), x1 = std::min(x0 + 1, static_cast<int>(img.w) - 1);
                const float tx = std::clamp(fx - static_cast<float>(x0), 0.0f, 1.0f);
                auto v = [&](int xx, int yy) {
                    const std::uint8_t* p = &img.rgba[(static_cast<std::size_t>(yy) * img.w + static_cast<std::size_t>(xx)) * 4];
                    return (useAlpha ? p[3] : std::max({ p[0], p[1], p[2] })) / 255.0f;
                };
                const float top = v(x0, y0) * (1 - tx) + v(x1, y0) * tx;
                const float bottom = v(x0, y1) * (1 - tx) + v(x1, y1) * tx;
                mask[static_cast<std::size_t>(y) * size + x] = top * (1 - ty) + bottom * ty;
            }
        }
        info = useAlpha ? "mask from alpha" : "mask from colour";
    }
}

namespace Lustre::Dds
{
    bool DecodeOwn(const std::vector<std::uint8_t>& file, std::uint32_t size, std::vector<float>& mask, std::string& info);

    // DirectXTex reads every DDS format (BC7 too); the own decoder below is the fallback.
    bool DecodeMask(const std::vector<std::uint8_t>& file, std::uint32_t size, std::vector<float>& mask, std::string& info)
    {
        DirectX::TexMetadata meta{};
        DirectX::ScratchImage loaded;
        if (SUCCEEDED(DirectX::LoadFromDDSMemory(file.data(), file.size(), DirectX::DDS_FLAGS_NONE, &meta, loaded))) {
            const DirectX::Image* top = loaded.GetImage(0, 0, 0);
            DirectX::ScratchImage rgba;
            HRESULT hr = E_FAIL;
            if (top) {
                if (DirectX::IsCompressed(top->format)) hr = DirectX::Decompress(*top, DXGI_FORMAT_R8G8B8A8_UNORM, rgba);
                else if (top->format == DXGI_FORMAT_R8G8B8A8_UNORM) hr = rgba.InitializeFromImage(*top);
                else hr = DirectX::Convert(*top, DXGI_FORMAT_R8G8B8A8_UNORM, DirectX::TEX_FILTER_DEFAULT, DirectX::TEX_THRESHOLD_DEFAULT, rgba);
            }
            const DirectX::Image* img = SUCCEEDED(hr) ? rgba.GetImage(0, 0, 0) : nullptr;
            if (img && img->width > 0 && img->height > 0) {
                Image im;
                im.w = static_cast<std::uint32_t>(img->width);
                im.h = static_cast<std::uint32_t>(img->height);
                im.rgba.resize(static_cast<std::size_t>(im.w) * im.h * 4);
                for (std::uint32_t y = 0; y < im.h; ++y) std::memcpy(&im.rgba[static_cast<std::size_t>(y) * im.w * 4], img->pixels + y * img->rowPitch, static_cast<std::size_t>(im.w) * 4);
                MaskFromImage(im, size, mask, info);
                info = std::format("DXGI {} {}x{} (DirectXTex), {}", static_cast<int>(meta.format), im.w, im.h, info);
                return true;
            }
        }
        return DecodeOwn(file, size, mask, info);
    }

    bool DecodeOwn(const std::vector<std::uint8_t>& file, std::uint32_t size, std::vector<float>& mask, std::string& info)
    {
        if (file.size() < 128 || std::memcmp(file.data(), "DDS ", 4) != 0) {
            info = "not a DDS file";
            return false;
        }
        const std::uint8_t* h = file.data() + 4;  // DDS_HEADER
        Image img;
        img.h = U32(h + 8);
        img.w = U32(h + 12);
        const std::uint32_t pfFlags = U32(h + 76), fourCC = U32(h + 80), bits = U32(h + 84);
        const std::uint32_t rMask = U32(h + 88), gMask = U32(h + 92), bMask = U32(h + 96), aMask = U32(h + 100);
        std::size_t offset = 128;
        Kind kind = Kind::Unsupported;
        auto cc = [](const char* s) { return static_cast<std::uint32_t>(s[0]) | (static_cast<std::uint32_t>(s[1]) << 8) | (static_cast<std::uint32_t>(s[2]) << 16) | (static_cast<std::uint32_t>(s[3]) << 24); };
        std::string format;
        if (pfFlags & 0x4) {  // DDPF_FOURCC
            if (fourCC == cc("DXT1")) kind = Kind::BC1, format = "BC1";
            else if (fourCC == cc("DXT2") || fourCC == cc("DXT3")) kind = Kind::BC2, format = "BC2";
            else if (fourCC == cc("DXT4") || fourCC == cc("DXT5")) kind = Kind::BC3, format = "BC3";
            else if (fourCC == cc("ATI1") || fourCC == cc("BC4U")) kind = Kind::BC4, format = "BC4";
            else if (fourCC == cc("ATI2") || fourCC == cc("BC5U")) kind = Kind::BC5, format = "BC5";
            else if (fourCC == cc("DX10")) {
                if (file.size() < 148) {
                    info = "short DX10 header";
                    return false;
                }
                const std::uint32_t dxgi = U32(file.data() + 128);
                offset = 148;
                switch (dxgi) {
                case 71: case 72: kind = Kind::BC1; break;
                case 74: case 75: kind = Kind::BC2; break;
                case 77: case 78: kind = Kind::BC3; break;
                case 80: case 81: kind = Kind::BC4; break;
                case 83: case 84: kind = Kind::BC5; break;
                case 28: case 29: kind = Kind::RGBA8; break;
                case 87: case 88: case 91: kind = Kind::BGRA8; break;
                case 61: kind = Kind::R8; break;
                case 65: kind = Kind::A8; break;
                default: break;
                }
                format = std::format("DXGI {}", dxgi);
            } else {
                format = "fourCC " + std::string(reinterpret_cast<const char*>(file.data() + 84), 4);
            }
        } else if (bits == 8 || bits == 16 || bits == 24 || bits == 32) {
            kind = Kind::Masks;
            format = std::format("{}-bit", bits);
        }
        if (kind == Kind::Unsupported || img.w == 0 || img.h == 0 || img.w > 16384 || img.h > 16384) {
            info = std::format("unsupported format ({}, {}x{})", format.empty() ? "?" : format, img.w, img.h);
            return false;
        }
        const std::uint8_t* data = file.data() + offset;
        const std::size_t bytes = file.size() - offset;
        const std::size_t count = static_cast<std::size_t>(img.w) * img.h;
        bool ok = true;
        if (kind == Kind::BC1 || kind == Kind::BC2 || kind == Kind::BC3 || kind == Kind::BC4 || kind == Kind::BC5) {
            ok = DecodeBlocks(data, bytes, kind, img);
        } else {
            const std::size_t bpp = kind == Kind::RGBA8 || kind == Kind::BGRA8 ? 4 : kind == Kind::R8 || kind == Kind::A8 ? 1 : bits / 8;
            if (bytes < count * bpp) ok = false;
            else {
                img.rgba.assign(count * 4, 0);
                for (std::size_t i = 0; i < count; ++i) {
                    const std::uint8_t* p = data + i * bpp;
                    std::uint8_t* o = &img.rgba[i * 4];
                    if (kind == Kind::RGBA8) std::memcpy(o, p, 4);
                    else if (kind == Kind::BGRA8) o[0] = p[2], o[1] = p[1], o[2] = p[0], o[3] = p[3];
                    else if (kind == Kind::R8) o[0] = o[1] = o[2] = p[0], o[3] = 255;
                    else if (kind == Kind::A8) o[0] = o[1] = o[2] = 255, o[3] = p[0];
                    else {
                        std::uint32_t v = 0;
                        for (std::size_t k = 0; k < bpp; ++k) v |= static_cast<std::uint32_t>(p[k]) << (8 * k);
                        if (pfFlags & 0x20000) o[0] = o[1] = o[2] = Channel(v, rMask), o[3] = aMask ? Channel(v, aMask) : 255;  // luminance
                        else if ((pfFlags & 0x2) && !rMask) o[0] = o[1] = o[2] = 255, o[3] = Channel(v, aMask);            // alpha only
                        else o[0] = Channel(v, rMask), o[1] = Channel(v, gMask), o[2] = Channel(v, bMask), o[3] = aMask ? Channel(v, aMask) : 255;
                    }
                }
            }
        }
        if (!ok) {
            info = std::format("file too short for {} {}x{}", format, img.w, img.h);
            return false;
        }
        MaskFromImage(img, size, mask, info);
        info = std::format("{} {}x{}, {}", format, img.w, img.h, info);
        return true;
    }
}
