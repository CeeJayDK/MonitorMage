// PNG files with fpnge. It is built twice: for AVX2, and for any x64 CPU.
#include "screenshot.h"
#include "pixel_codes.h"
#include "hdr_icc_profile.h"
#include "third_party/fpnge/fpnge.h"
#include <cstring>
#include <intrin.h>
#include <memory>

extern "C" decltype(FPNGEEncode) FPNGEEncode_avx2, FPNGEEncode_sse2;

namespace screenshot
{
bool CanUseAvx2()
{
	static const bool available = [] {
		int regs[4] {};
		__cpuid(regs, 0);
		if (regs[0] < 7 || !IsProcessorFeaturePresent(PF_AVX2_INSTRUCTIONS_AVAILABLE)) return false;
		__cpuid(regs, 1);
		constexpr int required = (1 << 1) | (1 << 12) | (1 << 19); // PCLMUL, FMA, SSE4.1
		if ((regs[2] & required) != required) return false;
		__cpuidex(regs, 7, 0);
		return (regs[1] & (1 << 8)) != 0; // BMI2
	}();
	return available;
}

std::vector<std::uint8_t> EncodeLevel4(const Image& image, const void* rgb, bool hdr, bool avx2)
{
	FPNGEOptions options {};
	FPNGEFillOptions(&options, 4, hdr ? FPNGE_CICP_PQ : FPNGE_CICP_NONE);
	options.byte_order = FPNGE_ENDIAN_NATIVE;
	options.num_threads = pixel_codes::MAX_THREADS;
	// HDR pictures get an ICC profile and BT.2020 chromaticities beside the cICP tag.
	static const auto profile = [] {
		constexpr char name[] = "RGB_D65_202_Rel_PeQ";
		std::array<char, sizeof(name) + 1 + sizeof(ICC_RGB_D65_202_Rel_PeQ)> bytes {};
		std::memcpy(bytes.data(), name, sizeof(name));
		std::memcpy(bytes.data() + sizeof(name) + 1, ICC_RGB_D65_202_Rel_PeQ, sizeof(ICC_RGB_D65_202_Rel_PeQ));
		return bytes;
	}();
	static const auto chroma = [] {
		std::array<char, 32> data {};
		size_t i = 0;
		for (unsigned value : { 31270u, 32900u, 70800u, 29200u, 17000u, 79700u, 13100u, 4600u })
			for (int shift : { 24, 16, 8, 0 }) data[i++] = static_cast<char>(value >> shift);
		return data;
	}();
	const FPNGEAdditionalChunk chunks[] {
		{ { 'i','C','C','P' }, profile.data(), static_cast<int>(profile.size()) },
		{ { 'c','H','R','M' }, chroma.data(), static_cast<int>(chroma.size()) }
	};
	if (hdr)
	{
		options.num_additional_chunks = 2;
		options.additional_chunks = chunks;
	}
	const size_t bytes = hdr ? 2 : 1;
	const size_t capacity = FPNGEOutputAllocSize(bytes, 3, image.width, image.height, &options);
	if (!capacity) throw std::runtime_error("Invalid screenshot dimensions");
	// A vector would first fill all of it with zeros, 100 MB for a 4K HDR picture.
	const std::unique_ptr<std::uint8_t[]> png(new std::uint8_t[capacity]);
	const auto encode = avx2 ? FPNGEEncode_avx2 : FPNGEEncode_sse2;
	const size_t size = encode(bytes, 3, rgb, image.width, image.width * 3 * bytes, image.height,
	                              png.get(), capacity, &options);
	if (!size || size > capacity) throw std::runtime_error("The PNG image could not be created");
	return { png.get(), png.get() + size };
}
}
