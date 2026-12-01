#include "PCH.h"
#include "Dds.h"

// Lustre 1.0.1 (was Glitter): G2 flake map + G3 angle flashes + flake colour + light direction + F1 menu (see docs/design.md, docs/menu.md).
// 1.0.1 (also): flakes outside the paint shape are dropped; a layer is not updated while view, light and settings stay the same and nothing
// twinkles in time; each hair shape is logged once.
// 1.0.1: no texture set reloads: placeholders via BSShaderManager::GetTexture, only slot 7 (and a tint layer's diffuse) swapped and put back as
// the same objects (fixes a CTD with UBE head paths that do not resolve: null normal map while drawing Face [Ovl#]).
// 1.0.0: first release (same features as 0.10.1).
// 0.10.0: renamed Glitter -> Lustre (DLL, INI, menu file, F1 page Lustre/Settings, Textures\Lustre, log); Glitter.ini and Glitter_menu.ini are
// read when the Lustre files are missing.
// 0.9.0: Hair card: shine strength / tightness / colour, light wrap, edge light, back light on the player hair (hair-tint shapes).
// 0.8.1: F1 page redone: one collapsing card per paint (effect ticks on one line, only the sliders of ticked effects), "Only paints in use", global settings folded.
// 0.8.0: indoors the strongest lamp near the head is the light for the glints (ShadowSceneNode active lights); holographic flakes (a colour per
// flake in the spec map, white material colour); Metallic (an even shine in the paint colour) and Shimmer (fine dense soft sparkle) as own effects.
// 0.7.2: gloss gradient: the gloss fades in from the paint edge (Edge softness, per overlay).
// 0.7.1: gloss is its own effect (own tick, strength, tightness), separate from glitter; an overlay runs when either is on.
// 0.7.0: per overlay: Gloss (an even shine everywhere in the paint: the spec map between the flakes), its own highlight tightness, flakes on/off.
// 0.6.0: tint masks (RaceMenu makeup baked into the face skin): an own glitter layer on a free Face [Ovl#] slot, diffuse = a thin film in the
// tint colour with the tint mask as alpha (TintFilm), spec = the flake map; the shine is raised by 1 / TintFilm. Keys tint<n> (n = index in the player tint list).
// 0.5.0: per-overlay on/off, own colour and brightness; every setting on a page of SKSE Menu Framework (Lustre/Settings).
// The menu saves to Data\SKSE\Plugins\Lustre_menu.ini, which is read after Lustre.ini and wins over it.
// 0.4.0: outdoors a flake flashes when its mirror direction lies along the half vector of the camera and the sun (a real glint);
// indoors (or Light=camera) the camera counts as the light. SpecScale limit raised to 200.
// 0.3.0: the shine colour of each target overlay (material specular colour) = the paint tint RaceMenu set (Color=auto), or Color=r,g,b;
// ColorMix 0 = white flakes, 1 = full colour. Saturation lifts a pale tint.
// 0.2.0: each flake is a tiny mirror with its own random direction; it flashes when the camera looks along it (direction measured in the
// space of the bone under the overlay: head, spine, hand, foot). The time twinkle stays as a weaker extra (TimeTwinkle).
// Every overlay of the player whose diffuse path holds one of the Match words (or that is listed in Slots) gets its own specular map (slot 7):
// small flakes, each with its own phase and speed, brightness = a short flash per cycle. The map is rewritten and uploaded about 24 times a second.
// The paint overlay blends by its alpha, so the flakes only show inside the paint. Nothing is drawn by this plugin outside the engine's own shader.
//   Shift+F2: read Lustre.ini again (every flake map starts over).
//   Shift+F3: write every overlay shape of the player to the log.
//   Shift+F4: Lustre on / off.

namespace
{
    using F = RE::BSShaderProperty::EShaderPropertyFlag;
    using F8 = RE::BSShaderProperty::EShaderPropertyFlag8;
    using REX::W32::D3D11_BIND_SHADER_RESOURCE;
    using REX::W32::D3D11_SUBRESOURCE_DATA;
    using REX::W32::D3D11_TEXTURE2D_DESC;
    using REX::W32::D3D11_USAGE_DEFAULT;
    using REX::W32::ID3D11Resource;
    using REX::W32::ID3D11ShaderResourceView;
    using REX::W32::ID3D11Texture2D;

    constexpr std::array<const char*, 4> kPrefix{ "Face", "Body", "Hands", "Feet" };
    constexpr int kMaxOverlay = 30;
    constexpr int kMaxTargets = 8;
    constexpr std::uint32_t kSize = 1024;
    constexpr double kLoadTimeout = 3.0;

    // ------------------------------------------------------------------ settings
    struct OverlayCfg
    {
        int state = 0;  // -1 off, 0 by Match / Slots, 1 on
        bool ownColor = false;
        RE::NiColor color{ 1.0f, 1.0f, 1.0f };
        float bright = 1.0f;  // x SpecScale
        bool flakes = true;       // (0.7.0 key, still read; glitter on/off is the tick)
        bool glossOn = false;     // the gloss effect (separate from glitter)
        float gloss = 0.5f;       // 0..1: strength of the even shine in the whole paint (lip gloss, wet look)
        float glossPower = 80.0f; // highlight tightness of the gloss (high = small sharp highlight)
        float glossSoft = 0.5f;   // 0..1: how far in from the paint edge the gloss fades in (0 = even gloss)
        bool holo = false;        // holographic flakes: each flake its own colour
        bool metalOn = false;     // Metallic: an even shine in the paint colour
        float metal = 0.5f;
        float metalPower = 30.0f;
        bool shimmerOn = false;   // Shimmer: fine dense soft sparkle
        float shimmer = 0.5f;
    };

    struct Settings
    {
        std::map<std::string, OverlayCfg> overlays;  // "face1" -> its own settings
        std::vector<std::string> match{ "glitter", "sparkle", "shimmer" };
        std::vector<std::string> slots;  // "face2", "body3": forced, whatever the texture is
        float density = 0.03f;           // flakes per pixel of the 1024 x 1024 map
        int size = 1;                    // flake edge in pixels
        float speed = 1.0f;              // 1 = flakes flash 0.4 to 1.6 times a second
        float sharpness = 8.0f;          // higher = shorter flashes
        float base = 0.0f;               // brightness between flashes (0..1)
        float specPower = 30.0f;
        float specScale = 8.0f;
        float rate = 30.0f;              // map updates per second
        float angleCone = 6.0f;          // degrees: a flake flashes when the view is this close to its mirror direction (0 = off)
        float timeTwinkle = 0.25f;       // strength of the time twinkle (0 = only the angle flashes)
        bool stats = true;               // a timing line in the log every 10 s
        bool colorAuto = true;           // Color=auto: the paint tint
        RE::NiColor color{ 1.0f, 1.0f, 1.0f };  // Color=r,g,b (0..1 or 0..255); also used when auto finds a white tint
        float colorMix = 0.8f;
        float saturation = 1.5f;
        bool sunLight = true;            // Light=auto: the sun outdoors; Light=camera: always the camera
        bool showUsedOnly = true;        // the menu lists only paints and tints in use
        // Hair card
        bool hairOn = false;
        float hairShine = 1.0f;   // x the hair's own specular scale
        float hairTight = 1.0f;   // x the hair's own specular power
        float hairColor = 0.5f;   // 0 = white shine, 1 = shine in the hair colour
        float hairWrap = 0.0f;    // soft lighting (light wraps round the strands); needs the hair's slot 2 texture
        float hairRim = 0.0f;     // rim light on the edges; needs the slot 2 texture
        bool hairBack = false;    // back light (sun behind the head); needs the slot 7 texture
        bool hairBrows = false;   // also the eyebrows
        float tintFilm = 0.3f;           // opacity of the colour film of a tint glitter layer (its flakes need some opacity to show)
    };
    Settings g_set;
    std::atomic<bool> g_enabled = true;

    std::string Lower(std::string s)
    {
        std::ranges::transform(s, s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return s;
    }

    std::string Trim(const std::string& s)
    {
        const auto a = s.find_first_not_of(" \t\r");
        if (a == std::string::npos) return {};
        const auto b = s.find_last_not_of(" \t\r");
        return s.substr(a, b - a + 1);
    }

    std::vector<std::string> SplitList(const std::string& value)
    {
        std::vector<std::string> out;
        std::size_t from = 0;
        while (from <= value.size()) {
            auto to = value.find(',', from);
            if (to == std::string::npos) to = value.size();
            auto item = Lower(Trim(value.substr(from, to - from)));
            if (!item.empty()) out.push_back(item);
            from = to + 1;
        }
        return out;
    }

    constexpr const char* kIniPath = "Data\\SKSE\\Plugins\\Lustre.ini";
    constexpr const char* kMenuIniPath = "Data\\SKSE\\Plugins\\Lustre_menu.ini";
    constexpr const char* kOldIniPath = "Data\\SKSE\\Plugins\\Glitter.ini";          // before the rename (0.9.x)
    constexpr const char* kOldMenuIniPath = "Data\\SKSE\\Plugins\\Glitter_menu.ini";

    bool ParseColor(const std::string& value, RE::NiColor& out)
    {
        auto parts = SplitList(value);
        if (parts.size() != 3) return false;
        float c[3];
        for (int i = 0; i < 3; ++i) c[i] = std::stof(parts[static_cast<std::size_t>(i)]);
        const float m = std::max({ c[0], c[1], c[2] }) > 1.0f ? 1.0f / 255.0f : 1.0f;
        out = RE::NiColor{ c[0] * m, c[1] * m, c[2] * m };
        return true;
    }

    void ParseFile(const char* path, Settings& s)
    {
        std::ifstream in(path);
        if (!in) {
            logger::info("Settings: no {}", path);
        } else {
            logger::info("Settings: reading {}", path);
            std::string line;
            while (std::getline(in, line)) {
                const auto semi = line.find(';');
                if (semi != std::string::npos) line.erase(semi);
                const auto eq = line.find('=');
                if (eq == std::string::npos) continue;
                const auto key = Lower(Trim(line.substr(0, eq)));
                const auto value = Trim(line.substr(eq + 1));
                try {
                    if (key.starts_with("on.")) s.overlays[key.substr(3)].state = std::stoi(value) != 0 ? 1 : -1;
                    else if (key.starts_with("flakes.")) s.overlays[key.substr(7)].flakes = std::stoi(value) != 0;
                    else if (key.starts_with("glosson.")) s.overlays[key.substr(8)].glossOn = std::stoi(value) != 0;
                    else if (key.starts_with("glosssoft.")) s.overlays[key.substr(10)].glossSoft = std::clamp(std::stof(value), 0.0f, 1.0f);
                    else if (key.starts_with("holo.")) s.overlays[key.substr(5)].holo = std::stoi(value) != 0;
                    else if (key.starts_with("metalon.")) s.overlays[key.substr(8)].metalOn = std::stoi(value) != 0;
                    else if (key.starts_with("metalpower.")) s.overlays[key.substr(11)].metalPower = std::clamp(std::stof(value), 1.0f, 500.0f);
                    else if (key.starts_with("metal.")) s.overlays[key.substr(6)].metal = std::clamp(std::stof(value), 0.0f, 1.0f);
                    else if (key.starts_with("shimmeron.")) s.overlays[key.substr(10)].shimmerOn = std::stoi(value) != 0;
                    else if (key.starts_with("shimmer.")) s.overlays[key.substr(8)].shimmer = std::clamp(std::stof(value), 0.0f, 1.0f);
                    else if (key.starts_with("glosspower.")) s.overlays[key.substr(11)].glossPower = std::clamp(std::stof(value), 1.0f, 500.0f);
                    else if (key.starts_with("gloss.")) s.overlays[key.substr(6)].gloss = std::clamp(std::stof(value), 0.0f, 1.0f);
                    else if (key.starts_with("color.")) {
                        auto& o = s.overlays[key.substr(6)];
                        o.ownColor = Lower(value) != "auto" && ParseColor(value, o.color);
                    } else if (key.starts_with("bright.")) s.overlays[key.substr(7)].bright = std::clamp(std::stof(value), 0.0f, 5.0f);
                    else if (key == "match") s.match = SplitList(value);
                    else if (key == "slots") s.slots = SplitList(value);
                    else if (key == "density") s.density = std::stof(value);
                    else if (key == "size") s.size = std::stoi(value);
                    else if (key == "speed") s.speed = std::stof(value);
                    else if (key == "sharpness") s.sharpness = std::stof(value);
                    else if (key == "base") s.base = std::stof(value);
                    else if (key == "specpower") s.specPower = std::stof(value);
                    else if (key == "specscale") s.specScale = std::stof(value);
                    else if (key == "rate") s.rate = std::stof(value);
                    else if (key == "anglecone") s.angleCone = std::stof(value);
                    else if (key == "timetwinkle") s.timeTwinkle = std::stof(value);
                    else if (key == "stats") s.stats = std::stoi(value) != 0;
                    else if (key == "color") {
                        if (Lower(value) == "auto") s.colorAuto = true;
                        else if (ParseColor(value, s.color)) s.colorAuto = false;
                    } else if (key == "colormix") s.colorMix = std::stof(value);
                    else if (key == "saturation") s.saturation = std::stof(value);
                    else if (key == "light") s.sunLight = Lower(value) != "camera";
                    else if (key == "tintfilm") s.tintFilm = std::stof(value);
                    else if (key == "showusedonly") s.showUsedOnly = std::stoi(value) != 0;
                    else if (key == "hairon") s.hairOn = std::stoi(value) != 0;
                    else if (key == "hairshine") s.hairShine = std::clamp(std::stof(value), 0.0f, 4.0f);
                    else if (key == "hairtight") s.hairTight = std::clamp(std::stof(value), 0.1f, 5.0f);
                    else if (key == "haircolor") s.hairColor = std::clamp(std::stof(value), 0.0f, 1.0f);
                    else if (key == "hairwrap") s.hairWrap = std::clamp(std::stof(value), 0.0f, 1.0f);
                    else if (key == "hairrim") s.hairRim = std::clamp(std::stof(value), 0.0f, 1.0f);
                    else if (key == "hairback") s.hairBack = std::stoi(value) != 0;
                    else if (key == "hairbrows") s.hairBrows = std::stoi(value) != 0;
                } catch (...) {
                    logger::warn("Settings: bad value for {}: '{}'", key, value);
                }
            }
        }
    }

    void Clamp(Settings& s)
    {
        s.density = std::clamp(s.density, 0.0005f, 0.2f);
        s.size = std::clamp(s.size, 1, 4);
        s.speed = std::clamp(s.speed, 0.05f, 10.0f);
        s.sharpness = std::clamp(s.sharpness, 1.0f, 64.0f);
        s.base = std::clamp(s.base, 0.0f, 1.0f);
        s.specPower = std::clamp(s.specPower, 1.0f, 500.0f);
        s.specScale = std::clamp(s.specScale, 0.0f, 200.0f);
        s.rate = std::clamp(s.rate, 5.0f, 60.0f);
        s.angleCone = std::clamp(s.angleCone, 0.0f, 45.0f);
        s.timeTwinkle = std::clamp(s.timeTwinkle, 0.0f, 1.0f);
        s.colorMix = std::clamp(s.colorMix, 0.0f, 1.0f);
        s.saturation = std::clamp(s.saturation, 0.0f, 4.0f);
        s.tintFilm = std::clamp(s.tintFilm, 0.02f, 1.0f);
    }

    void LoadSettings()
    {
        Settings s;
        const auto exists = [](const char* path) { return static_cast<bool>(std::ifstream(path)); };
        ParseFile(exists(kIniPath) ? kIniPath : kOldIniPath, s);
        ParseFile(exists(kMenuIniPath) ? kMenuIniPath : kOldMenuIniPath, s);  // the menu's saved values win (the old Glitter file until the first Save)
        Clamp(s);
        g_set = s;
        logger::info("Settings: {} match words, {} slots, density {:.4f}, size {}, speed {:.2f}, sharpness {:.1f}, base {:.2f}, specPower {:.1f}, specScale {:.2f}, rate {:.0f}, angleCone {:.1f}, timeTwinkle {:.2f}, color {} ({:.2f},{:.2f},{:.2f}) mix {:.2f} saturation {:.2f}", g_set.match.size(),
            g_set.slots.size(), g_set.density, g_set.size, g_set.speed, g_set.sharpness, g_set.base, g_set.specPower, g_set.specScale, g_set.rate, g_set.angleCone, g_set.timeTwinkle, g_set.colorAuto ? "auto" : "fixed", g_set.color.red, g_set.color.green, g_set.color.blue, g_set.colorMix, g_set.saturation);
    }

    std::string ColorText(const RE::NiColor& c)
    {
        return std::format("{},{},{}", static_cast<int>(std::lround(c.red * 255.0f)), static_cast<int>(std::lround(c.green * 255.0f)), static_cast<int>(std::lround(c.blue * 255.0f)));
    }

    bool SaveMenuIni(const Settings& s)
    {
        std::ofstream out(kMenuIniPath, std::ios::trunc);
        if (!out) {
            logger::error("Settings: could not write {}", kMenuIniPath);
            return false;
        }
        std::string match, slots;
        for (const auto& w : s.match) match += (match.empty() ? "" : ",") + w;
        for (const auto& w : s.slots) slots += (slots.empty() ? "" : ",") + w;
        out << "; Written by the Lustre page of the F1 menu. Read after Lustre.ini: these values win. Delete this file to use Lustre.ini alone.\n";
        out << "[Lustre]\n";
        out << "Match=" << match << "\nSlots=" << slots << "\n";
        out << std::format("Density={:.4f}\nSize={}\nAngleCone={:.2f}\nTimeTwinkle={:.3f}\nSpeed={:.3f}\nSharpness={:.2f}\nBase={:.3f}\n", s.density, s.size, s.angleCone, s.timeTwinkle, s.speed, s.sharpness, s.base);
        out << std::format("SpecPower={:.2f}\nSpecScale={:.2f}\nLight={}\n", s.specPower, s.specScale, s.sunLight ? "auto" : "camera");
        out << "Color=" << (s.colorAuto ? std::string("auto") : ColorText(s.color)) << "\n";
        out << std::format("ColorMix={:.3f}\nSaturation={:.3f}\nRate={:.1f}\nStats={}\nTintFilm={:.3f}\n", s.colorMix, s.saturation, s.rate, s.stats ? 1 : 0, s.tintFilm);
        out << "ShowUsedOnly=" << (s.showUsedOnly ? 1 : 0) << "\n";
        out << std::format("HairOn={}\nHairShine={:.3f}\nHairTight={:.3f}\nHairColor={:.3f}\nHairWrap={:.3f}\nHairRim={:.3f}\nHairBack={}\nHairBrows={}\n", s.hairOn ? 1 : 0, s.hairShine,
            s.hairTight, s.hairColor, s.hairWrap, s.hairRim, s.hairBack ? 1 : 0, s.hairBrows ? 1 : 0);
        for (const auto& [key, o] : s.overlays) {
            if (o.state != 0) out << "On." << key << "=" << (o.state > 0 ? 1 : 0) << "\n";
            if (o.ownColor) out << "Color." << key << "=" << ColorText(o.color) << "\n";
            if (o.bright != 1.0f) out << std::format("Bright.{}={:.3f}\n", key, o.bright);
            if (o.glossOn) out << "GlossOn." << key << "=1\n";
            if (o.glossSoft != 0.5f) out << std::format("GlossSoft.{}={:.3f}\n", key, o.glossSoft);
            if (o.holo) out << "Holo." << key << "=1\n";
            if (o.metalOn) out << "MetalOn." << key << "=1\n";
            if (o.metal != 0.5f) out << std::format("Metal.{}={:.3f}\n", key, o.metal);
            if (o.metalPower != 30.0f) out << std::format("MetalPower.{}={:.1f}\n", key, o.metalPower);
            if (o.shimmerOn) out << "ShimmerOn." << key << "=1\n";
            if (o.shimmer != 0.5f) out << std::format("Shimmer.{}={:.3f}\n", key, o.shimmer);
            if (o.gloss != 0.5f) out << std::format("Gloss.{}={:.3f}\n", key, o.gloss);
            if (o.glossPower != 80.0f) out << std::format("GlossPower.{}={:.1f}\n", key, o.glossPower);
        }
        logger::info("Settings: saved to {}", kMenuIniPath);
        return true;
    }

    // ------------------------------------------------------------------ targets
    struct Flake
    {
        std::uint32_t pos;  // pixel index of the top-left corner
        float phase;        // 0..1
        float speed;        // cycles per second at Speed = 1
        float level;        // 0.4..1 peak brightness
        float nx, ny, nz;   // mirror direction (unit), in the bone space
        float r, g, b;      // holographic colour (brightest channel 1)
    };

    enum class Phase { Loading, Running };

    struct Target
    {
        int index = 0;  // placeholder file number
        std::string label;
        std::string slotKey;  // "face1"
        std::string path;     // lower-case diffuse path
        const char* bone = "NPC Head [Head]";
        Phase phase = Phase::Loading;
        RE::NiPointer<RE::BSGeometry> shape;
        RE::NiPointer<RE::NiSourceTexture> originalSpec;
        RE::NiPointer<RE::NiSourceTexture> specPlaceholder;  // our slot 7 object (loaded with BSShaderManager::GetTexture)
        RE::NiPointer<RE::NiSourceTexture> diffPlaceholder;  // a tint layer's diffuse object
        RE::NiPointer<RE::NiSourceTexture> object;  // the placeholder's texture object (its contents are replaced)
        ID3D11Resource* objectTexture = nullptr;
        ID3D11ShaderResourceView* objectView = nullptr;
        ID3D11Texture2D* texture = nullptr;
        ID3D11ShaderResourceView* view = nullptr;
        bool swapped = false;
        // what the reload may have changed, saved before and put back after
        float origPower = 1.0f;
        float origScale = 0.0f;
        RE::NiColor origSpecColor{ 1.0f, 1.0f, 1.0f };
        RE::NiColor flakeColor{ 1.0f, 1.0f, 1.0f };
        float origAlpha = 1.0f;
        RE::NiColor origTint{};
        bool hasTint = false;
        std::vector<Flake> flakes;
        std::vector<Flake> shimmer;
        std::vector<std::uint32_t> front;  // being uploaded
        std::vector<std::uint32_t> back;   // being drawn into
        bool fresh = false;
        std::chrono::steady_clock::time_point started;
        std::uint64_t uploads = 0;
        // a tint glitter layer (tint masks): our own diffuse film on a free slot
        bool flakesOn = true;        // set each frame from the overlay's settings
        std::uint32_t glossPx = 0;   // grey level of the spec map between the flakes
        std::uint32_t filledGloss = 0xFFFFFFFFu;  // what the buffers were filled with
        float glossSoft = 0.5f;          // set each frame from the overlay's settings
        bool holo = false;
        bool shimmerOn = false;
        float shimmerLevel = 0.0f;       // 0..1 of the spec map
        bool filledShimmer = false;
        bool forceTick = true;           // the next tick must run (new flakes)
        RE::NiPoint3 lastView{};         // the view (half vector) of the last tick, bone space
        bool lastViewValid = false;
        float filledSoft = -1.0f;
        std::vector<float> paintShape;   // the paint shape (0..1, kSize^2), loaded when a gradient is first needed
        bool shapeTried = false;
        std::vector<float> edge;         // gloss gradient factor per pixel for filledSoft
        std::vector<std::uint32_t> glossBase;  // the spec map without flakes
        bool filledFlakes = true;
        bool tintLayer = false;
        RE::NiColor tintRgb{ 1.0f, 1.0f, 1.0f };
        float tintAlpha = 1.0f;
        std::vector<float> mask;  // kSize x kSize
        RE::NiPointer<RE::NiSourceTexture> originalDiffuse;
        RE::NiPointer<RE::NiSourceTexture> dObject;
        ID3D11Resource* dObjectTexture = nullptr;
        ID3D11ShaderResourceView* dObjectView = nullptr;
        ID3D11Texture2D* dTexture = nullptr;
        ID3D11ShaderResourceView* dView = nullptr;
        bool dSwapped = false;
        std::vector<std::uint32_t> dPixels;
        bool dFresh = false;
        float builtFilm = -1.0f;
        RE::NiColor builtRgb{ -1.0f, -1.0f, -1.0f };
        float builtAlpha = -1.0f;
    };

    std::vector<std::unique_ptr<Target>> g_targets;
    std::mutex g_mutex;
    std::chrono::steady_clock::time_point g_nextScan{};
    std::unordered_map<std::string, std::chrono::steady_clock::time_point> g_cooldown;  // label -> not before
    const auto g_start = std::chrono::steady_clock::now();
    auto g_lastFrame = g_start;
    double g_tickAcc = 0.0;
    bool g_settingsChanged = true;  // set when settings change; cleared after the next tick round
    bool g_lastHaveLight = false;
    RE::NiLight* g_lastLamp = nullptr;  // only compared, never used
    std::uint64_t g_statFrames = 0, g_statTicks = 0, g_statUploads = 0;
    double g_statTickMs = 0, g_statUploadMs = 0;
    std::chrono::steady_clock::time_point g_statNext{};
    std::vector<float> g_lut;  // flash shape over one cycle

    RE::BSLightingShaderMaterialBase* MaterialOf(RE::BSGeometry* geometry)
    {
        auto* lighting = geometry ? geometry->lightingShaderProp_cast() : nullptr;
        return lighting ? static_cast<RE::BSLightingShaderMaterialBase*>(lighting->GetBaseMaterial()) : nullptr;
    }

    RE::NiAVObject* Root()
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        return player && player->Is3DLoaded() ? player->Get3D(false) : nullptr;
    }

    RE::BSGeometry* Overlay(RE::NiAVObject* root, const char* prefix, int i)
    {
        auto* object = root->GetObjectByName(RE::BSFixedString(std::format("{} [Ovl{}]", prefix, i)));
        return object ? object->AsGeometry() : nullptr;
    }

    bool IsBlank(const std::string& lower)
    {
        return lower.empty() || lower.find("default.dds") != std::string::npos || lower.find("blank") != std::string::npos;
    }

    bool IsOurPlaceholder(const std::string& lower)
    {
        for (const char* folder : { "lustre", "glitter" })  // (glitter = before the rename)
            for (const char* file : { "flake_", "tint_" })
                for (const char* sep : { "\\", "/" })
                    if (lower.find(std::string(folder) + sep + file) != std::string::npos) return true;
        return false;
    }

    void BuildLut()
    {
        constexpr int n = 1024;
        g_lut.assign(n, 0.0f);
        for (int i = 0; i < n; ++i) {
            const float s = std::sin(6.2831853f * static_cast<float>(i) / n);
            g_lut[static_cast<std::size_t>(i)] = s > 0.0f ? std::pow(s, g_set.sharpness) : 0.0f;
        }
    }

    // A bright holographic hue: pink, gold, green, cyan, blue, violet (hue h in 0..1, saturation 0.6)
    void HoloColor(float h, Flake& f)
    {
        const float k[3] = { 5.0f, 3.0f, 1.0f };
        float c[3];
        for (int i = 0; i < 3; ++i) {
            const float x = std::fmod(k[i] + h * 6.0f, 6.0f);
            c[i] = 1.0f - 0.6f * std::clamp(std::min(x, 4.0f - x), 0.0f, 1.0f);
        }
        f.r = c[0];
        f.g = c[1];
        f.b = c[2];
    }

    const std::vector<float>& MaskOf(const std::string& gamePath);

    // The paint shape (alpha of the paint texture, or the tint mask), read once per target; empty if it cannot be read.
    void EnsureShape(Target& t)
    {
        if (t.shapeTried) return;
        t.shapeTried = true;
        if (t.tintLayer) t.paintShape = t.mask;
        else t.paintShape = MaskOf(t.path);
        logger::info("{}: paint shape {}", t.label, t.paintShape.empty() ? "not available (flakes everywhere, even gloss)" : "read");
    }

    // Keeps only the flakes whose pixel is inside the paint (the overlay's alpha hides the others anyway).
    std::size_t CullOutside(const Target& t, std::vector<Flake>& list)
    {
        if (t.paintShape.size() != static_cast<std::size_t>(kSize) * kSize) return list.size();
        std::erase_if(list, [&](const Flake& f) { return t.paintShape[f.pos] < 0.02f; });
        return list.size();
    }

    void MakeFlakes(Target& t)
    {
        const auto count = static_cast<std::size_t>(g_set.density * static_cast<float>(kSize) * static_cast<float>(kSize) / static_cast<float>(g_set.size * g_set.size));
        std::mt19937 rng(static_cast<std::uint32_t>(std::hash<std::string>{}(t.label)));
        std::uniform_real_distribution<float> u(0.0f, 1.0f);
        t.flakes.resize(count);
        const std::uint32_t span = kSize - static_cast<std::uint32_t>(g_set.size);
        for (auto& f : t.flakes) {
            const auto x = static_cast<std::uint32_t>(u(rng) * static_cast<float>(span));
            const auto y = static_cast<std::uint32_t>(u(rng) * static_cast<float>(span));
            f.pos = y * kSize + x;
            f.phase = u(rng);
            f.speed = 0.4f + 1.2f * u(rng);
            f.level = 0.4f + 0.6f * u(rng);
            const float z = 2.0f * u(rng) - 1.0f;  // uniform on the sphere: the result does not depend on how the bone axes lie
            const float a = 6.2831853f * u(rng);
            const float r = std::sqrt(std::max(0.0f, 1.0f - z * z));
            f.nx = r * std::cos(a);
            f.ny = r * std::sin(a);
            f.nz = z;
            HoloColor(u(rng), f);
        }
        // Shimmer: fine dense 1 px sparkle, soft and low
        t.shimmer.resize(static_cast<std::size_t>(0.12f * static_cast<float>(kSize) * static_cast<float>(kSize)));
        for (auto& f : t.shimmer) {
            f.pos = static_cast<std::uint32_t>(u(rng) * static_cast<float>(kSize - 1)) * kSize + static_cast<std::uint32_t>(u(rng) * static_cast<float>(kSize - 1));
            f.phase = u(rng);
            f.speed = 0.2f + 0.5f * u(rng);
            f.level = 0.3f + 0.7f * u(rng);
            const float z = 2.0f * u(rng) - 1.0f;
            const float a = 6.2831853f * u(rng);
            const float r = std::sqrt(std::max(0.0f, 1.0f - z * z));
            f.nx = r * std::cos(a);
            f.ny = r * std::sin(a);
            f.nz = z;
            HoloColor(u(rng), f);
        }
        const std::size_t made = t.flakes.size() + t.shimmer.size();
        EnsureShape(t);
        const std::size_t kept = CullOutside(t, t.flakes) + CullOutside(t, t.shimmer);
        if (kept != made) logger::info("{}: {} of {} flakes inside the paint", t.label, kept, made);
        t.front.assign(static_cast<std::size_t>(kSize) * kSize, 0xFF000000u);
        t.filledGloss = 0xFFFFFFFFu;  // the next tick fills the gloss level
        t.back = t.front;
        t.forceTick = true;
    }

    // The colour film of a tint layer: RGB = the tint colour, alpha = mask x tint alpha x TintFilm. Caller holds g_mutex (or the target is not running yet).
    void BuildFilm(Target& t)
    {
        const auto r = static_cast<std::uint32_t>(std::clamp(t.tintRgb.red, 0.0f, 1.0f) * 255.0f + 0.5f);
        const auto g = static_cast<std::uint32_t>(std::clamp(t.tintRgb.green, 0.0f, 1.0f) * 255.0f + 0.5f);
        const auto b = static_cast<std::uint32_t>(std::clamp(t.tintRgb.blue, 0.0f, 1.0f) * 255.0f + 0.5f);
        const float k = std::clamp(t.tintAlpha, 0.0f, 1.0f) * g_set.tintFilm;
        t.dPixels.resize(static_cast<std::size_t>(kSize) * kSize);
        for (std::size_t i = 0; i < t.dPixels.size(); ++i) {
            const float m = i < t.mask.size() ? t.mask[i] : 0.0f;
            const auto a = static_cast<std::uint32_t>(std::clamp(m * k, 0.0f, 1.0f) * 255.0f + 0.5f);
            t.dPixels[i] = (a << 24) | (b << 16) | (g << 8) | r;
        }
        t.builtFilm = g_set.tintFilm;
        t.builtRgb = t.tintRgb;
        t.builtAlpha = t.tintAlpha;
        t.dFresh = true;
    }

    // The flake colour: the paint tint (auto) or Color=, saturation lifted, mixed with white by ColorMix, then scaled so the brightest channel is 1
    // (the strength stays SpecScale's job).
    RE::NiColor FlakeColor(const RE::NiColor* tint)
    {
        RE::NiColor c = g_set.color;
        if (g_set.colorAuto && tint) {
            const float lo = std::min({ tint->red, tint->green, tint->blue });
            const float hi = std::max({ tint->red, tint->green, tint->blue });
            if (hi > 0.02f && hi - lo > 0.04f) c = *tint;  // a near-grey tint carries no colour: keep Color=
        }
        const float grey = (c.red + c.green + c.blue) / 3.0f;
        auto sat = [&](float v) { return std::max(0.0f, grey + (v - grey) * g_set.saturation); };
        c = RE::NiColor{ sat(c.red), sat(c.green), sat(c.blue) };
        const float hi = std::max({ c.red, c.green, c.blue, 1e-3f });
        c = RE::NiColor{ c.red / hi, c.green / hi, c.blue / hi };
        const float m = g_set.colorMix;
        return RE::NiColor{ 1.0f - m + m * c.red, 1.0f - m + m * c.green, 1.0f - m + m * c.blue };
    }

    // ------------------------------------------------------------------ start and stop
    // Placeholder texture objects stay alive for the whole session (the render thread may still hold one for a frame after a stop).
    std::vector<RE::NiPointer<RE::NiSourceTexture>> g_keepAlive;

    // Loads a placeholder DDS through the engine's texture cache (no texture set involved).
    RE::NiPointer<RE::NiSourceTexture> LoadPlaceholder(const std::string& path)
    {
        RE::NiPointer<RE::NiTexture> tex;
        RE::BSShaderManager::GetTexture(path.c_str(), true, tex, false);
        auto* src = tex ? netimmerse_cast<RE::NiSourceTexture*>(tex.get()) : nullptr;
        RE::NiPointer<RE::NiSourceTexture> out(src);
        if (out && std::ranges::none_of(g_keepAlive, [&](const auto& k) { return k.get() == out.get(); })) g_keepAlive.push_back(out);
        return out;
    }

    // Puts our placeholder texture objects into the overlay's material: slot 7 (specular) and, for a tint layer, the diffuse. Nothing else changes:
    // no texture set reload (a reload of paths the engine cannot resolve left null texture pointers: CTD while drawing). Poll replaces the contents.
    bool Begin(Target& t)
    {
        auto* material = MaterialOf(t.shape.get());
        auto* lighting = t.shape ? t.shape->lightingShaderProp_cast() : nullptr;
        if (!material || !lighting) return false;
        if (!material->normalTexture || !material->diffuseTexture) {
            logger::warn("{}: the overlay has no {} texture; not touched", t.label, !material->normalTexture ? "normal" : "diffuse");
            return false;
        }
        t.originalSpec = material->specularBackLightingTexture;
        t.originalDiffuse = material->diffuseTexture;
        t.origPower = material->specularPower;
        t.origScale = material->specularColorScale;
        t.origSpecColor = material->specularColor;
        t.origAlpha = lighting->QMaterialAlpha();
        const auto feature = material->GetFeature();
        t.hasTint = feature == RE::BSShaderMaterial::Feature::kFaceGenRGBTint || feature == RE::BSShaderMaterial::Feature::kHairTint;
        if (t.hasTint) t.origTint = static_cast<RE::BSLightingShaderMaterialFacegenTint*>(material)->tintColor;
        t.flakeColor = FlakeColor(t.tintLayer ? &t.tintRgb : t.hasTint ? &t.origTint : nullptr);
        logger::info("{}: flake colour ({:.2f},{:.2f},{:.2f}) from {}", t.label, t.flakeColor.red, t.flakeColor.green, t.flakeColor.blue,
            g_set.colorAuto && t.hasTint ? std::format("the paint tint ({:.2f},{:.2f},{:.2f})", t.origTint.red, t.origTint.green, t.origTint.blue) : std::string("Color="));

        const std::string specPath = std::format("textures\\Lustre\\flake_{}.dds", t.index);
        t.specPlaceholder = LoadPlaceholder(specPath);
        if (!t.specPlaceholder) {
            logger::warn("{}: could not load '{}'", t.label, specPath);
            return false;
        }
        if (t.tintLayer) {
            const std::string filmPath = std::format("textures\\Lustre\\tint_{}.dds", t.index);
            t.diffPlaceholder = LoadPlaceholder(filmPath);
            if (!t.diffPlaceholder) {
                logger::warn("{}: could not load '{}'", t.label, filmPath);
                return false;
            }
        }
        material->specularBackLightingTexture = t.specPlaceholder;
        if (t.tintLayer) material->diffuseTexture = t.diffPlaceholder;
        if (t.hasTint) static_cast<RE::BSLightingShaderMaterialFacegenTint*>(material)->tintColor = t.tintLayer ? RE::NiColor{ 1.0f, 1.0f, 1.0f } : t.origTint;
        if (t.tintLayer) lighting->SetMaterialAlpha(1.0f);
        material->specularPower = g_set.specPower;
        material->specularColorScale = g_set.specScale;
        material->specularColor = t.flakeColor;
        t.started = std::chrono::steady_clock::now();
        logger::info("{}: placeholder '{}' in the specular slot (feature {}, tint {})", t.label, specPath, static_cast<int>(feature), t.hasTint);
        return true;
    }

    ID3D11Texture2D* MakeTexture(const std::vector<std::uint32_t>& pixels, ID3D11ShaderResourceView** view)
    {
        auto* device = RE::BSGraphics::Renderer::GetDevice();
        if (!device) return nullptr;
        D3D11_TEXTURE2D_DESC desc{};
        desc.width = kSize;
        desc.height = kSize;
        desc.mipLevels = 1;
        desc.arraySize = 1;
        desc.format = REX::W32::DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.sampleDesc.count = 1;
        desc.usage = D3D11_USAGE_DEFAULT;
        desc.bindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA init{};
        init.sysMem = pixels.data();
        init.sysMemPitch = kSize * 4;
        ID3D11Texture2D* texture = nullptr;
        if (device->CreateTexture2D(&desc, &init, &texture) < 0 || !texture) return nullptr;
        if (device->CreateShaderResourceView(texture, nullptr, view) < 0 || !*view) {
            texture->Release();
            return nullptr;
        }
        return texture;
    }

    // Caller holds g_mutex. Returns false when the target should be dropped.
    bool Poll(Target& t)
    {
        auto* material = MaterialOf(t.shape.get());
        auto* spec = material ? material->specularBackLightingTexture.get() : nullptr;
        auto* diffuse = material ? material->diffuseTexture.get() : nullptr;
        if (spec != t.specPlaceholder.get() || (t.tintLayer && diffuse != t.diffPlaceholder.get())) {
            logger::info("{}: the material changed before the start (overlay refresh)", t.label);
            return false;
        }
        const bool diffuseReady = !t.tintLayer || (diffuse && diffuse->rendererTexture && diffuse->rendererTexture->resourceView);
        if (diffuseReady && spec && spec->rendererTexture && spec->rendererTexture->resourceView) {
            if (t.tintLayer) {
                BuildFilm(t);
                ID3D11ShaderResourceView* dView = nullptr;
                auto* dTexture = MakeTexture(t.dPixels, &dView);
                if (!dTexture) {
                    logger::error("{}: could not create the film texture", t.label);
                    return false;
                }
                t.dObject.reset(diffuse);
                t.dObjectTexture = diffuse->rendererTexture->texture;
                t.dObjectView = diffuse->rendererTexture->resourceView;
                diffuse->rendererTexture->texture = dTexture;
                diffuse->rendererTexture->resourceView = dView;
                t.dTexture = dTexture;
                t.dView = dView;
                t.dSwapped = true;
                t.dFresh = false;  // created with these pixels
            }
            MakeFlakes(t);
            ID3D11ShaderResourceView* view = nullptr;
            auto* texture = MakeTexture(t.front, &view);
            if (!texture) {
                logger::error("{}: could not create the flake texture", t.label);
                return false;
            }
            t.object.reset(spec);
            t.objectTexture = spec->rendererTexture->texture;
            t.objectView = spec->rendererTexture->resourceView;
            spec->rendererTexture->texture = texture;
            spec->rendererTexture->resourceView = view;
            t.texture = texture;
            t.view = view;
            t.swapped = true;
            t.phase = Phase::Running;
            logger::info("{}: flake map running ({} flakes, {}x{})", t.label, t.flakes.size(), kSize, kSize);
            return true;
        }
        if (std::chrono::duration<double>(std::chrono::steady_clock::now() - t.started).count() > kLoadTimeout) {
            logger::warn("{}: a placeholder did not load (Data\\Textures\\Lustre\\flake_{}.dds{} missing?)", t.label, t.index, t.tintLayer ? std::format(" or tint_{}.dds", t.index) : std::string());
            return false;
        }
        return true;
    }

    // Caller holds g_mutex. Puts everything back. `touch` = the shape is still part of the player's 3D.
    void Stop(Target& t, const char* why, bool touch)
    {
        if (t.swapped) {
            if (auto* renderer = t.object ? t.object->rendererTexture : nullptr) {
                renderer->texture = t.objectTexture;
                renderer->resourceView = t.objectView;
            }
        }
        if (t.dSwapped) {
            if (auto* renderer = t.dObject ? t.dObject->rendererTexture : nullptr) {
                renderer->texture = t.dObjectTexture;
                renderer->resourceView = t.dObjectView;
            }
        }
        auto* material = touch ? MaterialOf(t.shape.get()) : nullptr;
        auto* lighting = touch && t.shape ? t.shape->lightingShaderProp_cast() : nullptr;
        if (material && lighting) {
            // only our own objects are replaced: after an overlay refresh the material holds the engine's again and stays as it is
            if (t.specPlaceholder && material->specularBackLightingTexture.get() == t.specPlaceholder.get()) material->specularBackLightingTexture = t.originalSpec;
            if (t.tintLayer && t.diffPlaceholder && material->diffuseTexture.get() == t.diffPlaceholder.get()) material->diffuseTexture = t.originalDiffuse;
            if (t.hasTint) static_cast<RE::BSLightingShaderMaterialFacegenTint*>(material)->tintColor = t.origTint;
            lighting->SetMaterialAlpha(t.origAlpha);
            material->specularPower = t.origPower;
            material->specularColorScale = t.origScale;
            material->specularColor = t.origSpecColor;
        }
        if (t.view) t.view->Release();
        if (t.texture) t.texture->Release();
        if (t.dView) t.dView->Release();
        if (t.dTexture) t.dTexture->Release();
        t.dView = nullptr;
        t.dTexture = nullptr;
        t.dSwapped = false;
        logger::info("{}: stopped ({}) after {} uploads", t.label, why, t.uploads);
        t.view = nullptr;
        t.texture = nullptr;
        t.swapped = false;
    }

    void StopAll(const char* why)
    {
        std::scoped_lock lock(g_mutex);
        const bool alive = Root() != nullptr;
        for (auto& t : g_targets) Stop(*t, why, alive && t->shape && t->shape->parent);
        g_targets.clear();
    }

    // ------------------------------------------------------------------ finding overlays
    bool WantedIn(const Settings& set, const std::string& slotKey, const std::string& lowerPath)
    {
        if (auto it = set.overlays.find(slotKey); it != set.overlays.end() && it->second.state != 0) return it->second.state > 0;
        if (std::ranges::find(set.slots, slotKey) != set.slots.end()) return true;
        for (const auto& word : set.match)
            if (lowerPath.find(word) != std::string::npos) return true;
        return false;
    }

    bool GlossIn(const Settings& set, const std::string& slotKey)
    {
        const auto it = set.overlays.find(slotKey);
        return it != set.overlays.end() && (it->second.glossOn || it->second.metalOn || it->second.shimmerOn);
    }

    // the overlay runs when glitter or gloss is on
    bool Wanted(const std::string& slotKey, const std::string& lowerPath)
    {
        return WantedIn(g_set, slotKey, lowerPath) || GlossIn(g_set, slotKey);
    }

    // ------------------------------------------------------------------ tint masks
    struct TintInfo
    {
        int index = 0;
        int type = 0;
        std::string path;  // as the game stores it
        RE::NiColor rgb{ 1.0f, 1.0f, 1.0f };
        float alpha = 0.0f;
    };

    const char* TintName(int type)
    {
        static constexpr const char* kNames[] = { "Freckles", "Lips", "Cheeks", "Eyeliner", "Upper eye socket", "Lower eye socket", "Skin tone", "War paint",
            "Frown lines", "Lower cheeks", "Nose", "Chin", "Neck", "Forehead", "Dirt" };
        return type >= 0 && type < static_cast<int>(std::size(kNames)) ? kNames[type] : "Tint";
    }

    std::vector<TintInfo> TintList()
    {
        std::vector<TintInfo> out;
        auto* pc = RE::PlayerCharacter::GetSingleton();
        if (!pc) return out;
        auto& masks = pc->GetPlayerRuntimeData().tintMasks;
        auto* overlays = pc->GetPlayerRuntimeData().overlayTintMasks;  // the live values RaceMenu edits (same index), when present
        for (std::uint32_t i = 0; i < masks.size(); ++i) {
            auto* m = masks[i];
            if (!m || !m->texture || !m->texture->textureName.c_str() || !*m->texture->textureName.c_str()) continue;
            const int type = static_cast<int>(m->type.get());
            if (type == static_cast<int>(RE::TintMask::Type::kSkinTone)) continue;  // the whole face: not a makeup shape
            auto* live = overlays && i < overlays->size() ? (*overlays)[i] : nullptr;
            auto* use = live ? live : m;
            TintInfo t;
            t.index = static_cast<int>(i);
            t.type = type;
            t.path = m->texture->textureName.c_str();
            t.rgb = RE::NiColor{ use->color.red / 255.0f, use->color.green / 255.0f, use->color.blue / 255.0f };
            t.alpha = use->alpha;
            out.push_back(std::move(t));
        }
        return out;
    }

    std::unordered_map<std::string, std::vector<float>> g_maskCache;  // lower-case path -> mask (empty = could not be read)

    const std::vector<float>& MaskOf(const std::string& gamePath)
    {
        std::string lower = Lower(gamePath);
        if (auto it = g_maskCache.find(lower); it != g_maskCache.end()) return it->second;
        auto& mask = g_maskCache[lower];
        std::string path = lower.starts_with("textures\\") || lower.starts_with("textures/") ? gamePath : "textures\\" + gamePath;
        std::vector<std::uint8_t> file;
        {
            // a loose file (MO2 shows the mods' files under Data\): read it directly
            std::ifstream in("Data\\" + path, std::ios::binary);
            if (in) file.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        }
        if (file.empty()) {
            // in a BSA: the engine's resource stream, read until it gives no more
            RE::BSResourceNiBinaryStream stream(path.c_str());
            if (stream.good() && stream.stream) {
                std::vector<std::uint8_t> chunk(1 << 16);
                for (int guard = 0; guard < 4096; ++guard) {
                    std::uint64_t got = 0;
                    if (stream.stream->DoRead(chunk.data(), chunk.size(), got) != RE::BSResource::ErrorCode::kNone || got == 0) break;
                    file.insert(file.end(), chunk.begin(), chunk.begin() + static_cast<std::ptrdiff_t>(got));
                }
            }
        }
        std::string info;
        if (file.empty()) logger::warn("Tint mask '{}': could not be read", path);
        else if (!Lustre::Dds::DecodeMask(file, kSize, mask, info)) logger::warn("Tint mask '{}': {}", path, info), mask.clear();
        else {
            // tint masks are often faint (peak 0.4-0.9): scale to a peak of 1 so the flakes get the full shape; the tint alpha still applies
            const float peak = mask.empty() ? 0.0f : *std::ranges::max_element(mask);
            if (peak > 0.01f)
                for (auto& v : mask) v /= peak;
            logger::info("Tint mask '{}': {} ({} bytes), peak {:.2f} scaled to 1", path, info, file.size(), peak);
        }
        return mask;
    }

    // A Face [Ovl#] slot that draws nothing (blank in the set and in the live texture) and that no target uses. Caller holds g_mutex.
    RE::BSGeometry* FreeFaceSlot(RE::NiAVObject* root, int* number)
    {
        for (int i = kMaxOverlay - 1; i >= 0; --i) {
            auto* shape = Overlay(root, "Face", i);
            auto* material = MaterialOf(shape);
            if (!shape || !material || !material->diffuseTexture) continue;
            if (std::ranges::any_of(g_targets, [&](const auto& t) { return t->shape.get() == shape; })) continue;
            auto set = material->GetTextureSet();
            const char* setPath = set ? set->GetTexturePath(RE::BSTextureSet::Texture::kDiffuse) : nullptr;
            const std::string a = Lower(setPath ? setPath : "");
            const std::string b = Lower(material->diffuseTexture->name.c_str() ? material->diffuseTexture->name.c_str() : "");
            if ((IsBlank(a) || IsOurPlaceholder(a)) && (IsBlank(b) || IsOurPlaceholder(b))) {
                *number = i;
                return shape;
            }
        }
        return nullptr;
    }

    void ScanTints(RE::NiAVObject* root, std::chrono::steady_clock::time_point now)
    {
        for (const auto& info : TintList()) {
            if (static_cast<int>(g_targets.size()) >= kMaxTargets) return;
            const std::string key = std::format("tint{}", info.index);
            const std::string lower = Lower(info.path);
            if (!Wanted(key, lower) || info.alpha < 0.01f) continue;
            if (std::ranges::any_of(g_targets, [&](const auto& t) { return t->slotKey == key; })) continue;
            const std::string label = std::format("Tint {} ({})", info.index, TintName(info.type));
            if (auto it = g_cooldown.find(label); it != g_cooldown.end() && now < it->second) continue;
            const auto& mask = MaskOf(info.path);
            if (mask.empty()) {
                g_cooldown[label] = now + 600s;
                continue;
            }
            int number = -1;
            auto* shape = FreeFaceSlot(root, &number);
            if (!shape) {
                logger::warn("{}: no free Face [Ovl#] slot for its glitter layer", label);
                g_cooldown[label] = now + 30s;
                continue;
            }
            std::vector<bool> used(kMaxTargets, false);
            for (const auto& t : g_targets) used[static_cast<std::size_t>(t->index)] = true;
            int index = 0;
            while (index < kMaxTargets && used[static_cast<std::size_t>(index)]) ++index;
            auto t = std::make_unique<Target>();
            t->index = index;
            t->label = std::format("{} on Face [Ovl{}]", label, number);
            t->bone = "NPC Head [Head]";
            t->shape.reset(shape);
            t->slotKey = key;
            t->path = lower;
            t->tintLayer = true;
            t->tintRgb = info.rgb;
            t->tintAlpha = info.alpha;
            t->mask = mask;
            logger::info("{}: target (mask '{}', colour ({:.2f},{:.2f},{:.2f}), alpha {:.2f})", t->label, info.path, info.rgb.red, info.rgb.green, info.rgb.blue, info.alpha);
            if (!Begin(*t)) {
                g_cooldown[label] = now + 30s;
                continue;
            }
            g_targets.push_back(std::move(t));
        }
    }

    void Scan()
    {
        auto* root = Root();
        if (!root) return;
        std::scoped_lock lock(g_mutex);
        const auto now = std::chrono::steady_clock::now();
        for (const auto* prefix : kPrefix) {
            for (int i = 0; i < kMaxOverlay; ++i) {
                if (static_cast<int>(g_targets.size()) >= kMaxTargets) return;
                auto* shape = Overlay(root, prefix, i);
                auto* material = MaterialOf(shape);
                if (!shape || !material || !material->diffuseTexture) continue;
                const std::string label = std::format("{} [Ovl{}]", prefix, i);
                const bool known = std::ranges::any_of(g_targets, [&](const auto& t) { return t->shape.get() == shape; });
                if (known) continue;
                const std::string path = Lower(material->diffuseTexture->name.c_str() ? material->diffuseTexture->name.c_str() : "");
                if (IsBlank(path) || IsOurPlaceholder(path)) continue;
                const std::string slotKey = Lower(std::format("{}{}", prefix, i));
                if (!Wanted(slotKey, path)) continue;
                if (auto it = g_cooldown.find(label); it != g_cooldown.end() && now < it->second) continue;
                std::vector<bool> used(kMaxTargets, false);
                for (const auto& t : g_targets) used[static_cast<std::size_t>(t->index)] = true;
                int index = 0;
                while (index < kMaxTargets && used[static_cast<std::size_t>(index)]) ++index;
                auto t = std::make_unique<Target>();
                t->index = index;
                t->label = label;
                t->bone = std::string_view(prefix) == "Face" ? "NPC Head [Head]" : std::string_view(prefix) == "Body" ? "NPC Spine2 [Spn2]" : std::string_view(prefix) == "Hands" ? "NPC R Hand [RHnd]" : "NPC R Foot [Rft ]";
                t->shape.reset(shape);
                t->slotKey = slotKey;
                t->path = path;
                logger::info("{}: target ('{}')", label, material->diffuseTexture->name.c_str());
                if (!Begin(*t)) {
                    g_cooldown[label] = now + 30s;
                    continue;
                }
                g_targets.push_back(std::move(t));
            }
        }
        ScanTints(root, now);
    }

    std::mutex g_uiMutex;  // the F1 page and the main thread

    // ------------------------------------------------------------------ hair
    struct HairSaved
    {
        RE::NiPointer<RE::BSGeometry> shape;
        std::string name;
        float power = 1.0f, scale = 1.0f, rolloff = 0.0f, rimPower = 0.0f;
        RE::NiColor color{ 1.0f, 1.0f, 1.0f };
        bool soft = false, rim = false, back = false;  // the shape's own flags
        bool hasSlot2 = false, hasSlot7 = false;
        bool touched = false;  // our values are in the material
        int flagsSet = -1;     // last flag state we wrote (bitmask), -1 = none
    };

    struct HairRow
    {
        std::string name;
        bool slot2 = false, slot7 = false;
    };

    std::vector<HairSaved> g_hair;
    std::vector<HairRow> g_hairRows;  // for the menu (under g_uiMutex)
    std::chrono::steady_clock::time_point g_hairScan{};

    bool IsBrow(const std::string& lower) { return lower.find("brow") != std::string::npos; }

    void HairRestore(HairSaved& h)
    {
        if (!h.touched || !h.shape || !h.shape->parent) {
            h.touched = false;
            return;
        }
        auto* lighting = h.shape->lightingShaderProp_cast();
        auto* m = MaterialOf(h.shape.get());
        if (lighting && m) {
            m->specularPower = h.power;
            m->specularColorScale = h.scale;
            m->specularColor = h.color;
            m->subSurfaceLightRolloff = h.rolloff;
            m->rimLightPower = h.rimPower;
            if (h.flagsSet >= 0) {
                lighting->SetFlags(RE::BSShaderProperty::EShaderPropertyFlag8::kSoftLighting, h.soft);
                lighting->SetFlags(RE::BSShaderProperty::EShaderPropertyFlag8::kRimLighting, h.rim);
                lighting->SetFlags(RE::BSShaderProperty::EShaderPropertyFlag8::kBackLighting, h.back);
                lighting->DoClearRenderPasses();
            }
        }
        h.touched = false;
        h.flagsSet = -1;
    }

    void HairRestoreAll()
    {
        for (auto& h : g_hair) HairRestore(h);
    }

    // Finds the hair shapes (hair-tint material) once a second; logs each new one.
    void HairScan(RE::NiAVObject* root)
    {
        std::erase_if(g_hair, [](const HairSaved& h) { return !h.shape || !h.shape->parent; });  // rebuilt (SMP, clothes): the material is new, nothing to put back
        RE::BSVisit::TraverseScenegraphGeometries(root, [&](RE::BSGeometry* g) {
            auto* m = MaterialOf(g);
            auto* lighting = g ? g->lightingShaderProp_cast() : nullptr;
            if (!m || !lighting || m->GetFeature() != RE::BSShaderMaterial::Feature::kHairTint) return RE::BSVisit::BSVisitControl::kContinue;
            if (std::ranges::any_of(g_hair, [&](const HairSaved& h) { return h.shape.get() == g; })) return RE::BSVisit::BSVisitControl::kContinue;
            HairSaved h;
            h.shape.reset(g);
            h.name = g->name.c_str() ? g->name.c_str() : "";
            h.power = m->specularPower;
            h.scale = m->specularColorScale;
            h.color = m->specularColor;
            h.rolloff = m->subSurfaceLightRolloff;
            h.rimPower = m->rimLightPower;
            using F = RE::BSShaderProperty::EShaderPropertyFlag;
            h.soft = lighting->flags.any(F::kSoftLighting);
            h.rim = lighting->flags.any(F::kRimLighting);
            h.back = lighting->flags.any(F::kBackLighting);
            h.hasSlot2 = m->rimSoftLightingTexture != nullptr;
            h.hasSlot7 = m->specularBackLightingTexture != nullptr;
            auto set = m->GetTextureSet();
            std::string paths;
            for (int i = 0; i < 9 && set; ++i) {
                const char* tp = set->GetTexturePath(static_cast<RE::BSTextureSet::Texture>(i));
                if (tp && *tp) paths += std::format(" [{}] {}", i, tp);
            }
            static std::unordered_set<std::string> logged;
            if (logged.insert(h.name).second) logger::info("Hair '{}': power {:.1f} scale {:.2f} rolloff {:.2f} rimPower {:.2f} soft {} rim {} back {} slot2 {} slot7 {} alpha {:.2f};{}", h.name, h.power, h.scale, h.rolloff, h.rimPower,
                h.soft, h.rim, h.back, h.hasSlot2, h.hasSlot7, lighting->QMaterialAlpha(), paths);
            g_hair.push_back(std::move(h));
            return RE::BSVisit::BSVisitControl::kContinue;
        });
        std::vector<HairRow> rows;
        for (const auto& h : g_hair) rows.push_back(HairRow{ h.name, h.hasSlot2, h.hasSlot7 });
        std::scoped_lock lock(g_uiMutex);
        g_hairRows = std::move(rows);
    }

    // Every frame: our values into the hair materials (an SMP or a RaceMenu refresh may write theirs back), or the originals when off.
    void ApplyHair(std::chrono::steady_clock::time_point now)
    {
        auto* root = Root();
        if (!root) {
            g_hair.clear();
            return;
        }
        if (now >= g_hairScan) {
            g_hairScan = now + 1s;
            HairScan(root);
        }
        const bool on = g_enabled && g_set.hairOn;
        for (auto& h : g_hair) {
            std::string lower = Lower(h.name);
            if (!on || (IsBrow(lower) && !g_set.hairBrows)) {
                HairRestore(h);
                continue;
            }
            auto* lighting = h.shape ? h.shape->lightingShaderProp_cast() : nullptr;
            auto* m = MaterialOf(h.shape.get());
            if (!lighting || !m) continue;
            m->specularColorScale = h.scale * g_set.hairShine;
            m->specularPower = std::max(1.0f, h.power * g_set.hairTight);
            RE::NiColor hair{ 1.0f, 1.0f, 1.0f };
            if (m->GetFeature() == RE::BSShaderMaterial::Feature::kHairTint) {
                const auto& tc = static_cast<RE::BSLightingShaderMaterialHairTint*>(m)->tintColor;
                const float hi = std::max({ tc.red, tc.green, tc.blue, 1e-3f });
                hair = RE::NiColor{ tc.red / hi, tc.green / hi, tc.blue / hi };
            }
            const float k = g_set.hairColor;
            m->specularColor = RE::NiColor{ h.color.red * (1 - k) + hair.red * k, h.color.green * (1 - k) + hair.green * k, h.color.blue * (1 - k) + hair.blue * k };
            const bool soft = h.soft || (h.hasSlot2 && g_set.hairWrap > 0.001f);
            const bool rim = h.rim || (h.hasSlot2 && g_set.hairRim > 0.001f);
            const bool back = h.back || (h.hasSlot7 && g_set.hairBack);
            if (h.hasSlot2 && g_set.hairWrap > 0.001f) m->subSurfaceLightRolloff = std::max(h.rolloff, g_set.hairWrap);
            else m->subSurfaceLightRolloff = h.rolloff;
            if (h.hasSlot2 && g_set.hairRim > 0.001f) m->rimLightPower = 1.0f + (1.0f - g_set.hairRim) * 6.0f;  // low power = a wide bright rim
            else m->rimLightPower = h.rimPower;
            const int flags = (soft ? 1 : 0) | (rim ? 2 : 0) | (back ? 4 : 0);
            if (flags != h.flagsSet) {
                lighting->SetFlags(RE::BSShaderProperty::EShaderPropertyFlag8::kSoftLighting, soft);
                lighting->SetFlags(RE::BSShaderProperty::EShaderPropertyFlag8::kRimLighting, rim);
                lighting->SetFlags(RE::BSShaderProperty::EShaderPropertyFlag8::kBackLighting, back);
                lighting->DoClearRenderPasses();
                h.flagsSet = flags;
                logger::info("Hair '{}': flags soft {} rim {} back {}", h.name, soft, rim, back);
            }
            h.touched = true;
        }
    }

    // ------------------------------------------------------------------ F1 menu (SKSE Menu Framework)
    // The page runs on the menu framework's thread (render). It edits its own copy of the settings; each change is handed to the main thread
    // (g_pending), which applies it at the start of the next frame. The main thread publishes the settings and the overlay list back (g_published, g_rows).
    struct Row
    {
        std::string key;    // "face1"
        std::string title;  // "Face 1"
        std::string file;   // texture file name without folders
        std::string path;   // lower-case path (for Match)
        float alpha = 1.0f;
        bool running = false;
    };

    Settings g_published;
    std::vector<Row> g_rows;
    Settings g_pending;
    bool g_hasPending = false;
    std::atomic<bool> g_uiResync = true;  // the page takes g_published again (after a load / reload)
    std::atomic<int> g_requestEnable = -1;  // -1 none, 0 off, 1 on
    std::atomic<bool> g_requestSave = false;
    std::atomic<bool> g_requestReload = false;
    std::atomic<bool> g_requestForget = false;
    std::string g_menuStatus;  // last save / reload result (under g_uiMutex)

    void Publish()
    {
        std::scoped_lock lock(g_uiMutex);
        g_published = g_set;
        g_uiResync = true;
    }

    void PublishRows()
    {
        auto* root = Root();
        std::vector<Row> rows;
        if (root) {
            for (const auto* prefix : kPrefix) {
                for (int i = 0; i < kMaxOverlay; ++i) {
                    auto* shape = Overlay(root, prefix, i);
                    auto* material = MaterialOf(shape);
                    auto* lighting = shape ? shape->lightingShaderProp_cast() : nullptr;
                    if (!material || !lighting || !material->diffuseTexture) continue;
                    std::string name = material->diffuseTexture->name.c_str() ? material->diffuseTexture->name.c_str() : "";
                    const std::string lower = Lower(name);
                    if (IsBlank(lower) || IsOurPlaceholder(lower)) continue;
                    Row r;
                    r.key = Lower(std::format("{}{}", prefix, i));
                    r.title = std::format("{} {}", prefix, i);
                    const auto slash = name.find_last_of("\\/");
                    r.file = slash == std::string::npos ? name : name.substr(slash + 1);
                    if (r.file.size() > 4 && Lower(r.file.substr(r.file.size() - 4)) == ".dds") r.file.resize(r.file.size() - 4);
                    r.path = lower;
                    r.alpha = lighting->QMaterialAlpha();
                    {
                        std::scoped_lock lock(g_mutex);
                        r.running = std::ranges::any_of(g_targets, [&](const auto& t) { return t->shape.get() == shape && t->phase == Phase::Running; });
                    }
                    rows.push_back(std::move(r));
                }
            }
        }
        for (const auto& info : TintList()) {
            Row r;
            r.key = std::format("tint{}", info.index);
            r.title = std::format("Tint: {}", TintName(info.type));
            const auto slash = info.path.find_last_of("\\/");
            r.file = slash == std::string::npos ? info.path : info.path.substr(slash + 1);
            if (r.file.size() > 4 && Lower(r.file.substr(r.file.size() - 4)) == ".dds") r.file.resize(r.file.size() - 4);
            r.path = Lower(info.path);
            r.alpha = info.alpha;
            {
                std::scoped_lock lock(g_mutex);
                r.running = std::ranges::any_of(g_targets, [&](const auto& t) { return t->slotKey == r.key && t->phase == Phase::Running; });
            }
            rows.push_back(std::move(r));
        }
        std::scoped_lock lock(g_uiMutex);
        g_rows = std::move(rows);
    }

    void ApplyMenuRequests()
    {
        const int enable = g_requestEnable.exchange(-1);
        if (enable >= 0 && (enable > 0) != g_enabled.load()) {
            g_enabled = enable > 0;
            if (!g_enabled) StopAll("switched off");
            else g_nextScan = {};
        }
        if (g_requestForget.exchange(false)) {
            std::error_code ec;
            std::filesystem::remove(kMenuIniPath, ec);
            std::error_code ec2;
            std::filesystem::remove(kOldMenuIniPath, ec2);
            logger::info("Settings: menu file removed ({})", ec ? ec.message() : "ok");
            g_requestReload = true;
        }
        if (g_requestReload.exchange(false)) {
            StopAll("settings read again");
            LoadSettings();
            BuildLut();
            g_cooldown.clear();
            g_nextScan = {};
            Publish();
            std::scoped_lock lock(g_uiMutex);
            g_menuStatus = "Settings read again.";
            return;
        }
        Settings next;
        bool have = false;
        {
            std::scoped_lock lock(g_uiMutex);
            if (g_hasPending) {
                next = g_pending;
                g_hasPending = false;
                have = true;
            }
        }
        if (have) {
            Clamp(next);
            const bool flakes = next.density != g_set.density || next.size != g_set.size;
            const bool lut = next.sharpness != g_set.sharpness;
            g_set = next;
            g_settingsChanged = true;
            if (lut) BuildLut();
            if (flakes) {
                std::scoped_lock lock(g_mutex);
                for (auto& t : g_targets)
                    if (t->phase == Phase::Running) MakeFlakes(*t);
            }
            g_nextScan = {};  // an overlay switched on starts at once
        }
        if (g_requestSave.exchange(false)) {
            const bool ok = SaveMenuIni(g_set);
            std::scoped_lock lock(g_uiMutex);
            g_menuStatus = ok ? "Saved to Lustre_menu.ini." : "Could not save (see Lustre.log).";
        }
    }

    namespace Gui
    {
        struct Vec2
        {
            float x, y;
        };
        using FCheckbox = bool (*)(const char*, bool*);
        using FSliderFloat = bool (*)(const char*, float*, float, float, const char*, int);
        using FSliderInt = bool (*)(const char*, int*, int, int, const char*, int);
        using FColorEdit3 = bool (*)(const char*, float*, int);
        using FButton = bool (*)(const char*, Vec2);
        using FTextUnformatted = void (*)(const char*, const char*);
        using FTextVar = void (*)(const char*, ...);
        using FSameLine = void (*)(float, float);
        using FText1 = void (*)(const char*);
        using FInt = void (*)(int);
        using FVoid = void (*)();
        using FFloat = void (*)(float);
        using FAddSectionItem = void (*)(const char*, void(__stdcall*)());

        FCheckbox Checkbox;
        FSliderFloat SliderFloat;
        FSliderInt SliderInt;
        FColorEdit3 ColorEdit3;
        FButton Button;
        FTextUnformatted TextUnformatted;
        FTextVar TextDisabled;
        FTextVar TextWrapped;
        FFloat SetNextItemWidth;
        using FCollapsing = bool (*)(const char*, int);
        FCollapsing CollapsingHeader;
        FSameLine SameLine;
        FText1 SeparatorText;
        FInt PushID;
        FVoid PopID;
        FFloat Indent;
        FFloat Unindent;
        FVoid Spacing;

        template <class T>
        bool Bind(HMODULE module, T& out, const char* name)
        {
            out = reinterpret_cast<T>(GetProcAddress(module, name));
            if (!out) logger::warn("Menu: SKSEMenuFramework has no '{}'", name);
            return out != nullptr;
        }
    }

    // A slider that hands the change to the main thread
    void Text(const std::string& text) { Gui::TextUnformatted(text.c_str(), nullptr); }

    // One paint (overlay or tint): a collapsing card with its effects as ticks on one line and only the sliders of the ticked effects.
    bool PaintCard(Settings& ui, const Row& r, int id)
    {
        bool changed = false;
        auto& cfg = ui.overlays[r.key];
        bool glit = WantedIn(ui, r.key, r.path);
        std::string fx;
        auto add = [&](bool on, const char* name) {
            if (on) fx += (fx.empty() ? "" : ", ") + std::string(name);
        };
        add(glit, "Glitter");
        add(cfg.glossOn, "Gloss");
        add(cfg.metalOn, "Metallic");
        add(cfg.shimmerOn, "Shimmer");
        const bool used = r.alpha >= 0.05f;
        const std::string header = std::format("{}  -  {}   [{}]###card{}", r.title, r.file, fx.empty() ? "no effect" : fx, r.key);
        Gui::PushID(id);
        if (Gui::CollapsingHeader(header.c_str(), 0)) {
            Gui::Indent(16.0f);
            if (!used) Gui::TextDisabled("%s", r.key.starts_with("tint") ? "This tint is not applied (alpha 0)." : "This paint is not visible (alpha 0): effects on it do not show.");
            if (Gui::Checkbox("Glitter", &glit)) {
                cfg.state = glit ? 1 : -1;
                changed = true;
            }
            Gui::SameLine(0.0f, 16.0f);
            changed |= Gui::Checkbox("Gloss", &cfg.glossOn);
            Gui::SameLine(0.0f, 16.0f);
            changed |= Gui::Checkbox("Metallic", &cfg.metalOn);
            Gui::SameLine(0.0f, 16.0f);
            changed |= Gui::Checkbox("Shimmer", &cfg.shimmerOn);
            if (glit) {
                Gui::SeparatorText("Glitter");
                changed |= Gui::SliderFloat("Brightness", &cfg.bright, 0.0f, 3.0f, "%.2f", 0);
                changed |= Gui::Checkbox("Holographic (a colour per flake)", &cfg.holo);
            }
            if (cfg.glossOn) {
                Gui::SeparatorText("Gloss");
                changed |= Gui::SliderFloat("Gloss strength", &cfg.gloss, 0.0f, 1.0f, "%.2f", 0);
                changed |= Gui::SliderFloat("Gloss tightness", &cfg.glossPower, 1.0f, 200.0f, "%.0f", 0);
            }
            if (cfg.metalOn) {
                Gui::SeparatorText("Metallic");
                changed |= Gui::SliderFloat("Metal strength", &cfg.metal, 0.0f, 1.0f, "%.2f", 0);
                changed |= Gui::SliderFloat("Metal tightness", &cfg.metalPower, 1.0f, 200.0f, "%.0f", 0);
            }
            if (cfg.glossOn || cfg.metalOn) changed |= Gui::SliderFloat("Edge softness", &cfg.glossSoft, 0.0f, 1.0f, "%.2f", 0);
            if (cfg.shimmerOn) {
                Gui::SeparatorText("Shimmer");
                changed |= Gui::SliderFloat("Shimmer strength", &cfg.shimmer, 0.0f, 1.0f, "%.2f", 0);
            }
            if (glit || cfg.metalOn) {
                Gui::SeparatorText("Colour");
                changed |= Gui::Checkbox("Own colour", &cfg.ownColor);
                Gui::SameLine(0.0f, -1.0f);
                if (cfg.ownColor) changed |= Gui::ColorEdit3("##colour", &cfg.color.red, 0);
                else Gui::TextDisabled("%s", ui.colorAuto ? "(the paint colour, else the default colour)" : "(the default colour)");
            }
            Gui::Unindent(16.0f);
        }
        Gui::PopID();
        return changed;
    }

    void __stdcall RenderPage()
    {
        static Settings ui;
        static std::vector<Row> rows;
        static std::string status;
        if (g_uiResync.exchange(false)) {
            std::scoped_lock lock(g_uiMutex);
            ui = g_published;
        }
        {
            std::scoped_lock lock(g_uiMutex);
            rows = g_rows;
            status = g_menuStatus;
        }
        bool changed = false;

        bool on = g_enabled.load();
        if (Gui::Checkbox("Enable Lustre (all effects)", &on)) g_requestEnable = on ? 1 : 0;
        Gui::SameLine(0.0f, 20.0f);
        if (Gui::Button("Save", Gui::Vec2{ 0, 0 })) g_requestSave = true;
        Gui::SameLine(0.0f, -1.0f);
        if (Gui::Button("Reload", Gui::Vec2{ 0, 0 })) g_requestReload = true;
        Gui::SameLine(0.0f, -1.0f);
        if (Gui::Button("Reset to Lustre.ini", Gui::Vec2{ 0, 0 })) g_requestForget = true;
        Gui::SameLine(0.0f, 20.0f);
        changed |= Gui::Checkbox("Only paints in use", &ui.showUsedOnly);
        if (!status.empty()) Gui::TextDisabled("%s", status.c_str());

        int id = 0, shown = 0;
        for (int pass = 0; pass < 2; ++pass) {
            const bool tints = pass == 1;
            bool titled = false;
            for (const auto& r : rows) {
                if (r.key.starts_with("tint") != tints) continue;
                if (ui.showUsedOnly && r.alpha < 0.05f) continue;
                if (!titled) {
                    Gui::SeparatorText(tints ? "Makeup tints (RaceMenu Makeup)" : "Paints (face, body, hands, feet)");
                    titled = true;
                }
                changed |= PaintCard(ui, r, ++id);
                ++shown;
            }
        }
        if (shown == 0) Gui::TextDisabled("%s", rows.empty() ? "No paints on the player (or the 3D is not loaded)." : "No paint in use. Clear 'Only paints in use' to see all.");

        Gui::SeparatorText("Hair");
        {
            static std::vector<HairRow> hairRows;
            {
                std::scoped_lock lock(g_uiMutex);
                hairRows = g_hairRows;
            }
            bool slot2 = false, slot7 = false;
            std::string names;
            for (const auto& h : hairRows) {
                slot2 |= h.slot2;
                slot7 |= h.slot7;
                names += (names.empty() ? "" : ", ") + h.name;
            }
            const std::string header = std::format("Natural hair   [{}]###hair", ui.hairOn ? "on" : "off");
            Gui::PushID(9000);
            if (Gui::CollapsingHeader(header.c_str(), 0)) {
                Gui::Indent(16.0f);
                changed |= Gui::Checkbox("On", &ui.hairOn);
                Gui::SameLine(0.0f, 16.0f);
                changed |= Gui::Checkbox("Also eyebrows", &ui.hairBrows);
                Gui::TextDisabled("Hair found: %s", names.empty() ? "none" : names.c_str());
                changed |= Gui::SliderFloat("Shine strength (x)", &ui.hairShine, 0.0f, 4.0f, "%.2f", 0);
                changed |= Gui::SliderFloat("Shine tightness (x)", &ui.hairTight, 0.1f, 5.0f, "%.2f", 0);
                changed |= Gui::SliderFloat("Shine in hair colour", &ui.hairColor, 0.0f, 1.0f, "%.2f", 0);
                if (slot2) {
                    changed |= Gui::SliderFloat("Light wrap (soft)", &ui.hairWrap, 0.0f, 1.0f, "%.2f", 0);
                    changed |= Gui::SliderFloat("Edge light (rim)", &ui.hairRim, 0.0f, 1.0f, "%.2f", 0);
                } else {
                    Gui::TextDisabled("%s", "Light wrap and edge light: this hair has no rim/soft texture (slot 2).");
                }
                if (slot7) changed |= Gui::Checkbox("Back light (sun behind the head)", &ui.hairBack);
                else Gui::TextDisabled("%s", "Back light: this hair has no back-light texture (slot 7).");
                Gui::TextDisabled("%s", "1.00 = as the hair mod made it.");
                Gui::Unindent(16.0f);
            }
            Gui::PopID();
        }

        Gui::Spacing();
        if (Gui::CollapsingHeader("Glitter look (all paints)", 0)) {
            Gui::Indent(16.0f);
            changed |= Gui::SliderFloat("Amount", &ui.density, 0.005f, 0.2f, "%.3f", 0);
            changed |= Gui::SliderInt("Flake size (px)", &ui.size, 1, 4, "%d", 0);
            changed |= Gui::SliderFloat("Brightness (all)", &ui.specScale, 0.0f, 200.0f, "%.1f", 0);
            changed |= Gui::SliderFloat("Flash angle (deg)", &ui.angleCone, 0.0f, 45.0f, "%.1f", 0);
            changed |= Gui::SliderFloat("Flash sharpness", &ui.sharpness, 1.0f, 64.0f, "%.1f", 0);
            changed |= Gui::SliderFloat("Random twinkle", &ui.timeTwinkle, 0.0f, 1.0f, "%.2f", 0);
            changed |= Gui::SliderFloat("Twinkle speed", &ui.speed, 0.05f, 5.0f, "%.2f", 0);
            changed |= Gui::Checkbox("Glints from the sun and lamps", &ui.sunLight);
            Gui::Unindent(16.0f);
        }
        if (Gui::CollapsingHeader("Glitter colour (all paints)", 0)) {
            Gui::Indent(16.0f);
            changed |= Gui::Checkbox("Use the paint colour", &ui.colorAuto);
            changed |= Gui::ColorEdit3("Default colour", &ui.color.red, 0);
            changed |= Gui::SliderFloat("Colour strength", &ui.colorMix, 0.0f, 1.0f, "%.2f", 0);
            changed |= Gui::SliderFloat("Saturation", &ui.saturation, 0.0f, 4.0f, "%.2f", 0);
            Gui::Unindent(16.0f);
        }
        if (Gui::CollapsingHeader("Advanced", 0)) {
            Gui::Indent(16.0f);
            changed |= Gui::SliderFloat("Highlight tightness (glitter)", &ui.specPower, 1.0f, 100.0f, "%.1f", 0);
            changed |= Gui::SliderFloat("Glow between flashes", &ui.base, 0.0f, 1.0f, "%.2f", 0);
            changed |= Gui::SliderFloat("Tint layer film", &ui.tintFilm, 0.02f, 1.0f, "%.2f", 0);
            changed |= Gui::SliderFloat("Updates per second", &ui.rate, 5.0f, 60.0f, "%.0f", 0);
            Gui::Unindent(16.0f);
        }
        Gui::TextDisabled("%s", "Changes show at once. Press Save to keep them.");

        if (changed) {
            std::scoped_lock lock(g_uiMutex);
            g_pending = ui;
            g_hasPending = true;
        }
    }

    void InstallMenu()
    {
        HMODULE module = GetModuleHandleW(L"SKSEMenuFramework.dll");
        if (!module) {
            logger::info("Menu: SKSE Menu Framework is not loaded; no F1 page");
            return;
        }
        Gui::FAddSectionItem add = nullptr;
        bool ok = Gui::Bind(module, add, "AddSectionItem");
        ok &= Gui::Bind(module, Gui::Checkbox, "igCheckbox");
        ok &= Gui::Bind(module, Gui::SliderFloat, "igSliderFloat");
        ok &= Gui::Bind(module, Gui::SliderInt, "igSliderInt");
        ok &= Gui::Bind(module, Gui::ColorEdit3, "igColorEdit3");
        ok &= Gui::Bind(module, Gui::Button, "igButton");
        ok &= Gui::Bind(module, Gui::TextUnformatted, "igTextUnformatted");
        ok &= Gui::Bind(module, Gui::TextDisabled, "igTextDisabled");
        ok &= Gui::Bind(module, Gui::TextWrapped, "igTextWrapped");
        ok &= Gui::Bind(module, Gui::SameLine, "igSameLine");
        ok &= Gui::Bind(module, Gui::SeparatorText, "igSeparatorText");
        ok &= Gui::Bind(module, Gui::PushID, "igPushID_Int");
        ok &= Gui::Bind(module, Gui::PopID, "igPopID");
        ok &= Gui::Bind(module, Gui::Indent, "igIndent");
        ok &= Gui::Bind(module, Gui::Unindent, "igUnindent");
        ok &= Gui::Bind(module, Gui::Spacing, "igSpacing");
        ok &= Gui::Bind(module, Gui::SetNextItemWidth, "igSetNextItemWidth");
        ok &= Gui::Bind(module, Gui::CollapsingHeader, "igCollapsingHeader_TreeNodeFlags");
        if (!ok) {
            logger::warn("Menu: a function is missing; no F1 page");
            return;
        }
        Publish();
        add("Lustre/Settings", RenderPage);
        logger::info("Menu: page 'Lustre/Settings' added to SKSE Menu Framework (F1)");
    }

    // ------------------------------------------------------------------ per frame
    // Box blur (sliding sums), radius r, in place, both axes.
    void BoxBlur(std::vector<float>& img, int r)
    {
        const int n = static_cast<int>(kSize);
        std::vector<float> tmp(img.size());
        for (int y = 0; y < n; ++y) {
            float sum = 0;
            int cnt = 0;
            for (int x = -r; x <= r; ++x)
                if (x >= 0 && x < n) sum += img[static_cast<std::size_t>(y) * n + x], ++cnt;
            for (int x = 0; x < n; ++x) {
                tmp[static_cast<std::size_t>(y) * n + x] = sum / static_cast<float>(std::max(cnt, 1));
                const int out = x - r, in = x + r + 1;
                if (out >= 0) sum -= img[static_cast<std::size_t>(y) * n + out], --cnt;
                if (in < n) sum += img[static_cast<std::size_t>(y) * n + in], ++cnt;
            }
        }
        for (int x = 0; x < n; ++x) {
            float sum = 0;
            int cnt = 0;
            for (int y = -r; y <= r; ++y)
                if (y >= 0 && y < n) sum += tmp[static_cast<std::size_t>(y) * n + x], ++cnt;
            for (int y = 0; y < n; ++y) {
                img[static_cast<std::size_t>(y) * n + x] = sum / static_cast<float>(std::max(cnt, 1));
                const int out = y - r, in = y + r + 1;
                if (out >= 0) sum -= tmp[static_cast<std::size_t>(out) * n + x], --cnt;
                if (in < n) sum += tmp[static_cast<std::size_t>(in) * n + x], ++cnt;
            }
        }
    }

    // The spec map without flakes: gloss level gv x the edge gradient. Softness 0 (or no shape) = even gloss.
    void BuildGlossBase(Target& t, std::uint32_t gv)
    {
        const std::size_t count = static_cast<std::size_t>(kSize) * kSize;
        if (t.filledSoft != t.glossSoft) {
            t.filledSoft = t.glossSoft;
            t.edge.clear();
            if (t.glossSoft > 0.001f && gv > 0) {
                if (!t.shapeTried) {
                    t.shapeTried = true;
                    if (t.tintLayer) t.paintShape = t.mask;
                    else t.paintShape = MaskOf(t.path);  // the paint texture's shape (alpha), peak scaled to 1
                    logger::info("{}: gloss gradient shape {}", t.label, t.paintShape.empty() ? "not available (even gloss)" : "read");
                }
                if (t.paintShape.size() == count) {
                    std::vector<float> blur = t.paintShape;
                    const int r = std::max(1, static_cast<int>(t.glossSoft * 40.0f));  // up to 40 px of the 1024 map
                    BoxBlur(blur, r);
                    BoxBlur(blur, r);  // twice: a smooth (tent) falloff
                    t.edge.resize(count);
                    for (std::size_t i = 0; i < count; ++i) {
                        // blur / shape: 1 deep inside the paint (also for a faint paint), 0.5 at a hard edge, lower near the edge
                        const float sh = t.paintShape[i];
                        const float k = sh < 0.02f ? 0.0f : std::clamp((blur[i] / sh - 0.5f) / 0.5f, 0.0f, 1.0f);
                        t.edge[i] = k * k * (3.0f - 2.0f * k);  // smoothstep; the paint's own alpha still fades the rest
                    }
                }
            }
        }
        t.glossBase.resize(count);
        if (t.edge.empty()) {
            std::fill(t.glossBase.begin(), t.glossBase.end(), 0xFF000000u | (gv << 16) | (gv << 8) | gv);
            return;
        }
        for (std::size_t i = 0; i < count; ++i) {
            const auto v = static_cast<std::uint32_t>(static_cast<float>(gv) * t.edge[i] + 0.5f);
            t.glossBase[i] = 0xFF000000u | (v << 16) | (v << 8) | v;
        }
    }

    // view = unit direction from the bone to the camera, in the bone space (nullptr = no angle term)
    void Tick(Target& t, float time, const RE::NiPoint3* view)
    {
        const float cosCone = std::cos(g_set.angleCone * 0.01745329f);
        const bool angle = view && g_set.angleCone > 0.0f;
        const float tw = angle ? g_set.timeTwinkle : 1.0f;
        const float speed = g_set.speed;
        const float base = g_set.base;
        const auto lutN = static_cast<float>(g_lut.size());
        const int size = g_set.size;
        const std::uint32_t gv = t.glossPx;
        if (t.filledGloss != gv || t.filledFlakes != t.flakesOn || t.filledSoft != t.glossSoft || t.filledShimmer != t.shimmerOn) {  // new gloss level, gradient or a switch
            BuildGlossBase(t, gv);
            std::copy(t.glossBase.begin(), t.glossBase.end(), t.back.begin());
            {
                std::scoped_lock lock(g_mutex);
                std::copy(t.glossBase.begin(), t.glossBase.end(), t.front.begin());
            }
            t.filledGloss = gv;
            t.filledFlakes = t.flakesOn;
            t.filledShimmer = t.shimmerOn;
        }
        if (t.shimmerOn && t.shimmerLevel > 0.0f) {
            // a wide soft cone, slow soft twinkle: a fine pearl sheen that lives with the light
            const float cosWide = std::cos(std::min(g_set.angleCone * 2.0f + 10.0f, 80.0f) * 0.01745329f);
            for (const auto& f : t.shimmer) {
                float p = f.phase + f.speed * time;
                p -= std::floor(p);
                const float sn = std::sin(6.2831853f * p);
                float lvl = 0.35f * sn * sn;
                if (view) {
                    const float d = f.nx * view->x + f.ny * view->y + f.nz * view->z;
                    if (d > cosWide) lvl = std::max(lvl, (d - cosWide) / (1.0f - cosWide));
                }
                const float gl = static_cast<float>(t.glossBase[f.pos] & 0xFFu) / 255.0f;
                const float b = std::max(gl, t.shimmerLevel * lvl * f.level);
                const float hr = t.holo ? f.r : 1.0f, hg = t.holo ? f.g : 1.0f, hb = t.holo ? f.b : 1.0f;
                const auto vr = static_cast<std::uint32_t>(b * hr * 255.0f + 0.5f), vg = static_cast<std::uint32_t>(b * hg * 255.0f + 0.5f), vb = static_cast<std::uint32_t>(b * hb * 255.0f + 0.5f);
                t.back[f.pos] = 0xFF000000u | (vb << 16) | (vg << 8) | vr;
            }
        }
        if (t.flakesOn)
        for (const auto& f : t.flakes) {
            float p = f.phase + f.speed * speed * time;
            p -= std::floor(p);
            float flash = tw * g_lut[static_cast<std::size_t>(p * lutN) % g_lut.size()];
            if (angle) {
                const float d = f.nx * view->x + f.ny * view->y + f.nz * view->z;
                if (d > cosCone) {
                    const float k = (d - cosCone) / (1.0f - cosCone);
                    flash = std::max(flash, k * k);
                }
            }
            const float glossLevel = static_cast<float>(t.glossBase[f.pos] & 0xFFu) / 255.0f;
            const float b = std::clamp(std::max(glossLevel, base + (1.0f - base) * flash * f.level), 0.0f, 1.0f);
            std::uint32_t pixel;
            if (t.holo && b > glossLevel) {
                const auto vr = static_cast<std::uint32_t>(b * f.r * 255.0f + 0.5f), vg = static_cast<std::uint32_t>(b * f.g * 255.0f + 0.5f), vb = static_cast<std::uint32_t>(b * f.b * 255.0f + 0.5f);
                pixel = 0xFF000000u | (vb << 16) | (vg << 8) | vr;
            } else {
                const auto v = static_cast<std::uint32_t>(b * 255.0f + 0.5f);
                pixel = 0xFF000000u | (v << 16) | (v << 8) | v;
            }
            std::uint32_t* at = &t.back[f.pos];
            for (int y = 0; y < size; ++y)
                for (int x = 0; x < size; ++x) at[static_cast<std::size_t>(y) * kSize + static_cast<std::size_t>(x)] = pixel;
        }
        std::scoped_lock lock(g_mutex);
        t.front.swap(t.back);
        t.fresh = true;
    }

    void OnFrame()
    {
        const auto now = std::chrono::steady_clock::now();
        const double dt = std::chrono::duration<double>(now - g_lastFrame).count();
        g_lastFrame = now;
        auto* ui = RE::UI::GetSingleton();
        ApplyMenuRequests();
        {
            auto* pc = RE::PlayerCharacter::GetSingleton();
            if (pc && pc->Is3DLoaded()) ApplyHair(now);
        }
        if (ui && ui->GameIsPaused()) return;
        if (!g_enabled) return;
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || !player->Is3DLoaded()) {
            if (!g_targets.empty()) StopAll("player 3D gone");
            return;
        }
        if (now >= g_nextScan) {
            g_nextScan = now + 1s;
            Scan();
            PublishRows();
        }
        if (g_targets.empty()) return;

        // check the targets: a clothes change or an overlay refresh (skee) reloads the material, then our texture object is no longer in it
        {
            std::scoped_lock lock(g_mutex);
            for (auto it = g_targets.begin(); it != g_targets.end();) {
                auto& t = **it;
                bool drop = false;
                const char* why = "";
                auto* material = MaterialOf(t.shape.get());
                if (!t.shape || !t.shape->parent || !material) {
                    drop = true;
                    why = "overlay shape lost";
                    Stop(t, why, false);
                } else if (!Wanted(t.slotKey, t.path)) {
                    drop = true;
                    why = "switched off";
                    Stop(t, why, true);
                } else if (t.phase == Phase::Loading) {
                    if (!Poll(t)) {
                        drop = true;
                        why = "load failed";
                        Stop(t, why, true);
                    }
                } else if (material->specularBackLightingTexture.get() != t.object.get() || (t.tintLayer && material->diffuseTexture.get() != t.dObject.get())) {
                    drop = true;
                    why = "overlay textures were reset (clothes change or overlay refresh)";
                    Stop(t, why, false);  // the engine rebuilt the material: leave it alone
                } else {
                    {
                        const auto c = g_set.overlays.find(t.slotKey);
                        const bool found = c != g_set.overlays.end();
                        const bool glossy = found && c->second.glossOn;
                        const bool metallic = found && c->second.metalOn;
                        const float power = glossy ? c->second.glossPower : metallic ? c->second.metalPower : g_set.specPower;
                        if (material->specularPower != power) material->specularPower = power;
                    }
                    const auto cfg = g_set.overlays.find(t.slotKey);
                    const bool has = cfg != g_set.overlays.end();
                    const float boost = t.tintLayer ? 1.0f / std::max(g_set.tintFilm * std::max(t.tintAlpha, 0.05f), 0.05f) : 1.0f;  // the film's low opacity scales the shine down
                    material->specularColorScale = g_set.specScale * (has ? cfg->second.bright : 1.0f) * std::min(boost, 20.0f);
                    t.flakeColor = has && cfg->second.ownColor ? cfg->second.color : FlakeColor(t.tintLayer ? &t.tintRgb : t.hasTint ? &t.origTint : nullptr);
                    if (t.tintLayer) {
                        if (t.hasTint) static_cast<RE::BSLightingShaderMaterialFacegenTint*>(material)->tintColor = RE::NiColor{ 1.0f, 1.0f, 1.0f };
                        if (g_set.tintFilm != t.builtFilm) BuildFilm(t);
                    }
                    material->specularColor = t.flakeColor;
                    {
                        // gloss: an absolute shine (kGlossRef x strength), so it does not grow with the glitter brightness
                        constexpr float kGlossRef = 6.0f;
                        constexpr float kMetalRef = 12.0f;
                        constexpr float kShimmerRef = 10.0f;
                        const bool glossy = has && cfg->second.glossOn;
                        const bool metallic = has && cfg->second.metalOn;
                        const float gloss = glossy ? cfg->second.gloss : 0.0f;
                        t.flakesOn = WantedIn(g_set, t.slotKey, t.path);
                        t.holo = has && cfg->second.holo && t.flakesOn;
                        t.shimmerOn = has && cfg->second.shimmerOn;
                        t.glossSoft = glossy || metallic ? cfg->second.glossSoft : 0.0f;
                        if (!t.flakesOn) {  // no glitter: the finishes have their own scale
                            material->specularColorScale = kGlossRef * std::min(boost, 20.0f);
                            material->specularColor = RE::NiColor{ 1.0f, 1.0f, 1.0f };
                        }
                        if (t.holo) material->specularColor = RE::NiColor{ 1.0f, 1.0f, 1.0f };  // the colour comes from each flake
                        if (metallic) {  // the paint colour, full strength (own colour wins)
                            const RE::NiColor* src = cfg->second.ownColor ? &cfg->second.color : t.tintLayer ? &t.tintRgb : t.hasTint ? &t.origTint : nullptr;
                            RE::NiColor c = src ? *src : g_set.color;
                            const float hi = std::max({ c.red, c.green, c.blue, 1e-3f });
                            material->specularColor = RE::NiColor{ c.red / hi, c.green / hi, c.blue / hi };
                        }
                        const float scale = std::max(material->specularColorScale, 0.01f) / std::min(boost, 20.0f);
                        const float glossPx = std::clamp(gloss * kGlossRef / scale, 0.0f, 1.0f);
                        const float metalPx = metallic ? std::clamp(cfg->second.metal * kMetalRef / scale, 0.0f, 1.0f) : 0.0f;
                        const float px = std::max(glossPx, metalPx);
                        t.shimmerLevel = t.shimmerOn ? std::clamp(cfg->second.shimmer * kShimmerRef / scale, 0.0f, 1.0f) : 0.0f;
                        t.glossPx = static_cast<std::uint32_t>(px * 255.0f + 0.5f);
                    }
                }
                if (drop) {
                    if (std::string_view(why) != "switched off") g_cooldown[t.label] = now + 3s;
                    it = g_targets.erase(it);
                } else {
                    ++it;
                }
            }
        }
        ++g_statFrames;
        g_tickAcc += dt;
        if (g_tickAcc >= 1.0 / g_set.rate) {
            g_tickAcc = std::fmod(g_tickAcc, 1.0 / g_set.rate);
            const float time = std::chrono::duration<float>(now - g_start).count();
            auto* camera = RE::PlayerCamera::GetSingleton();
            const bool haveCam = camera && camera->cameraRoot;
            const RE::NiPoint3 camPos = haveCam ? camera->cameraRoot->world.translate : RE::NiPoint3{};
            auto* root = Root();
            // toward the light, world space: the sun outdoors (it shines along its world direction), else none (the camera counts as the light)
            RE::NiPoint3 toLight{};
            bool haveLight = false;
            if (g_set.sunLight) {
                auto* pc = RE::PlayerCharacter::GetSingleton();
                auto* cell = pc ? pc->GetParentCell() : nullptr;
                auto* sky = RE::Sky::GetSingleton();
                if (cell && !cell->IsInteriorCell() && sky && sky->sun && sky->sun->light) {
                    const RE::NiPoint3 dir = sky->sun->light->GetWorldDirection();
                    const float len = dir.Length();
                    if (len > 1e-3f) {
                        toLight = RE::NiPoint3{ -dir.x / len, -dir.y / len, -dir.z / len };
                        haveLight = true;
                    }
                }
            }
            // indoors: the strongest lamp near the head (diffuse brightness x fade x falloff inside its radius)
            RE::NiPoint3 lampPos{};
            bool haveLamp = false;
            RE::NiLight* lamp = nullptr;
            if (g_set.sunLight && !haveLight && root) {
                auto* headBone = root->GetObjectByName(RE::BSFixedString("NPC Head [Head]"));
                const RE::NiPoint3 head = headBone ? headBone->world.translate : root->world.translate;
                auto* ssn = RE::BSShaderManager::State::GetSingleton().shadowSceneNode[0];
                if (ssn) {
                    float best = 0.0f;
                    for (auto& bl : ssn->GetRuntimeData().activeLights) {
                        auto* l = bl ? bl->light.get() : nullptr;
                        if (!l) continue;
                        const auto& ld = l->GetLightRuntimeData();
                        const float radius = ld.radius.x;
                        const float dist = (l->world.translate - head).Length();
                        if (radius <= 1.0f || dist >= radius || dist < 1.0f) continue;
                        const float fall = 1.0f - dist / radius;
                        const float w = (0.3f * ld.diffuse.red + 0.59f * ld.diffuse.green + 0.11f * ld.diffuse.blue) * std::max(ld.fade, 0.0f) * fall * fall;
                        if (w > best) {
                            best = w;
                            lampPos = l->world.translate;
                            lamp = l;
                            haveLamp = true;
                        }
                    }
                }
            }
            if (lamp != g_lastLamp) {
                g_lastLamp = lamp;
                if (lamp) logger::info("Light: lamp '{}' at ({:.0f},{:.0f},{:.0f})", lamp->name.c_str() ? lamp->name.c_str() : "", lampPos.x, lampPos.y, lampPos.z);
            }
            if (haveLight != g_lastHaveLight) {
                g_lastHaveLight = haveLight;
                logger::info("Light: {}", haveLight ? std::format("the sun, toward ({:.2f},{:.2f},{:.2f})", toLight.x, toLight.y, toLight.z) : std::string("the camera (indoors or no sun)"));
            }
            const auto t0 = std::chrono::steady_clock::now();
            for (auto& t : g_targets) {
                if (t->phase != Phase::Running) continue;
                RE::NiPoint3 view{};
                bool haveView = false;
                if (haveCam && root) {
                    if (auto* bone = root->GetObjectByName(RE::BSFixedString(t->bone))) {
                        RE::NiPoint3 d = camPos - bone->world.translate;
                        const float len = d.Length();
                        if (len > 1e-3f) {
                            d = d / len;
                            RE::NiPoint3 tl = toLight;
                            bool useLight = haveLight;
                            if (!useLight && haveLamp) {
                                RE::NiPoint3 lv = lampPos - bone->world.translate;
                                const float ll = lv.Length();
                                if (ll > 1e-3f) {
                                    tl = lv / ll;
                                    useLight = true;
                                }
                            }
                            if (useLight) {  // the half vector: a mirror flashes when it points halfway between the eye and the light
                                RE::NiPoint3 h = d + tl;
                                const float hl = h.Length();
                                if (hl > 1e-3f) d = h / hl;
                            }
                            view = bone->world.rotate.Transpose() * d;  // into the bone space
                            haveView = true;
                        }
                    }
                }
                // nothing to redraw: same view and light (within ~0.2 deg), no change of settings, nothing that moves in time
                const bool timeMoves = g_set.timeTwinkle > 0.0f || t->shimmerOn || !haveView;
                const bool buffersSame = t->filledGloss == t->glossPx && t->filledFlakes == t->flakesOn && t->filledSoft == t->glossSoft && t->filledShimmer == t->shimmerOn;
                const bool viewSame = haveView && t->lastViewValid && view.x * t->lastView.x + view.y * t->lastView.y + view.z * t->lastView.z > 0.999994f;
                if (!t->forceTick && !timeMoves && buffersSame && viewSame && !g_settingsChanged) continue;
                t->forceTick = false;
                t->lastView = view;
                t->lastViewValid = haveView;
                Tick(*t, time, haveView ? &view : nullptr);
                ++g_statTicks;
            }
            g_statTickMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            g_settingsChanged = false;
        }
        if (g_set.stats && now >= g_statNext) {
            if (g_statNext.time_since_epoch().count() != 0) {
                std::uint64_t uploads = 0;
                double upMs = 0;
                {
                    std::scoped_lock lock(g_mutex);
                    uploads = g_statUploads;
                    upMs = g_statUploadMs;
                    g_statUploads = 0;
                    g_statUploadMs = 0;
                }
                logger::info("Stats 10 s: {} frames, {} flake ticks ({:.2f} ms each), {} uploads ({:.2f} ms each), {} targets", g_statFrames, g_statTicks,
                    g_statTicks ? g_statTickMs / static_cast<double>(g_statTicks) : 0.0, uploads, uploads ? upMs / static_cast<double>(uploads) : 0.0, g_targets.size());
            }
            g_statFrames = 0;
            g_statTicks = 0;
            g_statTickMs = 0;
            g_statNext = now + 10s;
        }
    }

    // The render call at the end of each frame (the call Skygram, DripSim and HeavyMagic hook too): uploads the new flake maps.
    struct FrameEndHook
    {
        static void thunk(std::uint32_t a_syncInterval)
        {
            Upload();
            func(a_syncInterval);
        }

        static void Upload()
        {
            std::scoped_lock lock(g_mutex);
            auto* renderer = RE::BSGraphics::Renderer::GetSingleton();
            auto* context = renderer ? renderer->GetRuntimeData().context : nullptr;
            if (!context) return;
            for (auto& t : g_targets) {
                if (t->phase == Phase::Running && t->dTexture && t->dFresh) {
                    context->UpdateSubresource(t->dTexture, 0, nullptr, t->dPixels.data(), kSize * 4, 0);
                    t->dFresh = false;
                }
                if (t->phase != Phase::Running || !t->texture || !t->fresh) continue;
                const auto u0 = std::chrono::steady_clock::now();
                context->UpdateSubresource(t->texture, 0, nullptr, t->front.data(), kSize * 4, 0);
                g_statUploadMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - u0).count();
                ++g_statUploads;
                t->fresh = false;
                ++t->uploads;
            }
        }

        static inline REL::Relocation<decltype(thunk)> func;
    };

    struct MainUpdateHook
    {
        static void thunk()
        {
            func();
            OnFrame();
        }
        static inline REL::Relocation<decltype(thunk)> func;
    };

    // ------------------------------------------------------------------ keys
    void Dump()
    {
        auto* root = Root();
        if (!root) {
            logger::warn("Dump: no player 3D");
            return;
        }
        int count = 0;
        for (const auto* prefix : kPrefix) {
            for (int i = 0; i < kMaxOverlay; ++i) {
                auto* shape = Overlay(root, prefix, i);
                if (!shape) continue;
                ++count;
                auto* lighting = shape->lightingShaderProp_cast();
                auto* material = MaterialOf(shape);
                if (!lighting || !material) continue;
                const char* live = material->diffuseTexture ? material->diffuseTexture->name.c_str() : "";
                logger::info("{} [Ovl{}]: feature {} alpha {:.2f} emit x{:.2f} specPower {:.1f} specScale {:.2f} diffuse '{}' spec '{}'", prefix, i, static_cast<int>(material->GetFeature()),
                    lighting->QMaterialAlpha(), lighting->emissiveMult, material->specularPower, material->specularColorScale, live ? live : "",
                    material->specularBackLightingTexture && material->specularBackLightingTexture->name.c_str() ? material->specularBackLightingTexture->name.c_str() : "");
            }
        }
        logger::info("Dump: {} overlay shapes", count);
        RE::SendHUDMessage::ShowHUDMessage(std::format("Lustre: {} overlay shapes written to the log", count).c_str());
    }

    void Reload()
    {
        StopAll("settings read again");
        LoadSettings();
        BuildLut();
        g_cooldown.clear();
        g_nextScan = {};
        Publish();
        RE::SendHUDMessage::ShowHUDMessage("Lustre: settings read again");
    }

    void Toggle()
    {
        g_enabled = !g_enabled;
        if (!g_enabled) StopAll("switched off");
        else g_nextScan = {};
        RE::SendHUDMessage::ShowHUDMessage(g_enabled ? "Lustre enabled" : "Lustre disabled");
    }

    constexpr std::uint32_t kF2 = 0x3C;
    constexpr std::uint32_t kF3 = 0x3D;
    constexpr std::uint32_t kF4 = 0x3E;

    class KeySink final : public RE::BSTEventSink<RE::InputEvent*>
    {
    public:
        static KeySink& Get()
        {
            static KeySink sink;
            return sink;
        }

        RE::BSEventNotifyControl ProcessEvent(RE::InputEvent* const* events, RE::BSTEventSource<RE::InputEvent*>*) override
        {
            if (!events) return RE::BSEventNotifyControl::kContinue;
            for (auto* event = *events; event; event = event->next) {
                if (event->GetDevice() != RE::INPUT_DEVICE::kKeyboard) continue;
                auto* button = event->AsButtonEvent();
                if (!button || !button->IsDown()) continue;
                const auto key = button->GetIDCode();
                if (key != kF2 && key != kF3 && key != kF4) continue;
                if ((GetAsyncKeyState(VK_SHIFT) & 0x8000) == 0) continue;  // bare F-keys belong to other mods
                if (auto* tasks = SKSE::GetTaskInterface()) tasks->AddTask([key] { key == kF2 ? Reload() : key == kF3 ? Dump() : Toggle(); });
            }
            return RE::BSEventNotifyControl::kContinue;
        }
    };

    void Install()
    {
        LoadSettings();
        BuildLut();
        REL::Relocation<std::uintptr_t> update{ REL::RelocationID(35565, 36564) };
        MainUpdateHook::func = SKSE::GetTrampoline().write_call<5>(update.address() + REL::VariantOffset(0x748, 0xC26, 0x7EE).offset(), MainUpdateHook::thunk);
        REL::Relocation<std::uintptr_t> frameEnd{ REL::VariantID(75461, 77246, 0xDBBDD0) };
        FrameEndHook::func = SKSE::GetTrampoline().write_call<5>(frameEnd.address() + REL::VariantOffset(0x9, 0x9, 0x15).offset(), FrameEndHook::thunk);
        if (auto* input = RE::BSInputDeviceManager::GetSingleton())
            static_cast<RE::BSTEventSource<RE::InputEvent*>*>(input)->AddEventSink(std::addressof(KeySink::Get()));
        logger::info("Hooks installed: Shift+F2 read the INI again, Shift+F3 dump the overlays, Shift+F4 Lustre on/off");
    }

    void OnMessage(SKSE::MessagingInterface::Message* message)
    {
        switch (message->type) {
        case SKSE::MessagingInterface::kDataLoaded:
            Install();
            InstallMenu();
            break;
        case SKSE::MessagingInterface::kPreLoadGame:
            HairRestoreAll();
            g_hair.clear();
            StopAll("game load");
            g_cooldown.clear();
            break;
        default:
            break;
        }
    }
}

SKSEPluginLoad(const SKSE::LoadInterface* skse)
{
    SKSE::Init(skse);
    SKSE::AllocTrampoline(128);
    logger::info("Lustre {} loading (game {})", LUSTRE_VERSION, REL::Module::get().version().string("."));
    if (!SKSE::GetMessagingInterface()->RegisterListener(OnMessage)) {
        logger::error("Could not register for SKSE messages");
        return false;
    }
    return true;
}
