#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>

// Linear-light colorimetry, independent of any Windows or driver API.
// Matrices multiply column vectors: XYZ_out = matrix * XYZ_in. This differs
// from MAGCOLOREFFECT's row-vector convention; never pass one to the other.
namespace gamut
{
using Vector = std::array<double, 3>;
using Matrix = std::array<Vector, 3>;

struct Chromaticity
{
	double x, y;
};

struct Primaries
{
	Chromaticity red, green, blue, white;
};

inline constexpr Primaries SRGB { { .64, .33 }, { .30, .60 }, { .15, .06 }, { .3127, .3290 } };
inline constexpr Primaries DISPLAY_P3 { { .68, .32 }, { .265, .690 }, { .15, .06 }, { .3127, .3290 } };
inline constexpr Primaries BT2020 { { .708, .292 }, { .170, .797 }, { .131, .046 }, { .3127, .3290 } };
inline constexpr Matrix IDENTITY { Vector { 1.0, 0.0, 0.0 }, Vector { 0.0, 1.0, 0.0 }, Vector { 0.0, 0.0, 1.0 } };

inline Vector Multiply(const Matrix& matrix, const Vector& value)
{
	Vector result {};
	for (size_t row = 0; row < 3; ++row)
		for (size_t column = 0; column < 3; ++column)
			result[row] += matrix[row][column] * value[column];
	return result;
}

inline Matrix Multiply(const Matrix& first, const Matrix& second)
{
	Matrix result {};
	for (size_t row = 0; row < 3; ++row)
		for (size_t column = 0; column < 3; ++column)
			for (size_t k = 0; k < 3; ++k)
				result[row][column] += first[row][k] * second[k][column];
	return result;
}

inline Matrix Inverse(const Matrix& matrix)
{
	for (const auto& row : matrix)
		for (double value : row)
			if (!std::isfinite(value))
				throw std::invalid_argument("Nonfinite color matrix");
	const auto& a = matrix[0];
	const auto& b = matrix[1];
	const auto& c = matrix[2];
	const double determinant = a[0] * (b[1] * c[2] - b[2] * c[1]) -
	                           a[1] * (b[0] * c[2] - b[2] * c[0]) + a[2] * (b[0] * c[1] - b[1] * c[0]);
	if (!std::isfinite(determinant) || std::abs(determinant) < 1e-12)
		throw std::invalid_argument("Degenerate color primaries");
	Matrix inverse { Vector { b[1] * c[2] - b[2] * c[1], a[2] * c[1] - a[1] * c[2], a[1] * b[2] - a[2] * b[1] },
	                 Vector { b[2] * c[0] - b[0] * c[2], a[0] * c[2] - a[2] * c[0], a[2] * b[0] - a[0] * b[2] },
	                 Vector { b[0] * c[1] - b[1] * c[0], a[1] * c[0] - a[0] * c[1], a[0] * b[1] - a[1] * b[0] } };
	for (auto& row : inverse)
		for (double& value : row)
			value /= determinant;
	return inverse;
}

inline Vector ToXyz(const Chromaticity& xy)
{
	if (!std::isfinite(xy.x) || !std::isfinite(xy.y) || xy.x <= 0.0 || xy.y <= 0.0 || xy.x + xy.y > 1.0 + 1e-9)
		throw std::invalid_argument("Invalid color chromaticity");
	return { xy.x / xy.y, 1.0, (1.0 - xy.x - xy.y) / xy.y };
}

inline Matrix RgbToXyz(const Primaries& primaries)
{
	const auto red = ToXyz(primaries.red), green = ToXyz(primaries.green), blue = ToXyz(primaries.blue);
	Matrix matrix {};
	for (size_t row = 0; row < 3; ++row)
		matrix[row] = { red[row], green[row], blue[row] };
	const auto scales = Multiply(Inverse(matrix), ToXyz(primaries.white));
	for (size_t column = 0; column < 3; ++column)
	{
		if (scales[column] <= 0.0)
			throw std::invalid_argument("The white point is outside the primary triangle");
		for (size_t row = 0; row < 3; ++row)
			matrix[row][column] *= scales[column];
	}
	return matrix;
}

// Reduce color toward a neutral with the same Y luminance. A strong,
// nonsingular transform helps verify that the display applies MHC2 matrices.
inline Matrix DesaturationXyz(const Chromaticity& white, double strength)
{
	if (!std::isfinite(strength) || strength < 0.0 || strength > 1.0)
		throw std::invalid_argument("Desaturation strength must be between zero and one");
	const auto neutral = ToXyz(white);
	auto matrix = IDENTITY;
	for (size_t row = 0; row < 3; ++row)
		for (size_t column = 0; column < 3; ++column)
			matrix[row][column] = (1.0 - strength) * IDENTITY[row][column] +
				strength * (column == 1 ? neutral[row] : 0.0);
	return matrix;
}

// Intentionally expand colors toward wider primaries, preserving neutrals.
inline Matrix ExpansionXyz(const Primaries& source, const Primaries& destination, double strength)
{
	if (!std::isfinite(strength) || strength < 0.0 || strength > 1.0)
		throw std::invalid_argument("Expansion strength must be between zero and one");
	if (std::abs(source.white.x - destination.white.x) > 1e-8 ||
	    std::abs(source.white.y - destination.white.y) > 1e-8)
		throw std::invalid_argument("Gamut expansion needs a shared white point");
	const auto source_xyz = RgbToXyz(source), destination_xyz = RgbToXyz(destination);
	auto expanded_xyz = source_xyz;
	for (size_t row = 0; row < 3; ++row)
		for (size_t column = 0; column < 3; ++column)
			expanded_xyz[row][column] += strength * (destination_xyz[row][column] - source_xyz[row][column]);
	return Multiply(expanded_xyz, Inverse(source_xyz));
}

// For an HDR wire whose RGB-to-XYZ conversion Windows manages, MHC2 needs
// only ExpansionXyz(), not these surrounding source and wire conversions.
inline Matrix ExpansionToWire(const Primaries& source, const Primaries& destination,
	                         const Primaries& wire, double strength)
{
	return Multiply(Inverse(RgbToXyz(wire)), Multiply(ExpansionXyz(source, destination, strength), RgbToXyz(source)));
}

// Even Display P3 has a tiny red corner outside the BT.2020 triangle. Limit
// a matrix-only expansion before any RGB coefficient becomes negative; with
// unit row sums this keeps the entire normalized source RGB cube in range.
inline double MaximumWireStrength(const Primaries& source, const Primaries& destination, const Primaries& wire)
{
	const auto baseline = ExpansionToWire(source, destination, wire, 0.0);
	const auto expanded = ExpansionToWire(source, destination, wire, 1.0);
	double maximum = 1.0;
	for (size_t row = 0; row < 3; ++row)
		for (size_t column = 0; column < 3; ++column)
		{
			const double initial = baseline[row][column];
			if (initial < -1e-10)
				throw std::invalid_argument("Source gamut already exceeds the wire gamut");
			const double change = expanded[row][column] - initial;
			if (change < -1e-12)
				maximum = std::min(maximum, std::max(0.0, initial) / -change);
		}
	return std::clamp(maximum, 0.0, 1.0);
}
}
