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

#include "fragment_mesh.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <map>
#include <utility>

#include <glm/geometric.hpp>

#include <meshoptimizer.h>

glm::vec3 fragmentFacing(const FragmentMesh& mesh, const FragmentTriangle& triangle)
{
	const glm::vec3& a = mesh.points[triangle.corner[0]];
	const glm::vec3& b = mesh.points[triangle.corner[1]];
	const glm::vec3& c = mesh.points[triangle.corner[2]];
	return glm::cross(c - a, b - a);
}

glm::vec3 fragmentNormal(const FragmentMesh& mesh, const FragmentTriangle& triangle, int corner)
{
	if (glm::dot(triangle.normal[corner], triangle.normal[corner]) > 0.f)
	{
		return triangle.normal[corner];
	}
	const glm::vec3 facing = fragmentFacing(mesh, triangle);
	const float length = glm::length(facing);
	return (length > 0.f) ? -facing / length : glm::vec3(0.f);
}

glm::vec3 fragmentShownNormal(const FragmentMesh& mesh, const FragmentTriangle& triangle, int corner)
{
	if (glm::dot(triangle.shown[corner], triangle.shown[corner]) > 0.f)
	{
		return triangle.shown[corner];
	}
	return fragmentNormal(mesh, triangle, corner);
}

/// Between two unit normals, or zero if either is
static glm::vec3 normalBetween(const glm::vec3& a, const glm::vec3& b)
{
	const glm::vec3 sum = a + b;
	const float length = glm::length(sum);
	return (glm::dot(a, a) > 0.f && glm::dot(b, b) > 0.f && length > 1e-6f) ? sum / length : glm::vec3(0.f);
}

float fragmentArea(const FragmentMesh& mesh)
{
	float area = 0.f;
	for (const FragmentTriangle& triangle : mesh.triangles)
	{
		area += 0.5f * glm::length(fragmentFacing(mesh, triangle));
	}
	return area;
}

static std::pair<uint32_t, uint32_t> edgeKey(uint32_t a, uint32_t b)
{
	return {std::min(a, b), std::max(a, b)};
}

FragmentMesh fragmentSubdivide(const FragmentMesh& mesh, float maxEdge)
{
	FragmentMesh out = mesh;
	const float limit = maxEdge * maxEdge;
	// Each pass at least halves the longest edge, so a few passes reach any sensible limit
	for (int pass = 0; pass < 8; ++pass)
	{
		std::map<std::pair<uint32_t, uint32_t>, uint32_t> midpoints;
		for (const FragmentTriangle& triangle : out.triangles)
		{
			for (int e = 0; e < 3; ++e)
			{
				const uint32_t a = triangle.corner[e];
				const uint32_t b = triangle.corner[(e + 1) % 3];
				const glm::vec3 d = out.points[a] - out.points[b];
				if (glm::dot(d, d) > limit && midpoints.find(edgeKey(a, b)) == midpoints.end())
				{
					midpoints[edgeKey(a, b)] = static_cast<uint32_t>(out.points.size());
					out.points.push_back(0.5f * (out.points[a] + out.points[b]));
				}
			}
		}
		if (midpoints.empty())
		{
			break;
		}

		std::vector<FragmentTriangle> next;
		next.reserve(out.triangles.size() * 3);
		for (const FragmentTriangle& triangle : out.triangles)
		{
			std::array<int64_t, 3> mid = {-1, -1, -1}; // edge e runs from corner e to corner e + 1
			int splits = 0;
			for (int e = 0; e < 3; ++e)
			{
				auto found = midpoints.find(edgeKey(triangle.corner[e], triangle.corner[(e + 1) % 3]));
				if (found != midpoints.end())
				{
					mid[e] = found->second;
					++splits;
				}
			}
			if (splits == 0)
			{
				next.push_back(triangle);
				continue;
			}
			// Turn the corners so the split edges come first, keeping the winding
			int turn = 0;
			if (splits == 1)
			{
				turn = (mid[0] >= 0) ? 0 : (mid[1] >= 0) ? 1 : 2;
			}
			else if (splits == 2)
			{
				turn = (mid[2] < 0) ? 0 : (mid[0] < 0) ? 1 : 2;
			}
			// A corner of a new triangle: an old corner, or the midpoint of an edge
			struct Corner
			{
				uint32_t point;
				glm::vec2 uv;
				glm::vec3 normal;
				glm::vec3 shown;
			};
			auto corner = [&](int i) {
				const int k = (i + turn) % 3;
				return Corner{triangle.corner[k], triangle.uv[k], triangle.normal[k], triangle.shown[k]};
			};
			auto midpoint = [&](int e) {
				const Corner from = corner(e);
				const Corner to = corner((e + 1) % 3);
				return Corner{static_cast<uint32_t>(mid[(e + turn) % 3]), 0.5f * (from.uv + to.uv),
				              normalBetween(from.normal, to.normal), normalBetween(from.shown, to.shown)};
			};
			auto add = [&](const Corner& p0, const Corner& p1, const Corner& p2) {
				FragmentTriangle piece;
				piece.corner = {p0.point, p1.point, p2.point};
				piece.uv = {p0.uv, p1.uv, p2.uv};
				piece.normal = {p0.normal, p1.normal, p2.normal};
				piece.shown = {p0.shown, p1.shown, p2.shown};
				piece.source = triangle.source;
				next.push_back(piece);
			};
			const Corner a = corner(0), b = corner(1), c = corner(2);
			if (splits == 1)
			{
				add(a, midpoint(0), c);
				add(midpoint(0), b, c);
			}
			else if (splits == 2)
			{
				add(midpoint(0), b, midpoint(1));
				add(a, midpoint(0), midpoint(1));
				add(a, midpoint(1), c);
			}
			else
			{
				add(a, midpoint(0), midpoint(2));
				add(midpoint(0), b, midpoint(1));
				add(midpoint(2), midpoint(1), c);
				add(midpoint(0), midpoint(1), midpoint(2));
			}
		}
		out.triangles = std::move(next);
	}
	return out;
}

std::vector<std::vector<uint32_t>> fragmentClusters(const FragmentMesh& mesh, size_t count)
{
	const size_t n = mesh.triangles.size();
	std::vector<std::vector<uint32_t>> groups;
	if (n == 0)
	{
		return groups;
	}
	std::vector<glm::vec3> centroids(n);
	glm::vec3 middle(0.f);
	for (size_t i = 0; i < n; ++i)
	{
		const FragmentTriangle& t = mesh.triangles[i];
		centroids[i] = (mesh.points[t.corner[0]] + mesh.points[t.corner[1]] + mesh.points[t.corner[2]]) / 3.f;
		middle += centroids[i];
	}
	middle /= static_cast<float>(n);

	// The first seed is the triangle farthest from the middle, then each the one farthest from every seed so far
	const size_t seedCount = std::clamp<size_t>(count, 1, n);
	std::vector<glm::vec3> seeds;
	std::vector<float> nearest(n, FLT_MAX);
	size_t pick = 0;
	for (size_t i = 1; i < n; ++i)
	{
		if (glm::distance(centroids[i], middle) > glm::distance(centroids[pick], middle))
		{
			pick = i;
		}
	}
	while (seeds.size() < seedCount)
	{
		seeds.push_back(centroids[pick]);
		for (size_t i = 0; i < n; ++i)
		{
			nearest[i] = std::min(nearest[i], glm::distance(centroids[i], seeds.back()));
		}
		pick = static_cast<size_t>(std::max_element(nearest.begin(), nearest.end()) - nearest.begin());
	}

	groups.resize(seeds.size());
	for (size_t i = 0; i < n; ++i)
	{
		size_t best = 0;
		float bestDistance = FLT_MAX;
		for (size_t k = 0; k < seeds.size(); ++k)
		{
			const glm::vec3 d = centroids[i] - seeds[k];
			const float distance = glm::dot(d, d);
			if (distance < bestDistance)
			{
				bestDistance = distance;
				best = k;
			}
		}
		groups[best].push_back(static_cast<uint32_t>(i));
	}
	groups.erase(std::remove_if(groups.begin(), groups.end(), [](const std::vector<uint32_t>& g) { return g.empty(); }), groups.end());
	return groups;
}

FragmentMesh fragmentPatch(const FragmentMesh& mesh, const std::vector<uint32_t>& group)
{
	FragmentMesh patch;
	std::vector<int64_t> remap(mesh.points.size(), -1);
	for (uint32_t index : group)
	{
		FragmentTriangle triangle = mesh.triangles[index];
		for (uint32_t& corner : triangle.corner)
		{
			if (remap[corner] < 0)
			{
				remap[corner] = static_cast<int64_t>(patch.points.size());
				patch.points.push_back(mesh.points[corner]);
			}
			corner = static_cast<uint32_t>(remap[corner]);
		}
		patch.triangles.push_back(triangle);
	}
	return patch;
}

/// How much a shift in texture coordinates counts, in model units per whole texture: 8 texels of a 2048 texture count as a unit
static constexpr float SIMPLIFY_UV_WEIGHT = 256.f;
/// How much a turn of a normal counts, in model units per unit of difference
static constexpr float SIMPLIFY_NORMAL_WEIGHT = 4.f;

FragmentMesh fragmentSimplify(const FragmentMesh& patch, size_t targetTriangles, float maxError)
{
	if (patch.triangles.size() <= targetTriangles)
	{
		return patch;
	}

	// One vertex for each point, texture coordinate and normal used together. Vertices of the same point share a
	// position, which is how the simplifier finds seams.
	struct Vertex
	{
		glm::vec3 position;
		glm::vec2 uv;
		glm::vec3 normal;
	};
	const size_t corners = patch.triangles.size() * 3;
	std::vector<Vertex> cornerVertices(corners);
	for (size_t i = 0; i < patch.triangles.size(); ++i)
	{
		const FragmentTriangle& triangle = patch.triangles[i];
		for (int k = 0; k < 3; ++k)
		{
			cornerVertices[i * 3 + k] = {patch.points[triangle.corner[k]], triangle.uv[k], triangle.normal[k]};
		}
	}
	std::vector<unsigned int> remap(corners);
	const size_t vertexCount = meshopt_generateVertexRemap(remap.data(), static_cast<const unsigned int *>(nullptr), corners, cornerVertices.data(), corners, sizeof(Vertex));
	std::vector<Vertex> vertices(vertexCount);
	meshopt_remapVertexBuffer(vertices.data(), cornerVertices.data(), corners, sizeof(Vertex), remap.data());
	std::vector<uint32_t> point(vertexCount);
	std::vector<uint32_t> source(vertexCount);
	for (size_t i = corners; i-- > 0;)
	{
		point[remap[i]] = patch.triangles[i / 3].corner[i % 3];
		source[remap[i]] = patch.triangles[i / 3].source;
	}
	std::vector<unsigned int> indices(remap.begin(), remap.end());

	const bool normals = std::any_of(vertices.begin(), vertices.end(), [](const Vertex& v) { return glm::dot(v.normal, v.normal) > 0.f; });
	const float weights[5] = {SIMPLIFY_UV_WEIGHT, SIMPLIFY_UV_WEIGHT, SIMPLIFY_NORMAL_WEIGHT, SIMPLIFY_NORMAL_WEIGHT, SIMPLIFY_NORMAL_WEIGHT};
	std::vector<unsigned int> kept(indices.size());
	const size_t keptCount = meshopt_simplifyWithAttributes(kept.data(), indices.data(), indices.size(), &vertices[0].position.x, vertexCount, sizeof(Vertex),
		&vertices[0].uv.x, sizeof(Vertex), weights, normals ? 5 : 2, nullptr, targetTriangles * 3, maxError, meshopt_SimplifyErrorAbsolute, nullptr);
	if (keptCount == 0)
	{
		return patch;
	}

	FragmentMesh simplified;
	std::vector<int64_t> pointRemap(patch.points.size(), -1);
	for (size_t i = 0; i + 2 < keptCount; i += 3)
	{
		FragmentTriangle triangle;
		for (int k = 0; k < 3; ++k)
		{
			const unsigned int v = kept[i + k];
			if (pointRemap[point[v]] < 0)
			{
				pointRemap[point[v]] = static_cast<int64_t>(simplified.points.size());
				simplified.points.push_back(patch.points[point[v]]);
			}
			triangle.corner[k] = static_cast<uint32_t>(pointRemap[point[v]]);
			triangle.uv[k] = vertices[v].uv;
			triangle.normal[k] = vertices[v].normal;
		}
		triangle.source = source[kept[i]];
		simplified.triangles.push_back(triangle);
	}
	return simplified;
}

FragmentMesh fragmentThicken(const FragmentMesh& patch, float thickness)
{
	FragmentMesh out = patch;
	const size_t frontPoints = patch.points.size();
	if (frontPoints == 0)
	{
		return out;
	}

	// Point normals, weighted by area, and the patch's as a fallback where faces cancel out
	std::vector<glm::vec3> normals(frontPoints, glm::vec3(0.f));
	glm::vec3 overall(0.f);
	for (const FragmentTriangle& triangle : patch.triangles)
	{
		const glm::vec3 facing = fragmentFacing(patch, triangle);
		overall += facing;
		for (uint32_t corner : triangle.corner)
		{
			normals[corner] += facing;
		}
	}
	overall = (glm::length(overall) > 0.f) ? glm::normalize(overall) : glm::vec3(0.f, 1.f, 0.f);
	for (size_t i = 0; i < frontPoints; ++i)
	{
		const glm::vec3 normal = (glm::length(normals[i]) > 1e-6f) ? glm::normalize(normals[i]) : overall;
		out.points.push_back(patch.points[i] + thickness * normal);
	}
	const uint32_t back = static_cast<uint32_t>(frontPoints);

	// The back faces the other way
	for (const FragmentTriangle& triangle : patch.triangles)
	{
		FragmentTriangle reversed;
		reversed.corner = {triangle.corner[0] + back, triangle.corner[2] + back, triangle.corner[1] + back};
		reversed.uv = {triangle.uv[0], triangle.uv[2], triangle.uv[1]};
		reversed.shown = {fragmentShownNormal(patch, triangle, 0), fragmentShownNormal(patch, triangle, 2), fragmentShownNormal(patch, triangle, 1)};
		reversed.source = triangle.source;
		out.triangles.push_back(reversed);
	}

	// Open edges are the ones only one triangle of the patch uses. A triangle runs its edge from a to b, so the
	// side wall runs it from b to a: its quad is (b, a, a', b'), which faces into the slab like the rest of it.
	std::map<std::pair<uint32_t, uint32_t>, int> uses;
	for (const FragmentTriangle& triangle : patch.triangles)
	{
		for (int e = 0; e < 3; ++e)
		{
			++uses[edgeKey(triangle.corner[e], triangle.corner[(e + 1) % 3])];
		}
	}
	for (const FragmentTriangle& triangle : patch.triangles)
	{
		for (int e = 0; e < 3; ++e)
		{
			const uint32_t a = triangle.corner[e];
			const uint32_t b = triangle.corner[(e + 1) % 3];
			if (uses[edgeKey(a, b)] != 1)
			{
				continue;
			}
			const glm::vec2 ta = triangle.uv[e];
			const glm::vec2 tb = triangle.uv[(e + 1) % 3];
			const glm::vec3 na = fragmentShownNormal(patch, triangle, e);
			const glm::vec3 nb = fragmentShownNormal(patch, triangle, (e + 1) % 3);
			FragmentTriangle side;
			side.source = triangle.source;
			side.corner = {b, a, a + back};
			side.uv = {tb, ta, ta};
			side.shown = {nb, na, na};
			out.triangles.push_back(side);
			side.corner = {b, a + back, b + back};
			side.uv = {tb, ta, tb};
			side.shown = {nb, na, nb};
			out.triangles.push_back(side);
		}
	}
	return out;
}
