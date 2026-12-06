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
#ifndef _point_tree_h
#define _point_tree_h

#include "lib/framework/types.h"

#include <vector>
#include <algorithm>
#include <array>

class PointTree
{
public:
	typedef std::vector<void *> ResultVector;
	typedef std::vector<unsigned> IndexVector;
	class Filter  ///< Filters are invalidated when modifying the PointTree.
	{
	public:
		Filter() : data(1) {}  ///< Must be reset before use.
		Filter(PointTree const &pointTree) : data(pointTree.points.size() + 1) {}
		void reset(PointTree const &pointTree)
		{
			data.assign(pointTree.points.size() + 1, 0);
		}
		void erase(unsigned index)
		{
			data[index] = std::max(data[index], 1u);    ///< Erases the point from query results using the filter.
		}

	private:
		friend class PointTree;

		typedef std::vector<unsigned> Data;

		Data data;
	};

	void insert(void *pointData, int32_t x, int32_t y);                       ///< Inserts a point into the point tree.
	void clear();                                                             ///< Clears the PointTree.
	void sort();                                                              ///< Must be done between inserting and querying, to get meaningful results.
	/// Returns all points less than or equal to radius from (x, y), possibly plus some extra nearby points.
	/// (More specifically, returns all objects in a square with edge length 2*radius.)
	/// Note: Not thread safe, because it modifies lastQueryResults.
	ResultVector &query(int32_t x, int32_t y, uint32_t radius);
	/// Returns all points which have not been filtered away, less than or equal to radius from (x, y), possibly plus some extra nearby points.
	/// (More specifically, returns objects in a square with edge length 2*radius.)
	/// Note: Not thread safe, because it modifies lastQueryResults, lastFilteredQueryIndices and the internal filter representation for faster lookups.
	ResultVector &query(Filter &filter, int32_t x, int32_t y, uint32_t radius);
	/// Returns all points which have not been filtered away within given rectangle. See function above on thread safety.
	ResultVector &query(int32_t x, int32_t y, uint32_t x2, uint32_t y2);
	/// As query(x, y, radius), also filling lastQueryKeys with each result's stored key, in step with lastQueryResults
	/// (see mapgrid's gridSubQuery()).
	ResultVector &queryWithKeys(int32_t x, int32_t y, uint32_t radius);

	typedef std::vector<uint64_t> KeyVector;

	/// The test queryMaybeFilter() applies to each point's stored key, for the square [minXo, maxXo] x [minYo, maxYo]
	/// in world coordinates (inclusive). Arguments in queryMaybeFilter()'s order.
	static inline bool keyInSquare(uint64_t key, int32_t minXo, int32_t minYo, int32_t maxXo, int32_t maxYo)
	{
		// The expanded coordinates compare in the same order as the originals. Keep in step with queryMaybeFilter().
		uint64_t px = key & 0xAAAAAAAAAAAAAAAAULL;
		uint64_t py = key & 0x5555555555555555ULL;
		return px >= expandX(minXo) && px <= expandX(maxXo) && py >= expandY(minYo) && py <= expandY(maxYo);
	}

	ResultVector lastQueryResults;
	IndexVector lastFilteredQueryIndices;
	KeyVector lastQueryKeys;  ///< filled by queryWithKeys()

private:
	typedef std::pair<uint64_t, void *> Point;
	typedef std::vector<Point> Vector;

	// Morton key construction. Expands bit pattern abcd efgh to 0a0b 0c0d 0e0f 0g0h, then interleaves x
	// (odd bits) and y (even bits), after adding 0x80000000u to both to make their ranges unsigned.
	static inline uint64_t expand(uint32_t x)
	{
		uint64_t r = x;
		r = (r | r << 16) & 0x0000FFFF0000FFFFULL;
		r = (r | r << 8)  & 0x00FF00FF00FF00FFULL;
		r = (r | r << 4)  & 0x0F0F0F0F0F0F0F0FULL;
		r = (r | r << 2)  & 0x3333333333333333ULL;
		r = (r | r << 1)  & 0x5555555555555555ULL;
		return r;
	}
	static inline uint64_t expandX(int32_t x) { return expand(x + 0x80000000u) << 1; }
	static inline uint64_t expandY(int32_t y) { return expand(y + 0x80000000u); }
	static inline uint64_t interleave(int32_t x, int32_t y) { return expandX(x) | expandY(y); }

	/// filter is null exactly when !IsFiltered. RecordKeys also fills lastQueryKeys.
	template<bool IsFiltered, bool RecordKeys>
	ResultVector &queryMaybeFilter(Filter *filter, int32_t minXo, int32_t minYo, int32_t maxXo, int32_t maxYo);

	Vector points;

	// sort() is a least significant digit radix sort over the keys, SORT_DIGIT_BITS bits a pass.
	static constexpr unsigned SORT_DIGIT_BITS = 11;
	static constexpr unsigned SORT_BUCKETS = 1u << SORT_DIGIT_BITS;
	static constexpr unsigned SORT_PASSES = (64 + SORT_DIGIT_BITS - 1) / SORT_DIGIT_BITS;
	std::array<std::array<uint32_t, SORT_BUCKETS>, SORT_PASSES> sortCounts;  ///< sort()'s digit histograms (48 KiB)
	Vector sortScratch;  ///< sort()'s second buffer
};

#endif //_point_tree_h
