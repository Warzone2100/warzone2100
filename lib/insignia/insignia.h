// SPDX-License-Identifier: GPL-3.0-or-later WITH AdditionRef-WZ2100-GPL-3.0-Section-7-1.0-or-later

/*
	This file is part of Warzone 2100.
	Copyright (C) 2026  Warzone 2100 Project (https://github.com/Warzone2100)

	Warzone 2100 is free software: you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation, either version 3 of the License, or
	(at your option) any later version.

	Additional terms under Section 7 of the GNU General Public License
	version 3 apply to this file: version 1.0 of the Warzone 2100
	additional terms, or (at your option) any later version, as published
	by the Warzone 2100 Project. They are provided in COPYING.SECTION7 in
	the top-level directory of the source distribution. This notice must
	be kept intact.

	Warzone 2100 is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with Warzone 2100. If not, see <https://www.gnu.org/licenses/>.
*/

/** \file
 *  Identity marks (wz2100-insignia-v1): the badge and fingerprint drawn for a player's ID.
 *
 *  The specification is lib/insignia/spec/wz2100-insignia-v1.md. The tables come from
 *  lib/insignia/data/insignia-v1.json, which is built into the game, so a mark can't change with the data files.
 *  Every function here is safe to call from any thread.
 */

#ifndef __INCLUDED_LIB_INSIGNIA_INSIGNIA_H__
#define __INCLUDED_LIB_INSIGNIA_INSIGNIA_H__

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace insignia
{

typedef std::array<uint8_t, 32> Output;

/// What a mark shows. Every field indexes a table in the data.
struct Features
{
	int shape = 0;
	int division = 0;
	int charge = 0;
	int fieldColor = 0;
	int secondColor = 0;
	int chargeColor = 0;
	int count = 0;                    ///< index into the arrangements: one to four charges
	std::array<uint8_t, 8> notches = {};
	int band = 0;                     ///< 0 for no band, otherwise 1 + index into the bands
	int bandColor = -1;               ///< -1 when there is no band
	int chiefColor = 0;
	int chiefCharge = 0;

	bool operator==(Features const &o) const;
};

class Mark
{
public:
	/// The built-in v1 data. Aborts at startup if the built-in file is broken.
	static Mark const &v1();
	/// Loads a data file. Returns null and sets \p error when the file isn't valid v1 data.
	static std::unique_ptr<Mark> fromJSON(std::string const &text, std::string *error = nullptr);

	~Mark();

	/// The mark version saved marks are keyed by.
	static constexpr uint32_t version = 1;

	/// The Argon2id input for a 33-byte ID: the ID itself.
	static std::vector<uint8_t> markInput(std::vector<uint8_t> const &id);
	/// Runs Argon2id (96 MiB, a few seconds of one core). False when the memory couldn't be had.
	bool derive(std::vector<uint8_t> const &input, Output &output) const;

	Features features(Output const &output) const;
	/// The SVG text, byte for byte the same as the JavaScript library's. \p id names the clip path and gradient.
	std::string svg(Features const &f, int size = 64, std::string const &id = "wzi") const;
	/// The fingerprint ("JVLW BBYM DJXQ") from an output.
	std::string fingerprint(Output const &output) const;
	/// An English description for logs and screen readers. Not part of the derivation.
	std::string describe(Features const &f) const;
	/// log2 of the number of choices behind each feature, summed.
	double bits(Features const &f) const;

	size_t schemeCount() const;

private:
	struct Data;
	explicit Mark(std::unique_ptr<Data> data);
	std::unique_ptr<Data> d;
};

}

#endif // __INCLUDED_LIB_INSIGNIA_INSIGNIA_H__
