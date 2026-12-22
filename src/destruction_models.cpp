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

#include "destruction_models.h"

#include "lib/framework/frame.h"
#include "lib/framework/background_tasks.h"
#include "lib/ivis_opengl/gfx_api.h"
#include "lib/ivis_opengl/imd.h"
#include "lib/ivis_opengl/ivisdef.h"
#include "effects_destruction.h"
#include "faction.h"
#include "stats.h"
#include "structure.h"

#include <meshoptimizer.h>

#include <algorithm>
#include <cfloat>
#include <chrono>
#include <cmath>
#include <functional>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include <glm/geometric.hpp>

/// Surface area of a structure fragment: about a third of a tile across
static constexpr float FRAGMENT_AREA = 2000.f;
/// A model's triangles are cut down to this edge length first, so fragments of big flat walls can be small
static constexpr float FRAGMENT_EDGE = 24.f;
/// Fragments of one model level at most
static constexpr size_t FRAGMENT_LEVEL_LIMIT = 200;
/// Fragments thrown from one structure at most
static constexpr size_t FRAGMENTS_THROWN = 32;
/// Fragments thrown from a collapsing structure
static constexpr size_t FRAGMENTS_COLLAPSING = 16;
/// Surface area for each point rubble is thrown from
static constexpr float RUBBLE_AREA = 500.f;
/// Surface area of a piece something breaks into
static constexpr float SHARD_AREA = 900.f;
/// Most vertices one structure's pieces may have. Past it, the smallest fragments lose the pieces they break into,
/// then the smallest fragments are left out.
static constexpr size_t STRUCTURE_PIECE_VERTICES = 16384;
/// A fragment's front is simplified as far as keeping it within this of where it was allows (model units)
static constexpr float FRAGMENT_ERROR = 1.f;
/// And a piece something breaks into, which is smaller and seen for less time
static constexpr float SHARD_ERROR = 1.5f;

static std::unordered_map<const iIMDShape *, std::unique_ptr<StructureCut>> structureCuts;
static std::unordered_map<const iIMDShape *, std::unique_ptr<PropulsionCut>> propulsionCuts;
static std::unordered_map<const iIMDShape *, std::unique_ptr<Shards>> partShards;

/// Cutting on the workers
struct Preparing
{
	std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
	std::vector<std::pair<const iIMDShape *, wz::BackgroundResult<StructureCut>>> structures;
	std::vector<std::pair<const iIMDShape *, wz::BackgroundResult<PropulsionCut>>> propulsion;
	std::vector<std::pair<const iIMDShape *, wz::BackgroundResult<Shards>>> parts;
};
static std::unique_ptr<Preparing> preparing;
static bool prepared = false; // since the models were last released

/// A model's triangles, to cut up. Each keeps the index of its polygon, and the file's normals if it has them.
static FragmentMesh surfaceOf(const iIMDShape& shape)
{
	FragmentMesh surface;
	surface.points.assign(shape.points.begin(), shape.points.end());
	const bool normals = shape.cornerNormals.size() == shape.polys.size() * 3;
	for (uint32_t i = 0; i < shape.polys.size(); ++i)
	{
		const iIMDPoly& poly = shape.polys[i];
		FragmentTriangle triangle;
		triangle.corner = {poly.pindex[0], poly.pindex[1], poly.pindex[2]};
		triangle.uv = poly.texCoord;
		triangle.source = i;
		if (normals)
		{
			for (int k = 0; k < 3; ++k)
			{
				const glm::vec3 normal = shape.cornerNormals[i * 3 + k];
				const float length = glm::length(normal);
				triangle.normal[k] = (length > 1e-6f) ? normal / length : glm::vec3(0.f);
			}
		}
		surface.triangles.push_back(triangle);
	}
	return surface;
}

/// Whether a model level's normal map is in tangent space: it has file normals, from which the loader made tangents
static bool tangentSpace(const iIMDShape& level)
{
	return !level.cornerNormals.empty() && level.buffers[VBO_TANGENT] != nullptr;
}

static CutPlace boundsOf(const FragmentMesh& mesh)
{
	CutPlace place;
	place.lo = glm::vec3(FLT_MAX);
	place.hi = glm::vec3(-FLT_MAX);
	for (const glm::vec3& point : mesh.points)
	{
		place.lo = glm::min(place.lo, point);
		place.hi = glm::max(place.hi, point);
	}
	return place;
}

/// A patch simplified within `error` and closed into a slab, about a fifth as thick as it is across, within the given limits
static CutMesh solidOf(const FragmentMesh& patch, float thinnest, float thickest, float error)
{
	CutMesh solid;
	const float thickness = std::clamp(0.2f * std::sqrt(fragmentArea(patch)), thinnest, thickest);
	solid.mesh = fragmentThicken(fragmentSimplify(patch, 0, error), thickness);
	solid.place = boundsOf(solid.mesh);
	return solid;
}

/// Points spread over a patch, one for each RUBBLE_AREA of it
static std::vector<RubblePoint> rubbleOf(const FragmentMesh& patch)
{
	std::vector<RubblePoint> points;
	const size_t count = std::clamp<size_t>(static_cast<size_t>(std::lround(fragmentArea(patch) / RUBBLE_AREA)), 1, 6);
	for (const std::vector<uint32_t>& group : fragmentClusters(patch, count))
	{
		glm::vec3 middle(0.f);
		glm::vec3 facing(0.f);
		for (uint32_t index : group)
		{
			const FragmentTriangle& t = patch.triangles[index];
			const glm::vec3& a = patch.points[t.corner[0]];
			const glm::vec3& b = patch.points[t.corner[1]];
			const glm::vec3& c = patch.points[t.corner[2]];
			middle += (a + b + c) / 3.f;
			facing += glm::cross(c - a, b - a); // into the model
		}
		middle /= static_cast<float>(group.size());
		const float length = glm::length(facing);
		points.push_back({middle, (length > 0.f) ? -facing / length : glm::vec3(0.f, 1.f, 0.f)});
	}
	return points;
}

/// A surface broken into 2 to 4 solid pieces, or none if it is too simple to break
static std::vector<CutMesh> breakSurface(const FragmentMesh& surface)
{
	std::vector<CutMesh> meshes;
	if (surface.triangles.size() < 4)
	{
		return meshes;
	}
	const size_t count = std::clamp<size_t>(static_cast<size_t>(std::lround(fragmentArea(surface) / SHARD_AREA)), 2, 4);
	for (const std::vector<uint32_t>& group : fragmentClusters(surface, count))
	{
		meshes.push_back(solidOf(fragmentPatch(surface, group), 2.f, 5.f, SHARD_ERROR));
	}
	if (meshes.size() < 2)
	{
		meshes.clear();
	}
	return meshes;
}

/// Remembers where each of the shards' pieces is, so that stays known once the meshes are freed
static void placeShards(Shards& shards)
{
	shards.places.clear();
	for (const CutMesh& mesh : shards.meshes)
	{
		shards.places.push_back(mesh.place);
	}
}

/// The indices of `count` of `points`, spread out: the highest first, then each the one farthest from those chosen
static std::vector<size_t> spreadChoice(const std::vector<glm::vec3>& points, size_t count)
{
	std::vector<size_t> chosen;
	if (points.empty())
	{
		return chosen;
	}
	std::vector<float> nearest(points.size(), FLT_MAX);
	size_t pick = 0;
	for (size_t i = 1; i < points.size(); ++i)
	{
		if (points[i].y > points[pick].y)
		{
			pick = i;
		}
	}
	while (chosen.size() < std::min(count, points.size()))
	{
		chosen.push_back(pick);
		for (size_t i = 0; i < points.size(); ++i)
		{
			nearest[i] = std::min(nearest[i], glm::distance(points[i], points[pick]));
		}
		pick = static_cast<size_t>(std::max_element(nearest.begin(), nearest.end()) - nearest.begin());
	}
	return chosen;
}

static bool assembleBatch(StructureCut& cut, BatchMesh& out);

/// Trims a cut's pieces to STRUCTURE_PIECE_VERTICES, remaking its mesh if it does. False if that fails.
static bool fitBudget(StructureCut& cut, BatchMesh& mesh)
{
	const size_t before = mesh.positions.size();
	if (before <= STRUCTURE_PIECE_VERTICES)
	{
		return true;
	}
	std::vector<size_t> perPiece(mesh.pieceCount, 0);
	for (const glm::vec4& texcoord : mesh.texcoords)
	{
		++perPiece[static_cast<size_t>(texcoord.z)];
	}
	std::vector<size_t> smallestFirst(cut.fragments.size());
	for (size_t i = 0; i < smallestFirst.size(); ++i)
	{
		smallestFirst[i] = i;
	}
	auto size = [&cut](size_t i) { return glm::length(cut.fragments[i].place.hi - cut.fragments[i].place.lo); };
	std::stable_sort(smallestFirst.begin(), smallestFirst.end(), [&size](size_t a, size_t b) { return size(a) < size(b); });

	size_t total = before;
	for (size_t i : smallestFirst)
	{
		if (total <= STRUCTURE_PIECE_VERTICES)
		{
			break;
		}
		Shards& shards = cut.fragments[i].shards;
		for (const CutPlace& place : shards.places)
		{
			total -= perPiece[place.batchPiece];
		}
		shards.meshes.clear();
		shards.places.clear();
	}
	std::vector<uint8_t> dropped(cut.fragments.size(), 0);
	size_t left = cut.fragments.size();
	for (size_t i : smallestFirst)
	{
		if (total <= STRUCTURE_PIECE_VERTICES || left <= 1)
		{
			break;
		}
		total -= perPiece[cut.fragments[i].place.batchPiece];
		dropped[i] = 1;
		--left;
	}
	size_t kept = 0;
	for (size_t i = 0; i < cut.fragments.size(); ++i)
	{
		if (!dropped[i])
		{
			if (kept != i)
			{
				cut.fragments[kept] = std::move(cut.fragments[i]);
			}
			++kept;
		}
		else
		{
			cut.rubble.insert(cut.rubble.end(), cut.fragments[i].rubble.begin(), cut.fragments[i].rubble.end());
		}
	}
	cut.fragments.resize(kept);

	mesh = BatchMesh();
	if (!assembleBatch(cut, mesh))
	{
		return false;
	}
	debug(LOG_WZ, "Trimmed %s's destruction pieces from %zu to %zu vertices", cut.fragments.front().level->modelName.toUtf8().c_str(), before, mesh.positions.size());
	return true;
}

/// Cuts each level of a structure model into patches of about FRAGMENT_AREA of its surface, and keeps the ones it throws:
/// from the top and edges for a collapsing structure, otherwise spread over it, with points for rubble on the rest.
/// Each is closed into a slab, and broken into the pieces it breaks into. Where pieces are drawn together, they are put
/// in one mesh, within STRUCTURE_PIECE_VERTICES, and the pieces' own meshes freed.
/// Reads the model only, so it can run on a worker.
static StructureCut cutStructure(const iIMDShape *model, bool collapses, bool batched)
{
	struct Candidate
	{
		const iIMDShape *level;
		FragmentMesh patch;
		glm::vec3 centre;
	};
	std::vector<Candidate> candidates;
	for (const iIMDShape *level = model; level != nullptr; level = level->next.get())
	{
		const FragmentMesh surface = fragmentSubdivide(surfaceOf(*level), FRAGMENT_EDGE);
		const size_t count = std::clamp<size_t>(static_cast<size_t>(std::lround(fragmentArea(surface) / FRAGMENT_AREA)), 1, FRAGMENT_LEVEL_LIMIT);
		for (const std::vector<uint32_t>& group : fragmentClusters(surface, count))
		{
			Candidate candidate{level, fragmentPatch(surface, group), glm::vec3(0.f)};
			candidate.centre = boundsOf(candidate.patch).centre();
			candidates.push_back(std::move(candidate));
		}
	}

	std::vector<size_t> chosen;
	if (collapses)
	{
		std::vector<std::pair<float, size_t>> ranked;
		for (size_t i = 0; i < candidates.size(); ++i)
		{
			const glm::vec3& c = candidates[i].centre;
			ranked.emplace_back(c.y + 0.5f * std::sqrt(c.x * c.x + c.z * c.z), i);
		}
		const size_t keep = std::min(FRAGMENTS_COLLAPSING, ranked.size());
		std::partial_sort(ranked.begin(), ranked.begin() + static_cast<std::ptrdiff_t>(keep), ranked.end(), std::greater<>());
		for (size_t i = 0; i < keep; ++i)
		{
			chosen.push_back(ranked[i].second);
		}
	}
	else
	{
		std::vector<glm::vec3> centres;
		for (const Candidate& candidate : candidates)
		{
			centres.push_back(candidate.centre);
		}
		chosen = spreadChoice(centres, FRAGMENTS_THROWN);
	}

	StructureCut cut;
	for (size_t i : chosen)
	{
		const Candidate& candidate = candidates[i];
		CutMesh solid = solidOf(candidate.patch, 3.f, 8.f, FRAGMENT_ERROR);
		CutFragment fragment;
		fragment.level = candidate.level;
		fragment.place = solid.place;
		fragment.mesh = std::move(solid.mesh);
		fragment.shards.source = candidate.level;
		fragment.shards.meshes = breakSurface(candidate.patch);
		placeShards(fragment.shards);
		if (!collapses)
		{
			fragment.rubble = rubbleOf(candidate.patch);
		}
		cut.fragments.push_back(std::move(fragment));
	}
	if (!collapses)
	{
		std::vector<uint8_t> thrown(candidates.size(), 0);
		for (size_t i : chosen)
		{
			thrown[i] = 1;
		}
		for (size_t i = 0; i < candidates.size(); ++i)
		{
			if (!thrown[i])
			{
				const std::vector<RubblePoint> points = rubbleOf(candidates[i].patch);
				cut.rubble.insert(cut.rubble.end(), points.begin(), points.end());
			}
		}
	}

	auto mesh = std::make_unique<BatchMesh>();
	if (batched && assembleBatch(cut, *mesh) && fitBudget(cut, *mesh))
	{
		for (CutFragment& fragment : cut.fragments)
		{
			fragment.mesh = FragmentMesh();
			fragment.shards.meshes.clear();
			fragment.shards.meshes.shrink_to_fit();
		}
		cut.mesh = std::move(mesh);
	}
	return cut;
}

/// What a whole model breaks into. Reads the model only, so it can run on a worker.
static Shards cutShards(const iIMDShape *model)
{
	Shards shards;
	shards.source = model;
	shards.meshes = breakSurface(fragmentSubdivide(surfaceOf(*model), FRAGMENT_EDGE));
	placeShards(shards);
	return shards;
}

/// A propulsion model's sides, or none for a model of one side. Most models have both sides in one,
/// as separate pieces of mesh, and those go to the side their middle is on. Pieces across the middle, like a hover's skirt,
/// make a third part when they are a good share of the model, and otherwise go to the nearer side.
/// A model of one piece of mesh is split by which side each triangle's middle is on.
/// Reads the model only, so it can run on a worker.
static PropulsionCut cutPropulsion(const iIMDShape *model)
{
	PropulsionCut cut;
	const size_t polyCount = model->polys.size();
	if (polyCount == 0)
	{
		return cut;
	}

	// Pieces of mesh: triangles that share a point
	std::vector<uint32_t> parent(model->points.size());
	for (uint32_t i = 0; i < parent.size(); ++i)
	{
		parent[i] = i;
	}
	auto root = [&parent](uint32_t i) {
		while (parent[i] != i)
		{
			parent[i] = parent[parent[i]];
			i = parent[i];
		}
		return i;
	};
	for (const iIMDPoly& poly : model->polys)
	{
		parent[root(poly.pindex[1])] = root(poly.pindex[0]);
		parent[root(poly.pindex[2])] = root(poly.pindex[0]);
	}
	auto middleX = [model](const iIMDPoly& poly) {
		return (model->points[poly.pindex[0]].x + model->points[poly.pindex[1]].x + model->points[poly.pindex[2]].x) / 3.f;
	};
	std::unordered_map<uint32_t, std::pair<float, std::vector<uint32_t>>> meshPieces; // x sum and triangles of each
	for (uint32_t i = 0; i < polyCount; ++i)
	{
		auto& meshPiece = meshPieces[root(model->polys[i].pindex[0])];
		meshPiece.first += middleX(model->polys[i]);
		meshPiece.second.push_back(i);
	}

	std::vector<uint32_t> left, right, middle;
	const float band = 0.08f * static_cast<float>(model->max.x - model->min.x);
	for (const auto& entry : meshPieces)
	{
		const float x = entry.second.first / static_cast<float>(entry.second.second.size());
		std::vector<uint32_t>& side = (x < -band) ? left : (x > band) ? right : middle;
		side.insert(side.end(), entry.second.second.begin(), entry.second.second.end());
	}
	bool open = false;
	if (left.empty() || right.empty())
	{
		left.clear();
		right.clear();
		middle.clear();
		for (uint32_t i = 0; i < polyCount; ++i)
		{
			(middleX(model->polys[i]) < 0.f ? left : right).push_back(i);
		}
		open = true; // the cut leaves each side open
		if (left.empty() || right.empty())
		{
			return cut;
		}
	}
	if (!middle.empty() && middle.size() * 100 < polyCount * 15)
	{
		for (uint32_t i : middle)
		{
			(middleX(model->polys[i]) < 0.f ? left : right).push_back(i);
		}
		middle.clear();
	}
	const FragmentMesh surface = surfaceOf(*model);
	for (std::vector<uint32_t>* group : {&left, &right, &middle})
	{
		if (group->empty())
		{
			continue;
		}
		PropulsionSide side;
		side.open = open;
		side.shards.source = model;
		side.shards.meshes = breakSurface(fragmentSubdivide(fragmentPatch(surface, *group), FRAGMENT_EDGE));
		placeShards(side.shards);
		side.polys = std::move(*group);
		cut.sides.push_back(std::move(side));
	}
	if (cut.sides.size() < 2)
	{
		cut.sides.clear();
	}
	return cut;
}

/// A display model of a slab cut from `source`. Its triangles keep their polygon's texture and flags.
/// From a model with file normals it gets normals and tangents, so its normal map lights it as it does the model.
/// An object-space normal map would light its back and sides like its front, so it goes without one.
static std::unique_ptr<iIMDShape> modelOfMesh(const iIMDShape& source, const FragmentMesh& mesh)
{
	const bool tangents = tangentSpace(source);
	std::vector<Vector3f> points(mesh.points.begin(), mesh.points.end());
	std::vector<iIMDPoly> polys;
	std::vector<Vector3f> cornerNormals;
	polys.reserve(mesh.triangles.size());
	for (const FragmentTriangle& triangle : mesh.triangles)
	{
		const glm::vec3 facing = fragmentFacing(mesh, triangle);
		if (glm::length(facing) <= 0.f)
		{
			continue;
		}
		iIMDPoly poly = source.polys[triangle.source];
		std::copy(triangle.corner.begin(), triangle.corner.end(), poly.pindex);
		poly.texCoord = triangle.uv;
		poly.normal = glm::normalize(facing);
		poly.zcentre = 0;
		polys.push_back(poly);
		for (int k = 0; k < 3 && tangents; ++k)
		{
			cornerNormals.push_back(fragmentNormal(mesh, triangle, k));
		}
	}
	return iV_DisplayModelFromPolys(source, std::move(points), std::move(polys), std::move(cornerNormals), tangents);
}

void destructionModelsBeginPreparing()
{
	destructionModelsRelease();
	if (!destructionRemastered())
	{
		return;
	}
	preparing = std::make_unique<Preparing>();
	prepared = true;

	// Every structure model the factions in play can show, with whether a structure using it collapses
	const bool batched = destructionPiecesBatched();
	std::unordered_set<const iIMDShape *> seen;
	for (FactionID factionID : getEnabledFactions())
	{
		const FACTION *faction = getFactionByID(factionID);
		for (UDWORD i = 0; i < numStructureStats; ++i)
		{
			const STRUCTURE_STATS& stats = asStructureStats[i];
			const bool collapses = static_cast<int>(stats.baseWidth * stats.baseBreadth) >= DESTRUCTION_COLLAPSE_TILES;
			for (const iIMDBaseShape *base : stats.pIMD)
			{
				const iIMDShape *model = (base != nullptr) ? getFactionDisplayIMD(faction, base->displayModel()) : nullptr;
				if (model != nullptr && seen.insert(model).second)
				{
					preparing->structures.emplace_back(model, wz::deferToBackgroundWithResult([model, collapses, batched] { return cutStructure(model, collapses, batched); }));
				}
			}
		}
	}

	// Every turret and mount, and every propulsion model with its sides
	std::unordered_set<const iIMDShape *> parts;
	auto part = [&parts](const iIMDBaseShape *base) {
		const iIMDShape *model = (base != nullptr) ? base->displayModel() : nullptr;
		if (model != nullptr && parts.insert(model).second)
		{
			preparing->parts.emplace_back(model, wz::deferToBackgroundWithResult([model] { return cutShards(model); }));
		}
	};
	for (const WEAPON_STATS& stats : asWeaponStats) { part(stats.pIMD); part(stats.pMountGraphic); }
	for (const SENSOR_STATS& stats : asSensorStats) { part(stats.pIMD); part(stats.pMountGraphic); }
	for (const ECM_STATS& stats : asECMStats) { part(stats.pIMD); part(stats.pMountGraphic); }
	for (const REPAIR_STATS& stats : asRepairStats) { part(stats.pIMD); part(stats.pMountGraphic); }
	for (const CONSTRUCT_STATS& stats : asConstructStats) { part(stats.pIMD); part(stats.pMountGraphic); }
	std::unordered_set<const iIMDShape *> propulsion;
	for (const BODY_STATS& stats : asBodyStats)
	{
		for (const iIMDBaseShape *base : stats.ppIMDList)
		{
			const iIMDShape *model = (base != nullptr) ? base->displayModel() : nullptr;
			if (model != nullptr && propulsion.insert(model).second)
			{
				preparing->propulsion.emplace_back(model, wz::deferToBackgroundWithResult([model] { return cutPropulsion(model); }));
				part(base);
			}
		}
	}
}

void destructionModelsFinishPreparing()
{
	if (!preparing)
	{
		return;
	}
	std::unique_ptr<Preparing> done = std::move(preparing);
	const auto waitStarted = std::chrono::steady_clock::now();
	size_t batchVertices = 0;
	for (auto& entry : done->structures)
	{
		if (!entry.second.valid())
		{
			continue; // it was needed before the rest
		}
		auto cut = std::make_unique<StructureCut>(entry.second.take());
		batchVertices += cut->mesh ? cut->mesh->positions.size() : 0;
		structureCuts.emplace(entry.first, std::move(cut));
	}
	for (auto& entry : done->propulsion)
	{
		if (!entry.second.valid())
		{
			continue;
		}
		propulsionCuts.emplace(entry.first, std::make_unique<PropulsionCut>(entry.second.take()));
	}
	for (auto& entry : done->parts)
	{
		if (!entry.second.valid())
		{
			continue;
		}
		partShards.emplace(entry.first, std::make_unique<Shards>(entry.second.take()));
	}
	const auto finished = std::chrono::steady_clock::now();
	auto ms = [](std::chrono::steady_clock::duration d) { return static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(d).count()); };
	debug(LOG_WZ, "Cut %zu structure (%zu vertices to draw them), %zu propulsion and %zu turret models for the destruction effects in %lld ms, the last %lld ms waited for",
		done->structures.size(), batchVertices, done->propulsion.size(), done->parts.size(), ms(finished - done->started), ms(finished - waitStarted));
}

void destructionModelsRelease()
{
	if (preparing && wz::backgroundWorkerCount() > 0)
	{
		// The workers may still be cutting: let them finish before forgetting it all
		destructionModelsFinishPreparing();
	}
	preparing.reset();
	structureCuts.clear();
	propulsionCuts.clear();
	partShards.clear();
	prepared = false;
}

bool destructionModelsPrepared()
{
	return prepared;
}

void destructionModelsCollect()
{
	if (!preparing)
	{
		return;
	}
	auto ready = [](const auto& entries) {
		return std::all_of(entries.begin(), entries.end(), [](const auto& entry) { return !entry.second.valid() || entry.second.done(); });
	};
	if (wz::backgroundWorkerCount() > 0 && ready(preparing->structures) && ready(preparing->propulsion) && ready(preparing->parts))
	{
		destructionModelsFinishPreparing();
		wz::stopIdleBackgroundWorkers();
	}
}

/// Takes one model's cut from those being prepared, waiting for that one alone
template <typename Entries, typename Cuts>
static void takePrepared(Entries& entries, Cuts& cuts, const iIMDShape *model)
{
	auto entry = std::find_if(entries.begin(), entries.end(), [model](const auto& candidate) { return candidate.first == model && candidate.second.valid(); });
	if (entry == entries.end())
	{
		return;
	}
	using Cut = typename Cuts::mapped_type::element_type;
	cuts.emplace(model, std::make_unique<Cut>(entry->second.take()));
	entry->second = {};
}

StructureCut& destructionStructureCut(const iIMDShape *model, bool collapses)
{
	if (preparing)
	{
		takePrepared(preparing->structures, structureCuts, model);
	}
	auto found = structureCuts.find(model);
	if (found == structureCuts.end())
	{
		found = structureCuts.emplace(model, std::make_unique<StructureCut>(cutStructure(model, collapses, destructionPiecesBatched()))).first;
	}
	return *found->second;
}

PropulsionCut& destructionPropulsionCut(const iIMDShape *model)
{
	if (preparing)
	{
		takePrepared(preparing->propulsion, propulsionCuts, model);
	}
	auto found = propulsionCuts.find(model);
	if (found == propulsionCuts.end())
	{
		found = propulsionCuts.emplace(model, std::make_unique<PropulsionCut>(cutPropulsion(model))).first;
	}
	return *found->second;
}

Shards& destructionShards(const iIMDShape *model)
{
	if (preparing)
	{
		takePrepared(preparing->parts, partShards, model);
	}
	auto found = partShards.find(model);
	if (found == partShards.end())
	{
		found = partShards.emplace(model, std::make_unique<Shards>(cutShards(model))).first;
	}
	return *found->second;
}

PieceBatch::PieceBatch() = default;
PieceBatch::~PieceBatch() = default;

/// Whether two model levels name the same textures, and read their normal maps the same way
static bool sameTextures(const iIMDShape& a, const iIMDShape& b)
{
	for (size_t i = 0; i < a.tilesetTextureFiles.size(); ++i)
	{
		const TilesetTextureFiles& ta = a.tilesetTextureFiles[i];
		const TilesetTextureFiles& tb = b.tilesetTextureFiles[i];
		if (ta.texfile != tb.texfile || ta.tcmaskfile != tb.tcmaskfile || ta.normalfile != tb.normalfile || ta.specfile != tb.specfile)
		{
			return false;
		}
	}
	return tangentSpace(a) == tangentSpace(b);
}

static bool hasNormalMap(const iIMDShape& level)
{
	return std::any_of(level.tilesetTextureFiles.begin(), level.tilesetTextureFiles.end(), [](const TilesetTextureFiles& files) { return !files.normalfile.empty(); });
}

/// Puts every piece of a cut into one mesh and numbers the pieces, welding corners that match.
/// The backs and sides of the slabs weld whatever their faces' normals, and get the average of those.
/// So do the fronts of pieces lit by an object-space normal map, as the map gives their light.
/// False if the cut's levels can't share textures.
static bool assembleBatch(StructureCut& cut, BatchMesh& out)
{
	if (cut.fragments.empty())
	{
		return false;
	}
	const iIMDShape& textured = *cut.fragments.front().level;
	for (const CutFragment& fragment : cut.fragments)
	{
		if (fragment.mesh.triangles.empty() || !sameTextures(*fragment.level, textured))
		{
			return false;
		}
	}
	out.tangentSpace = tangentSpace(textured);
	const bool objectSpaceMap = !out.tangentSpace && hasNormalMap(textured);

	// Every triangle's corners, then welded
	enum Kind : uint8_t
	{
		OwnNormals,      ///< A front that keeps its normals
		MapLitFront,     ///< A front lit by an object-space normal map, whose vertex normals hardly matter
		BackOrSide,      ///< A slab's back or side, whose normals are averaged where corners weld
	};
	std::vector<glm::vec3> positions;
	std::vector<glm::vec3> normals;
	std::vector<glm::vec2> uvs;
	std::vector<glm::vec3> shown;
	std::vector<float> pieces;
	std::vector<uint8_t> kinds;
	uint16_t pieceCount = 0;
	auto add = [&](const FragmentMesh& mesh, const glm::vec3& centre) {
		out.pieceIndices.push_back(static_cast<uint32_t>(positions.size()));
		const float piece = static_cast<float>(pieceCount++);
		for (const FragmentTriangle& triangle : mesh.triangles)
		{
			if (glm::length(fragmentFacing(mesh, triangle)) <= 0.f)
			{
				continue;
			}
			for (int k = 0; k < 3; ++k)
			{
				positions.push_back(mesh.points[triangle.corner[k]] - centre);
				normals.push_back(fragmentNormal(mesh, triangle, k));
				uvs.push_back(triangle.uv[k]);
				shown.push_back(fragmentShownNormal(mesh, triangle, k));
				pieces.push_back(piece);
				const bool front = glm::dot(triangle.shown[k], triangle.shown[k]) == 0.f;
				kinds.push_back(!front ? BackOrSide : objectSpaceMap ? MapLitFront : OwnNormals);
			}
		}
	};
	for (CutFragment& fragment : cut.fragments)
	{
		fragment.place.batchPiece = pieceCount;
		add(fragment.mesh, fragment.place.centre());
	}
	out.fragmentPieces = pieceCount;
	for (CutFragment& fragment : cut.fragments)
	{
		for (size_t i = 0; i < fragment.shards.meshes.size(); ++i)
		{
			fragment.shards.places[i].batchPiece = pieceCount;
			add(fragment.shards.meshes[i].mesh, fragment.shards.places[i].centre());
		}
	}
	const size_t corners = positions.size();
	out.pieceIndices.push_back(static_cast<uint32_t>(corners));
	if (corners == 0)
	{
		return false;
	}

	// Corners at the same place weld when the rest matches: exactly for the piece and kind, closely for the rest
	auto close = [](const glm::vec3& a, const glm::vec3& b) { return glm::dot(a, b) >= 0.9999f; };
	auto sameSpot = [&](unsigned int a, unsigned int b) {
		return pieces[a] == pieces[b] && kinds[a] == kinds[b] && std::abs(uvs[a].x - uvs[b].x) <= 1e-6f && std::abs(uvs[a].y - uvs[b].y) <= 1e-6f;
	};

	// First the corners whose normals are averaged: they share them, and what they show, where they weld
	std::vector<unsigned int> remap(corners);
	size_t vertexCount = meshopt_generateVertexRemapCustom(remap.data(), static_cast<const unsigned int *>(nullptr), corners, &positions[0].x, corners, sizeof(glm::vec3),
		[&](unsigned int a, unsigned int b) { return sameSpot(a, b) && (kinds[a] != OwnNormals || close(normals[a], normals[b])); });
	std::vector<glm::vec3> normalSum(vertexCount, glm::vec3(0.f));
	std::vector<glm::vec3> shownSum(vertexCount, glm::vec3(0.f));
	for (size_t i = 0; i < corners; ++i)
	{
		normalSum[remap[i]] += normals[i];
		shownSum[remap[i]] += shown[i];
	}
	auto unit = [](const glm::vec3& sum, const glm::vec3& otherwise) {
		const float length = glm::length(sum);
		return (length > 1e-6f) ? sum / length : otherwise;
	};
	for (size_t i = 0; i < corners; ++i)
	{
		if (kinds[i] == OwnNormals)
		{
			continue;
		}
		normals[i] = unit(normalSum[remap[i]], normals[i]);
		// A front shows its own surface, so its normal map is not turned
		shown[i] = (kinds[i] == MapLitFront) ? normals[i] : unit(shownSum[remap[i]], shown[i]);
	}

	std::vector<glm::vec4> tangents;
	if (out.tangentSpace)
	{
		tangents = iV_TriangleTangents(positions, normals, uvs);
		if (tangents.size() != corners)
		{
			return false;
		}
	}
	else
	{
		for (const glm::vec3& normal : shown)
		{
			tangents.push_back(glm::vec4(normal, 0.f));
		}
	}

	// Then every corner, now that the averaged ones match
	vertexCount = meshopt_generateVertexRemapCustom(remap.data(), static_cast<const unsigned int *>(nullptr), corners, &positions[0].x, corners, sizeof(glm::vec3),
		[&](unsigned int a, unsigned int b) {
			return sameSpot(a, b) && close(normals[a], normals[b]) && close(glm::vec3(tangents[a]), glm::vec3(tangents[b])) && tangents[a].w == tangents[b].w;
		});
	out.positions.assign(vertexCount, glm::vec3(0.f));
	out.normals.assign(vertexCount, glm::vec3(0.f));
	out.texcoords.assign(vertexCount, glm::vec4(0.f));
	out.tangents.assign(vertexCount, glm::vec4(0.f));
	for (size_t i = corners; i-- > 0;)
	{
		const unsigned int v = remap[i];
		out.positions[v] = positions[i];
		out.normals[v] = normals[i];
		out.texcoords[v] = glm::vec4(uvs[i], pieces[i], 0.f);
		out.tangents[v] = tangents[i];
	}
	// Each piece's triangles stay together, ordered for the vertex cache. The weld numbers the vertices in the order the
	// corners come, so each piece's are together too.
	out.indices.assign(remap.begin(), remap.end());
	for (size_t piece = 0; piece < pieceCount; ++piece)
	{
		const auto begin = out.indices.begin() + static_cast<std::ptrdiff_t>(out.pieceIndices[piece]);
		const auto end = out.indices.begin() + static_cast<std::ptrdiff_t>(out.pieceIndices[piece + 1]);
		if (begin == end)
		{
			continue;
		}
		const auto range = std::minmax_element(begin, end);
		const uint32_t first = *range.first;
		const uint32_t count = *range.second - first + 1;
		std::transform(begin, end, begin, [first](uint32_t index) { return index - first; });
		meshopt_optimizeVertexCache(&*begin, &*begin, static_cast<size_t>(end - begin), count);
		std::transform(begin, end, begin, [first](uint32_t index) { return index + first; });
	}
	out.pieceCount = pieceCount;
	return true;
}

const PieceBatch *destructionStructureBatch(StructureCut& cut)
{
	if (cut.batchTried)
	{
		return cut.batch.get();
	}
	cut.batchTried = true;
	std::unique_ptr<BatchMesh> made = std::move(cut.mesh);
	if (!made)
	{
		// Cut where pieces were not drawn together
		made = std::make_unique<BatchMesh>();
		if (!assembleBatch(cut, *made) || !fitBudget(cut, *made))
		{
			return nullptr;
		}
	}
	const BatchMesh& mesh = *made;

	auto upload = [](gfx_api::buffer::usage kind, const void *data, size_t size, const char *name) {
		std::unique_ptr<gfx_api::buffer> buffer(gfx_api::context::get().create_buffer_object(kind, gfx_api::context::buffer_storage_hint::static_draw, name));
		if (buffer)
		{
			buffer->upload(size, data);
		}
		return buffer;
	};
	auto batch = std::make_unique<PieceBatch>();
	batch->positions = upload(gfx_api::buffer::usage::vertex_buffer, mesh.positions.data(), mesh.positions.size() * sizeof(glm::vec3), "destruction piece positions");
	batch->normals = upload(gfx_api::buffer::usage::vertex_buffer, mesh.normals.data(), mesh.normals.size() * sizeof(glm::vec3), "destruction piece normals");
	batch->texcoords = upload(gfx_api::buffer::usage::vertex_buffer, mesh.texcoords.data(), mesh.texcoords.size() * sizeof(glm::vec4), "destruction piece texcoords");
	batch->tangents = upload(gfx_api::buffer::usage::vertex_buffer, mesh.tangents.data(), mesh.tangents.size() * sizeof(glm::vec4), "destruction piece tangents");
	batch->indices = upload(gfx_api::buffer::usage::index_buffer, mesh.indices.data(), mesh.indices.size() * sizeof(uint32_t), "destruction piece indices");
	if (!batch->positions || !batch->normals || !batch->texcoords || !batch->tangents || !batch->indices)
	{
		return nullptr;
	}
	batch->pieceIndices = mesh.pieceIndices;
	batch->pieceCount = mesh.pieceCount;
	batch->fragmentPieces = mesh.fragmentPieces;
	batch->tangentSpace = mesh.tangentSpace;
	batch->textures = cut.fragments.front().level;

	// Drawn from the batch from now on
	for (CutFragment& fragment : cut.fragments)
	{
		fragment.mesh = FragmentMesh();
		fragment.shards.meshes.clear();
		fragment.shards.meshes.shrink_to_fit();
	}
	cut.batch = std::move(batch);
	return cut.batch.get();
}

const iIMDShape *destructionFragmentModel(CutFragment& fragment)
{
	if (!fragment.model && !fragment.mesh.triangles.empty())
	{
		fragment.model = modelOfMesh(*fragment.level, fragment.mesh);
		fragment.mesh = FragmentMesh();
	}
	return fragment.model.get();
}

const iIMDShape *destructionSideModel(PropulsionSide& side, const iIMDShape& propulsion)
{
	if (!side.model)
	{
		side.model = iV_DisplayModelPart(propulsion, side.polys, side.open);
	}
	return side.model.get();
}

const std::vector<std::unique_ptr<iIMDShape>>& destructionShardModels(Shards& shards)
{
	if (!shards.made)
	{
		for (const CutMesh& mesh : shards.meshes)
		{
			std::unique_ptr<iIMDShape> model = modelOfMesh(*shards.source, mesh.mesh);
			if (model && model->vertexCount > 0)
			{
				shards.models.push_back(std::move(model));
			}
		}
		shards.meshes.clear();
		shards.meshes.shrink_to_fit();
		shards.made = true;
	}
	return shards.models;
}
