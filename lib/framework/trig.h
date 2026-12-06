/*
	This file is part of Warzone 2100.
	Copyright (C) 1999-2004  Eidos Interactive
	Copyright (C) 2005-2020  Warzone 2100 Project

	Warzone 2100 is free software; you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation; either version 2 of the License, or
	(at your option) any later version.

	Warzone 2100 is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with Warzone 2100; if not, write to the Free Software
	Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301 USA
*/
/**
 * @file
 *
 * Interface to trig lookup tables.
 */

#ifndef _trig_h
#define _trig_h

#include "frame.h"

#include <cmath>
#include <cstdint>

/* Initialise the Trig tables */
bool trigInitialise();

// Deterministic trig functions.
WZ_DECL_PURE int32_t iSin(uint16_t a);               ///< Returns sin(a*2π >> 16) << 16, rounded to nearest integer. Used as the x component in this game.
WZ_DECL_PURE int32_t iCos(uint16_t a);               ///< Returns cos(a*2π >> 16) << 16, rounded to nearest integer. Used as the y component in this game.
WZ_DECL_PURE int32_t iSinR(uint16_t a, int32_t r);   ///< Returns r*sin(a*2π >> 16), with up to 16 bits precision.
WZ_DECL_PURE int32_t iCosR(uint16_t a, int32_t r);   ///< Returns r*cos(a*2π >> 16), with up to 16 bits precision.
WZ_DECL_PURE int32_t iSinSR(int32_t a, int32_t s, int32_t r);  ///< Returns r*sin(a*2π/s), with up to 16 bits precision.
WZ_DECL_PURE int32_t iCosSR(int32_t a, int32_t s, int32_t r);  ///< Returns r*cos(a*2π/s), with up to 16 bits precision.
WZ_DECL_PURE uint16_t iAtan2(int32_t s, int32_t c);  ///< Returns atan2(s, c)/2π << 16, with a small ±1.5 platform-independent error. Used as atan2(x, y) in this game.

/// Returns √(n), rounded down, in every floating-point environment.
///
/// sqrt() only provides the estimate. The integer correction makes the result floor(sqrt(n)) whatever the
/// rounding mode (a per-thread setting, which may differ between clients) or excess precision.
/// trigInitialise() checks it at startup, under each directed rounding mode.
static inline int32_t i64Sqrt(uint64_t n)
{
	uint64_t r;
	if (sizeof(void *) > 4)
	{
		r = (uint64_t) std::sqrt((double)n);     // Calculate square root, usually rounded down. Excess precision may result in rounding down instead of up, which is fine.
	}
	else
	{
		// Bad compiler workaround. On some compilers, sqrt() seems to have somehow been taking 64-bit doubles and returning 80-bit doubles, breaking expected rounding behaviour.
		r = (uint64_t) std::sqrt((long double)n);  // Calculate square root, usually rounded down. Excess precision may result in rounding down instead of up, which is fine.
	}

	// Correct for different rounding & precision
	// See: https://codereview.stackexchange.com/questions/69069/computing-the-square-root-of-a-64-bit-integer
	if (r > UINT32_MAX)
	{
		r = UINT32_MAX;
	}
	while (r * r > n)
	{
		r--;
	}
	while (n - r * r > r * 2)
	{
		r++;
	}

#if defined(DEBUG)
	// The loops above establish this.
	ASSERT((int64_t)(r * r - n) <= 0 && (int64_t)((r + 1) * (r + 1) - n) > 0, "Too badly broken sqrt function, i64Sqrt(%" PRIu64") = %" PRIu64".", n, r);
#endif

	return static_cast<int32_t>(r);
}

/// Returns √(n), rounded down.
///
/// Needs no correction: every root here is below 2^16, where √((s+1)² - 1) is more than 2^-17 below s+1,
/// beyond any rounding of a correctly rounded sqrt. trigInitialise() checks this at startup.
static inline int32_t iSqrt(uint32_t n)
{
	uint32_t r = (uint32_t) std::sqrt((double)n);

#if defined(DEBUG)
	// Check that we got the right result.
	ASSERT((int32_t)(r * r - n) <= 0 && (int32_t)((r + 1) * (r + 1) - n) > 0, "Too badly broken sqrt function, iSqrt(%u) = %u.", (unsigned)n, (unsigned)r);
#endif

	return r;
}

/// Returns √(x² + y²), rounded down. In case of overflow, returns correct result cast to (int32_t).
static inline int32_t iHypot(int32_t x, int32_t y)
{
	return i64Sqrt((uint64_t)x * x + (uint64_t)y * y); // Casting from int32_t to uint64_t does sign extend.
}

/// Returns √(x² + y² + z²), rounded down. In case of overflow, returns correct result cast to (int32_t).
static inline int32_t iHypot3(int32_t x, int32_t y, int32_t z)
{
	return i64Sqrt((uint64_t)x * x + (uint64_t)y * y + (uint64_t)z * z); // Casting from int32_t to uint64_t does sign extend.
}

/// Returns the given angle, wrapped to the range [-180°; 180°) = [-32768; 32767].
static inline WZ_DECL_CONST int32_t angleDelta(int32_t a)
{
	return (int16_t)a;  // Cast wrapping intended.
}

#endif
