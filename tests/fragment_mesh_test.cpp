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

// Unit tests for cutting a surface into solid chunks (src/fragment_mesh.cpp).
// Subdividing must keep a closed surface closed and its area, clusters must cover every triangle once,
// and thickened patches must be closed slabs facing in, as models do, with the expected volume.
// Build with -DWZ_BUILD_FRAGMENT_MESH_TEST=ON (target: fragment_mesh_test). Exits nonzero on failure.

#include "src/fragment_mesh.h"

#include <cmath>
#include <cstdio>
#include <map>
#include <utility>

#include <glm/geometric.hpp>

static int failures = 0;
static int checks = 0;

static void check(bool ok, const char *what)
{
	++checks;
	if (!ok)
	{
		++failures;
		std::printf("FAIL: %s\n", what);
	}
}

/// A box from the origin to `size`, its triangles facing out
static FragmentMesh box(const glm::vec3& size)
{
	FragmentMesh mesh;
	for (int i = 0; i < 8; ++i)
	{
		mesh.points.push_back(glm::vec3((i & 1) ? size.x : 0.f, (i & 2) ? size.y : 0.f, (i & 4) ? size.z : 0.f));
	}
	// Each face as four corners going around it, then turned to face in, as model polygons do
	const int faces[6][4] = {{0, 2, 3, 1}, {4, 5, 7, 6}, {0, 1, 5, 4}, {2, 6, 7, 3}, {0, 4, 6, 2}, {1, 3, 7, 5}};
	const glm::vec3 middle = 0.5f * size;
	for (const auto& f : faces)
	{
		for (int half = 0; half < 2; ++half)
		{
			FragmentTriangle t;
			t.corner = {static_cast<uint32_t>(f[0]), static_cast<uint32_t>(f[1 + half]), static_cast<uint32_t>(f[2 + half])};
			t.uv = {glm::vec2(0.f), glm::vec2(1.f, 0.f), glm::vec2(1.f)};
			const glm::vec3 centroid = (mesh.points[t.corner[0]] + mesh.points[t.corner[1]] + mesh.points[t.corner[2]]) / 3.f;
			if (glm::dot(fragmentFacing(mesh, t), centroid - middle) > 0.f)
			{
				std::swap(t.corner[1], t.corner[2]);
			}
			mesh.triangles.push_back(t);
		}
	}
	return mesh;
}

/// Closed and consistently wound: every directed edge appears once, and so does its reverse
static bool closed(const FragmentMesh& mesh)
{
	std::map<std::pair<uint32_t, uint32_t>, int> directed;
	for (const FragmentTriangle& t : mesh.triangles)
	{
		for (int e = 0; e < 3; ++e)
		{
			++directed[{t.corner[e], t.corner[(e + 1) % 3]}];
		}
	}
	for (const auto& entry : directed)
	{
		auto reverse = directed.find({entry.first.second, entry.first.first});
		if (entry.second != 1 || reverse == directed.end() || reverse->second != 1)
		{
			return false;
		}
	}
	return true;
}

/// Watertight: every directed edge appears as often as its reverse. A group whose triangles touch at a single point
/// is solid but not a manifold, so its point has more than one edge pair.
static bool watertight(const FragmentMesh& mesh)
{
	std::map<std::pair<uint32_t, uint32_t>, int> directed;
	for (const FragmentTriangle& t : mesh.triangles)
	{
		for (int e = 0; e < 3; ++e)
		{
			++directed[{t.corner[e], t.corner[(e + 1) % 3]}];
		}
	}
	for (const auto& entry : directed)
	{
		auto reverse = directed.find({entry.first.second, entry.first.first});
		if (reverse == directed.end() || reverse->second != entry.second)
		{
			return false;
		}
	}
	return true;
}

/// Enclosed volume, positive when the triangles face in
static float volume(const FragmentMesh& mesh)
{
	float v = 0.f;
	for (const FragmentTriangle& t : mesh.triangles)
	{
		const glm::vec3& a = mesh.points[t.corner[0]];
		const glm::vec3& b = mesh.points[t.corner[1]];
		const glm::vec3& c = mesh.points[t.corner[2]];
		v += glm::dot(a, glm::cross(b, c)) / 6.f; // fragmentFacing() winds the other way from cross(b - a, c - a)
	}
	return v;
}

static float longestEdge(const FragmentMesh& mesh)
{
	float longest = 0.f;
	for (const FragmentTriangle& t : mesh.triangles)
	{
		for (int e = 0; e < 3; ++e)
		{
			longest = std::max(longest, glm::distance(mesh.points[t.corner[e]], mesh.points[t.corner[(e + 1) % 3]]));
		}
	}
	return longest;
}

int main()
{
	const FragmentMesh cube = box(glm::vec3(100.f, 60.f, 40.f));
	check(closed(cube), "the test box is closed");
	check(std::fabs(volume(cube) - 240000.f) < 1.f, "the test box faces in");

	// Subdividing
	const FragmentMesh fine = fragmentSubdivide(cube, 12.f);
	check(longestEdge(fine) <= 12.f + 1e-3f, "no edge is longer than the limit");
	check(closed(fine), "subdividing keeps the box closed");
	check(std::fabs(fragmentArea(fine) - fragmentArea(cube)) < 0.5f, "subdividing keeps the area");
	check(std::fabs(volume(fine) - volume(cube)) < 1.f, "subdividing keeps the winding");
	check(fragmentSubdivide(cube, 1000.f).triangles.size() == cube.triangles.size(), "short edges stay whole");
	for (const FragmentTriangle& t : fine.triangles)
	{
		for (const glm::vec2& uv : t.uv)
		{
			check(uv.x >= -1e-6f && uv.x <= 1.f + 1e-6f && uv.y >= -1e-6f && uv.y <= 1.f + 1e-6f, "texture coordinates stay within the corners'");
		}
	}

	// Clustering
	const auto groups = fragmentClusters(fine, 20);
	check(groups.size() == 20, "every seed gets triangles");
	std::vector<int> seen(fine.triangles.size(), 0);
	for (const auto& group : groups)
	{
		check(!group.empty(), "no group is empty");
		for (uint32_t i : group)
		{
			++seen[i];
		}
	}
	bool once = true;
	for (int s : seen)
	{
		once = once && (s == 1);
	}
	check(once, "every triangle is in exactly one group");
	check(fragmentClusters(fine, 100000).size() <= fine.triangles.size(), "more seeds than triangles is capped");
	check(fragmentClusters(FragmentMesh(), 5).empty(), "an empty mesh has no groups");

	// Thickening one face of the box into a slab
	std::vector<uint32_t> top;
	for (uint32_t i = 0; i < fine.triangles.size(); ++i)
	{
		const FragmentTriangle& t = fine.triangles[i];
		if (fine.points[t.corner[0]].y > 59.f && fine.points[t.corner[1]].y > 59.f && fine.points[t.corner[2]].y > 59.f)
		{
			top.push_back(i);
		}
	}
	const FragmentMesh face = fragmentPatch(fine, top);
	check(std::fabs(fragmentArea(face) - 4000.f) < 0.5f, "the patch is the top face");
	const FragmentMesh slab = fragmentThicken(face, 5.f);
	check(closed(slab), "a thickened patch is closed");
	check(std::fabs(volume(slab) - 20000.f) < 1.f, "a thickened patch faces in and is as thick as asked");
	bool backInside = true;
	for (const glm::vec3& point : slab.points)
	{
		backInside = backInside && point.y > 54.9f && point.y < 60.1f;
	}
	check(backInside, "a thickened patch's back is pushed into the model");

	// Every group of the box, thickened, is a closed slab facing in
	bool allClosed = true;
	bool allIn = true;
	for (const auto& group : groups)
	{
		const FragmentMesh chunk = fragmentThicken(fragmentPatch(fine, group), 3.f);
		allClosed = allClosed && watertight(chunk);
		allIn = allIn && volume(chunk) > 0.f;
	}
	check(allClosed, "every thickened group is watertight");
	check(allIn, "every thickened group faces in");

	// Normals point out of the model: a triangle without its own takes its face's
	auto near = [](const glm::vec3& a, const glm::vec3& b) { return glm::distance(a, b) < 1e-3f; };
	const FragmentTriangle& first = cube.triangles.front();
	check(near(fragmentNormal(cube, first, 0), -glm::normalize(fragmentFacing(cube, first))), "a triangle without normals takes its face's");
	check(near(fragmentShownNormal(cube, first, 0), fragmentNormal(cube, first, 0)), "a triangle shows its own surface");

	// A box with a normal at each corner, bent outward on the top face, keeps them through subdividing
	FragmentMesh bent = cube;
	for (FragmentTriangle& t : bent.triangles)
	{
		const glm::vec3 out = -glm::normalize(fragmentFacing(bent, t));
		for (int k = 0; k < 3; ++k)
		{
			const glm::vec3 p = bent.points[t.corner[k]];
			t.normal[k] = (out.y > 0.5f) ? glm::normalize(out + glm::vec3(p.x / 100.f - 0.5f, 0.f, 0.f)) : out;
		}
	}
	const FragmentMesh bentFine = fragmentSubdivide(bent, 12.f);
	bool unit = true;
	bool between = true;
	for (const FragmentTriangle& t : bentFine.triangles)
	{
		const glm::vec3 out = -glm::normalize(fragmentFacing(bentFine, t));
		for (int k = 0; k < 3; ++k)
		{
			const glm::vec3 p = bentFine.points[t.corner[k]];
			const glm::vec3 expected = (out.y > 0.5f) ? glm::normalize(out + glm::vec3(p.x / 100.f - 0.5f, 0.f, 0.f)) : out;
			unit = unit && std::fabs(glm::length(t.normal[k]) - 1.f) < 1e-4f;
			between = between && glm::dot(t.normal[k], expected) > 0.995f;
		}
	}
	check(unit, "subdivided normals are unit length");
	check(between, "subdivided normals are between those of the corners");

	// A slab's front keeps its normals and shows itself, its back faces away from the front it shows,
	// and its sides are at right angles to the front they show
	std::vector<uint32_t> bentTop;
	for (uint32_t i = 0; i < bentFine.triangles.size(); ++i)
	{
		if (-glm::normalize(fragmentFacing(bentFine, bentFine.triangles[i])).y > 0.5f)
		{
			bentTop.push_back(i);
		}
	}
	const FragmentMesh bentFace = fragmentPatch(bentFine, bentTop);
	const FragmentMesh bentSlab = fragmentThicken(bentFace, 5.f);
	bool frontKeeps = !bentFace.triangles.empty();
	bool backOpposite = true;
	bool sidesAcross = true;
	for (size_t i = 0; i < bentSlab.triangles.size(); ++i)
	{
		const FragmentTriangle& t = bentSlab.triangles[i];
		for (int k = 0; k < 3; ++k)
		{
			const glm::vec3 normal = fragmentNormal(bentSlab, t, k);
			const glm::vec3 shown = fragmentShownNormal(bentSlab, t, k);
			if (i < bentFace.triangles.size())
			{
				frontKeeps = frontKeeps && near(normal, bentFace.triangles[i].normal[k]) && near(shown, normal);
			}
			else if (i < 2 * bentFace.triangles.size())
			{
				backOpposite = backOpposite && near(normal, glm::vec3(0.f, -1.f, 0.f)) && glm::dot(shown, normal) < -0.8f;
			}
			else
			{
				sidesAcross = sidesAcross && std::fabs(normal.y) < 1e-3f && std::fabs(glm::dot(shown, glm::vec3(0.f, 1.f, 0.f))) > 0.8f;
			}
		}
	}
	check(frontKeeps, "a slab's front keeps its normals");
	check(backOpposite, "a slab's back faces away from the front it shows");
	check(sidesAcross, "a slab's sides are at right angles to the front they show");

	// Simplifying: a flat patch with texture coordinates that follow its position loses its inner triangles,
	// stays flat and keeps its texture where it was
	auto plane = [](float size, int cells, auto uvOf) {
		FragmentMesh mesh;
		for (int y = 0; y <= cells; ++y)
		{
			for (int x = 0; x <= cells; ++x)
			{
				mesh.points.push_back(glm::vec3(size * x / cells, 0.f, size * y / cells));
			}
		}
		for (int y = 0; y < cells; ++y)
		{
			for (int x = 0; x < cells; ++x)
			{
				const uint32_t a = static_cast<uint32_t>(y * (cells + 1) + x);
				const uint32_t quad[2][3] = {{a, a + 1, a + static_cast<uint32_t>(cells) + 2}, {a, a + static_cast<uint32_t>(cells) + 2, a + static_cast<uint32_t>(cells) + 1}};
				for (const auto& corners : quad)
				{
					FragmentTriangle t;
					t.corner = {corners[0], corners[1], corners[2]};
					for (int k = 0; k < 3; ++k)
					{
						t.uv[k] = uvOf(mesh.points[t.corner[k]], mesh.points[t.corner[0]]);
					}
					t.source = static_cast<uint32_t>(mesh.triangles.size());
					mesh.triangles.push_back(t);
				}
			}
		}
		return mesh;
	};
	auto linearUv = [](const glm::vec3& p, const glm::vec3&) { return glm::vec2(p.x / 400.f, p.z / 400.f); };
	const FragmentMesh flat = plane(60.f, 10, linearUv);
	const FragmentMesh flatSimple = fragmentSimplify(flat, 2, 0.5f);
	check(flatSimple.triangles.size() <= 4, "a flat patch simplifies to a few triangles");
	check(std::fabs(fragmentArea(flatSimple) - fragmentArea(flat)) < 0.01f * fragmentArea(flat), "a simplified flat patch keeps its area");
	bool flatStays = true;
	bool uvStays = true;
	bool sourcesValid = true;
	for (const FragmentTriangle& t : flatSimple.triangles)
	{
		sourcesValid = sourcesValid && t.source < flat.triangles.size();
		for (int k = 0; k < 3; ++k)
		{
			const glm::vec3& p = flatSimple.points[t.corner[k]];
			flatStays = flatStays && std::fabs(p.y) < 1e-4f;
			uvStays = uvStays && glm::distance(t.uv[k], linearUv(p, p)) < 1e-5f;
		}
	}
	check(flatStays, "a simplified flat patch stays flat");
	check(uvStays, "a simplified flat patch keeps its texture where it was");
	check(sourcesValid, "simplified triangles keep the polygon they came from");
	check(fragmentSimplify(flat, flat.triangles.size(), 0.5f).triangles.size() == flat.triangles.size(), "a patch already small enough is kept");

	// Two texture charts meeting along x = 30: the seam stays, each triangle keeps one chart's mapping,
	// and the patch still closes into a slab
	auto chartUv = [](const glm::vec3& p, int chart) { return chart == 0 ? glm::vec2(p.x / 400.f, p.z / 400.f) : glm::vec2(0.5f + p.z / 400.f, 0.5f + p.x / 400.f); };
	FragmentMesh charts = plane(60.f, 10, [](const glm::vec3& p, const glm::vec3&) { return glm::vec2(p.x, p.z); });
	for (FragmentTriangle& t : charts.triangles)
	{
		const glm::vec3 centroid = (charts.points[t.corner[0]] + charts.points[t.corner[1]] + charts.points[t.corner[2]]) / 3.f;
		const int chart = centroid.x < 30.f ? 0 : 1;
		for (int k = 0; k < 3; ++k)
		{
			t.uv[k] = chartUv(charts.points[t.corner[k]], chart);
		}
	}
	const FragmentMesh chartsSimple = fragmentSimplify(charts, 2, 0.5f);
	bool oneChart = true;
	for (const FragmentTriangle& t : chartsSimple.triangles)
	{
		const glm::vec3 centroid = (chartsSimple.points[t.corner[0]] + chartsSimple.points[t.corner[1]] + chartsSimple.points[t.corner[2]]) / 3.f;
		const int chart = centroid.x < 30.f ? 0 : 1;
		for (int k = 0; k < 3; ++k)
		{
			oneChart = oneChart && glm::distance(t.uv[k], chartUv(chartsSimple.points[t.corner[k]], chart)) < 1e-5f;
		}
	}
	check(chartsSimple.triangles.size() < charts.triangles.size() / 4, "a patch of two charts still simplifies");
	check(oneChart, "a texture seam stays where it was");
	check(closed(fragmentThicken(chartsSimple, 3.f)), "a simplified patch with a seam still closes into a slab");

	// A crease is kept within the error: no triangle bridges the two halves of a patch folded along x = 30
	FragmentMesh folded = plane(60.f, 10, linearUv);
	for (glm::vec3& p : folded.points)
	{
		p.y = std::max(0.f, p.x - 30.f);
	}
	const FragmentMesh foldedSimple = fragmentSimplify(folded, 2, 0.1f);
	bool noBridge = true;
	for (const FragmentTriangle& t : foldedSimple.triangles)
	{
		bool left = false, right = false;
		for (int k = 0; k < 3; ++k)
		{
			const float x = foldedSimple.points[t.corner[k]].x;
			left = left || x < 29.99f;
			right = right || x > 30.01f;
		}
		noBridge = noBridge && !(left && right);
	}
	check(foldedSimple.triangles.size() < folded.triangles.size() / 4, "a folded patch still simplifies");
	check(noBridge, "a crease stays within the error");

	// Normals from the file are kept and stay unit length
	FragmentMesh withNormals = flat;
	for (FragmentTriangle& t : withNormals.triangles)
	{
		t.normal = {glm::vec3(0.f, 1.f, 0.f), glm::vec3(0.f, 1.f, 0.f), glm::vec3(0.f, 1.f, 0.f)};
	}
	const FragmentMesh withNormalsSimple = fragmentSimplify(withNormals, 2, 0.5f);
	bool normalsKept = !withNormalsSimple.triangles.empty();
	for (const FragmentTriangle& t : withNormalsSimple.triangles)
	{
		for (int k = 0; k < 3; ++k)
		{
			normalsKept = normalsKept && glm::distance(t.normal[k], glm::vec3(0.f, 1.f, 0.f)) < 1e-5f;
		}
	}
	check(normalsKept, "simplified triangles keep their normals");

	std::printf("%d checks, %d failures\n", checks, failures);
	return failures == 0 ? 0 : 1;
}
