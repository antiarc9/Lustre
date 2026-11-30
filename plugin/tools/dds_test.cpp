// Offline check of Lustre::Dds::DecodeMask: dds_test <in.dds> <out.pgm>  (writes the 256x256 mask as a grey PGM)
#include "Dds.h"

#include <cstdio>
#include <fstream>
#include <iterator>

int main(int argc, char** argv)
{
    if (argc < 3) return 2;
    std::ifstream in(argv[1], std::ios::binary);
    std::vector<std::uint8_t> file((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::vector<float> mask;
    std::string info;
    const bool ok = Lustre::Dds::DecodeMask(file, 256, mask, info);
    std::printf("%s: %s\n", ok ? "ok" : "FAILED", info.c_str());
    if (!ok) return 1;
    float lo = 1, hi = 0, sum = 0;
    for (float v : mask) lo = v < lo ? v : lo, hi = v > hi ? v : hi, sum += v;
    std::printf("mask min %.3f max %.3f mean %.3f\n", lo, hi, sum / static_cast<float>(mask.size()));
    std::ofstream out(argv[2], std::ios::binary);
    out << "P5\n256 256\n255\n";
    for (float v : mask) out.put(static_cast<char>(static_cast<unsigned char>(v * 255.0f + 0.5f)));
    return 0;
}
