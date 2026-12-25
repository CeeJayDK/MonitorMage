// Fast color curves for screenshots. A table replaces pow() for every pixel.
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <exception>
#include <system_error>
#include <thread>
#include <vector>

namespace pixel_codes
{
// Straight lines between points placed by the float's own exponent and top seven
// mantissa bits, so shadows are as exact as highlights. Within one code of the curve.
class Table
{
	static constexpr float LOWEST = 0x1p-48f; // PQ and sRGB both round to code 0 here
	std::vector<float> _codes;

	static std::uint32_t Bits(float value)
	{
		std::uint32_t bits;
		std::memcpy(&bits, &value, sizeof(bits));
		return bits;
	}

public:
	// The curve maps 0..1 to 0..1, scale is the highest code.
	template <typename Curve>
	Table(Curve curve, double scale)
	{
		for (std::uint32_t bits = Bits(LOWEST); bits <= Bits(1.0f) + 0x10000; bits += 0x10000)
		{
			float x;
			std::memcpy(&x, &bits, sizeof(x));
			_codes.push_back(static_cast<float>(curve(std::min(1.0, static_cast<double>(x))) * scale));
		}
	}

	// Clamps to 0..1. NaN becomes 0.
	std::uint32_t operator()(float x) const
	{
		x = x > LOWEST ? std::min(x, 1.0f) : LOWEST;
		const std::uint32_t position = Bits(x) - Bits(LOWEST), i = position >> 16;
		return static_cast<std::uint32_t>(_codes[i] + (_codes[i + 1] - _codes[i]) *
			(static_cast<float>(position & 0xFFFF) * 0x1p-16f) + .5f);
	}
};

inline constexpr size_t MAX_THREADS = 4;

// Runs work(begin, end) over 0..count on up to four threads. Rethrow failures after joining all workers.
template <typename Work>
void Parallel(size_t count, const Work& work)
{
	const size_t parts = std::min(count, std::clamp<size_t>(std::thread::hardware_concurrency(), 1, MAX_THREADS));
	if (parts < 2)
	{
		work(0, count);
		return;
	}
	std::array<std::exception_ptr, MAX_THREADS> errors {};
	const auto run = [&](size_t part)
	{
		try
		{
			work(count * part / parts, count * (part + 1) / parts);
		}
		catch (...)
		{
			errors[part] = std::current_exception();
		}
	};
	std::array<std::thread, MAX_THREADS> threads;
	size_t started = 1;
	try
	{
		for (; started < parts; ++started)
			threads[started] = std::thread(run, started);
	}
	catch (const std::system_error&)
	{
		// If Windows cannot start another worker, finish its share locally.
		for (size_t part = started; part < parts; ++part)
			run(part);
	}
	run(0);
	for (auto& thread : threads)
		if (thread.joinable())
			thread.join();
	for (const auto& error : errors)
		if (error)
			std::rethrow_exception(error);
}
}
