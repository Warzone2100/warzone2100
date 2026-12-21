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

#include "effects_destruction.h"

#include "lib/framework/frame.h"
#include "lib/framework/fixedpoint.h"
#include "lib/framework/trig.h"
#include "lib/gamelib/gtime.h"
#include "lib/ivis_opengl/gfx_api.h"
#include "lib/ivis_opengl/gfx_pipelines.h"
#include "lib/ivis_opengl/ivisdef.h"
#include "lib/ivis_opengl/piedef.h"
#include "lib/ivis_opengl/piedraw.h"
#include "lib/ivis_opengl/piepalette.h"
#include "lib/ivis_opengl/tex.h"
#include "chip_motion.h"
#include "destruction_models.h"
#include "effects_chips.h"
#include "component.h"
#include "display3d.h"
#include "droiddef.h"
#include "faction.h"
#include "game_world.h"
#include "main.h"
#include "map.h"
#include "pose_slots.h"
#include "stats.h"
#include "structure.h"
#include "warzoneconfig.h"
#include "weapon_effects.h"
#include "wrappers.h"

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <functional>
#include <memory>
#include <random>
#include <tuple>
#include <utility>
#include <vector>
#ifndef GLM_ENABLE_EXPERIMENTAL
	#define GLM_ENABLE_EXPERIMENTAL
#endif
#include <glm/gtc/quaternion.hpp>
#include <glm/gtx/quaternion.hpp>
#include <glm/gtx/transform.hpp>

/// Models of one piece, at most: a turret's mount and its weapon
static constexpr size_t PIECE_SHAPES = 2;
/// Target budget for live pieces. Past half of it, a destroyed structure throws fewer of its fragments,
/// down to a quarter of them at the budget, and room for new pieces is made by crumbling away others early:
/// those off screen first, then the oldest.
/// Low Effects Quality has half of it, and throws half as many fragments.
static constexpr size_t PIECE_BUDGET = 192;
/// Live pieces at most, those crumbling away included: past it the one furthest into crumbling away goes at once,
/// or failing that the oldest
static constexpr size_t PIECE_LIMIT = 512;
/// Seconds a piece takes to shrink away, once it has lain long enough or to make room
static constexpr float PIECE_RETIRE_TIME = 0.4f;
/// Seconds a structure takes to sink into the ground
static constexpr float COLLAPSE_TIME = 1.8f;
/// Collapsing structures at most: the oldest goes first
static constexpr size_t COLLAPSE_LIMIT = 16;
/// How bright the structure renderer draws a structure about to be destroyed, which its collapse and fragments start from
static constexpr int STRUCTURE_DESTROYED_BRIGHTNESS = 100;
/// How bright the renderers draw an undamaged object, which debris chip colors are made to match
static constexpr float UNDAMAGED_BRIGHTNESS = 200.f;
/// Seconds a piece that lands in water takes to go under
static constexpr float PIECE_SINK_TIME = 0.5f;
/// Seconds a piece spends bouncing after it first lands, about
static constexpr float PIECE_HOPS_TIME = 0.8f;
/// A piece thrown off an object breaks into smaller ones when it first lands at least this fast, units/s
static constexpr float PIECE_BREAK_SPEED = 230.f;
/// and is at least this big across
static constexpr float PIECE_BREAK_SIZE = 20.f;
/// Ground contacts of a crumbling piece kept track of, at most: its first landing and the ends of its hops
static constexpr int PIECE_CONTACTS = 4;
/// The share of its size a crumbling piece loses at each contact before its last, where it crumbles completely
static constexpr float PIECE_CONTACT_SHED = 0.25f;
/// Seconds a crumbling piece takes to shrink after a contact
static constexpr float PIECE_SHED_TIME = 0.12f;
/// Seconds a piece that comes down too softly to bounce takes to turn onto its side
static constexpr float PIECE_SOFT_SETTLE_TIME = 0.4f;
/// The pose texture (destruction_piece.glsl): a row holds 64 poses of four RGBA8 texels. Only the pieces that show
/// take room, and those between them in a batch, a few hundred in a big battle.
static constexpr size_t POSES_PER_ROW = 64;
static constexpr size_t POSE_ROWS = 64;
static constexpr size_t POSE_SLOTS = POSES_PER_ROW * POSE_ROWS;
static constexpr size_t POSE_BYTES = 16;
/// Chips of rubble from the parts of a structure's surface not thrown as pieces, at most, and where it is crowded
static constexpr size_t RUBBLE_LIMIT = 48;
static constexpr size_t RUBBLE_CROWDED = 16;
/// How much of the fragments' speed rubble is carried along with: it mostly crumbles where it was, as they fly off
static constexpr float RUBBLE_BLAST = 0.35f;
/// Objects are thrown apart on screen and this many tiles around it
static constexpr int THROW_MARGIN = 8;
/// Collapsing structures and pieces of droids and turrets are drawn on screen and this many tiles around it, for their shadows
static constexpr int DRAW_MARGIN = 3;

struct PieceModel
{
	const iIMDShape *shape = nullptr;  ///< Null for a piece drawn from its structure's PieceBatch
	glm::mat4 matrix = glm::mat4(1.f); ///< Model to drawn coordinates at launch
	CutPlace place;                    ///< Its bounds and number in the batch, without a shape
};

struct Piece
{
	std::array<const iIMDShape *, PIECE_SHAPES> shapes = {}; ///< None for a piece drawn from a wreck's batch
	int wreck = -1;             ///< The wreck it is drawn with, if any
	uint16_t batchPiece = 0;    ///< Its number in the wreck's batch
	std::array<glm::mat4, PIECE_SHAPES> local = {}; ///< Model to the piece's frame, centered on its bounds
	size_t shapeCount = 0;
	ChipPath path;
	glm::quat start = glm::quat(1.f, 0.f, 0.f, 0.f); ///< Orientation at launch
	glm::quat rest = glm::quat(1.f, 0.f, 0.f, 0.f);  ///< Orientation lying on one side on the ground
	glm::vec3 axis = glm::vec3(1.f, 0.f, 0.f);       ///< Tumble axis
	float sinkDepth = 0.f;
	float size = 0.f;           ///< Its bounds' largest side
	float life = 0.f;           ///< Seconds before it crumbles away
	bool softLanding = false;   ///< Comes down too softly to bounce: turns onto its side after landing
	bool sinkAtLanding = false; ///< Lands in water, and goes under there
	bool hitsStructure = false; ///< Comes down on a structure, and crumbles against it at the end of its life
	bool breaks = false;        ///< Lands hard enough to break into smaller pieces
	bool crumbles = false;      ///< Crumbles as it bounces: smaller at each contact, gone at its last
	Shards *shards = nullptr;   ///< What a piece of one model breaks into, if anything
	std::array<float, PIECE_CONTACTS> contacts = {}; ///< Seconds after launch it meets the ground, when it crumbles
	int contactCount = 0;
	int contactsShed = 0;       ///< Contacts it has shed rubble at so far
	bool landOnStructures = false;
	int generation = 0;         ///< 0 when thrown off the object, 1 when broken off a piece
	int colour = 0;             ///< Player color index
	PIELIGHT brightness;
	ImpactContext material;     ///< The object it came from, for the rubble it crumbles into
	unsigned startTime = 0;
	bool retiring = false;      ///< Crumbling away: it has lain long enough, or makes room for new pieces
	unsigned retireTime = 0;
	uint32_t thrownWith = 0;    ///< The throw it came from (see currentThrow)
};

/// How a piece is thrown
struct PieceLaunch
{
	glm::vec3 velocity = glm::vec3(0.f);
	float outward = 0.f;        ///< Extra speed away from the first model's origin, toward the piece's center
	float spin = 0.f;           ///< rad/s
	int hops = 1;
	float groundTime = 2.f;     ///< Seconds it lies on the ground before it crumbles away, unless it crumbles as it bounces
	bool crumbles = false;      ///< Crumbles as it bounces, like broken masonry
	Shards *shards = nullptr;   ///< What a piece of one model breaks into, if anything
	int colour = 0;             ///< Player color index
	PIELIGHT brightness;
	bool landOnStructures = false;
	ImpactContext material;
	int generation = 0;
	int wreck = -1;             ///< The wreck it is drawn with, if any
};

/// Some of a wreck's pieces, numbered together in its batch, that show this frame
struct PiecesShown
{
	PieceRange range;
	glm::vec3 lo = glm::vec3(FLT_MAX);  ///< Their bounds (drawn coordinates)
	glm::vec3 hi = glm::vec3(-FLT_MAX);
	int firstSlot = 0;                  ///< Where the pose of the batch's first piece would be (see PoseSlots)
	bool drawn = false;                 ///< Has slots
};

/// A destroyed structure whose pieces are drawn together from its structure model's PieceBatch, in at most two draw calls each pass
struct Wreck
{
	const PieceBatch *batch = nullptr;
	glm::vec3 origin = glm::vec3(0.f); ///< Where its pieces' poses are measured from
	uint32_t teamcolour = 0;
	bool active = false;
	std::array<PiecesShown, 2> shown;  ///< Its fragments, and what they break into
};

/// A piece's pose this frame, until its wreck's slots are known
struct WreckPose
{
	size_t wreck;
	uint16_t batchPiece;
	glm::vec3 position; ///< From the wreck's origin
	glm::quat orientation;
	float scale;
	uint8_t brightness;
};

/// What the wrecks are drawn with: the poses and instances, a set for each frame the GPU may still be reading
struct WreckDrawing
{
	/// An instance: some of a wreck's pieces
	struct Instance
	{
		const PieceBatch *batch;
		PiecesShown shown;
	};
	std::vector<std::unique_ptr<gfx_api::texture>> poseTextures;
	std::vector<std::unique_ptr<gfx_api::buffer>> instanceBuffers;
	size_t current = 0;
	std::vector<WreckPose> poses;      ///< This frame's
	std::vector<Instance> instances;   ///< This frame's, those of one batch together
	PoseSlots slots{POSE_SLOTS};
	bool ready = false;
	bool failed = false;
	bool registered = false;
};

/// A large structure sinking into the ground where it stood, tipping toward the killing hit
struct Collapse
{
	const iIMDShape *model = nullptr;   ///< The first level, the others follow it
	glm::vec3 middle = glm::vec3(0.f);  ///< Where it stood, on the ground
	glm::quat turn = glm::quat(1.f, 0.f, 0.f, 0.f); ///< Its rotation where it stood
	glm::vec3 tiltAxis = glm::vec3(1.f, 0.f, 0.f);
	float tilt = 0.f;                   ///< Radians it tips over by the end
	float depth = 0.f;                  ///< How far it sinks, its height and a little more
	glm::vec2 halfSize = glm::vec2(0.f); ///< Half its footprint, x and drawn z
	int colour = 0;                     ///< Player color index
	ImpactContext material;             ///< For the dust it throws up
	int dustBursts = 0;                 ///< Thrown so far
	unsigned startTime = 0;
};

static std::vector<Piece> pieces;
static std::vector<Collapse> collapses;
static std::vector<Wreck> wrecks; // a piece holds its wreck's index, so those done stay until used again
static WreckDrawing wreckDrawing;

bool destructionRemastered()
{
	return war_getDestructionStyle() == DESTRUCTION_STYLE::REMASTERED && !headlessGameMode();
}

/// Whether an object is near enough to the screen to be thrown apart. Its pieces last a few seconds, so those thrown
/// farther away would hardly ever be seen, but take room from the ones that can be.
static bool nearScreen(const SIMPLE_OBJECT *object)
{
	return clipXYNear(object->pos.x, object->pos.y, THROW_MARGIN);
}

/// A random horizontal unit vector
static glm::vec3 randomFlat(std::mt19937& rng)
{
	const float a = std::uniform_real_distribution<float>(0.f, 6.2831853f)(rng);
	return glm::vec3(std::cos(a), 0.f, std::sin(a));
}

/// The resting orientation nearest `stopped` with one side of a box of `extent` (in the piece's frame) flat on the ground,
/// and the height of the box's middle above the ground in it. Standing on a narrow end needs to be nearer than lying on a broad side.
static glm::quat restingPose(const glm::quat& stopped, const glm::vec3& extent, float& height)
{
	const glm::vec3 down(0.f, -1.f, 0.f);
	glm::quat pose = stopped;
	float best = FLT_MAX;
	height = 0.5f * extent.y;
	for (int axis = 0; axis < 3; ++axis)
	{
		const float tall = extent[axis];
		const float base = std::min(extent[(axis + 1) % 3], extent[(axis + 2) % 3]);
		const float narrow = 0.8f * std::clamp(tall / std::max(base, 1.f) - 1.f, 0.f, 1.f);
		for (float sign : {-1.f, 1.f})
		{
			glm::vec3 side(0.f);
			side[axis] = sign;
			const glm::vec3 facing = stopped * side;
			const float turn = std::acos(std::clamp(glm::dot(facing, down), -1.f, 1.f));
			if (turn + narrow < best)
			{
				best = turn + narrow;
				pose = glm::rotation(facing, down) * stopped;
				height = 0.5f * tall;
			}
		}
	}
	return glm::normalize(pose);
}

/// The share of pieces to throw at the current Effects Quality
static float pieceShare()
{
	return (war_getEffectsQuality() == EFFECTS_QUALITY::LOW) ? 0.5f : 1.f;
}

static size_t pieceBudget()
{
	return static_cast<size_t>(static_cast<float>(PIECE_BUDGET) * pieceShare());
}

/// Counts the throws: each destroyed object, and each piece breaking, throws its pieces together
static uint32_t currentThrow = 0;

/// Pieces not crumbling away yet
static size_t standingPieces()
{
	return static_cast<size_t>(std::count_if(pieces.begin(), pieces.end(), [](const Piece& piece) { return !piece.retiring; }));
}

/// Where a piece is (drawn coordinates)
static glm::vec3 piecePosition(const Piece& piece, unsigned now)
{
	return chipMotion(piece.path, std::max(0.f, static_cast<float>(static_cast<int32_t>(now - piece.startTime)) / 1000.f)).position;
}

/// Starts a piece crumbling away, with rubble where it can be seen
static void retirePiece(Piece& piece, bool onScreen, unsigned now)
{
	piece.retiring = true;
	piece.retireTime = now;
	if (onScreen)
	{
		ImpactContext rubble = piece.material;
		rubble.seed = piece.startTime * 2654435761u ^ now;
		const float left = 1.f - PIECE_CONTACT_SHED * static_cast<float>(piece.contactsShed);
		rubble.shade = piece.brightness.byte.r / UNDAMAGED_BRIGHTNESS;
		chipsSpawnCrumble(rubble, piecePosition(piece, now), left * piece.size, now);
	}
}

/// Crumbles away pieces until `incoming` more fit in the budget: those off screen first, then the oldest.
/// The pieces of the current throw are kept.
static void makeRoom(size_t incoming, unsigned now)
{
	const size_t standing = standingPieces();
	if (standing + incoming <= pieceBudget())
	{
		return;
	}
	struct Candidate
	{
		size_t index;
		bool onScreen;
		unsigned startTime;
	};
	std::vector<Candidate> candidates;
	for (size_t i = 0; i < pieces.size(); ++i)
	{
		if (!pieces[i].retiring && pieces[i].thrownWith != currentThrow)
		{
			const glm::vec3 position = piecePosition(pieces[i], now);
			candidates.push_back({i, clipXY(static_cast<int>(position.x), static_cast<int>(-position.z)), pieces[i].startTime});
		}
	}
	const size_t going = std::min(standing + incoming - pieceBudget(), candidates.size());
	std::partial_sort(candidates.begin(), candidates.begin() + static_cast<std::ptrdiff_t>(going), candidates.end(), [](const Candidate& a, const Candidate& b) {
		if (a.onScreen != b.onScreen)
		{
			return !a.onScreen;
		}
		return static_cast<int32_t>(a.startTime - b.startTime) < 0;
	});
	for (size_t k = 0; k < going; ++k)
	{
		retirePiece(pieces[candidates[k].index], candidates[k].onScreen, now);
	}
}

/// Seconds after launch that a piece landing on a structure's tile meets the structure
static float structureContact(const ChipPath& path, const STRUCTURE *psStructure)
{
	int height = 0;
	for (const iIMDShape *level = psStructure->sDisplay.imd ? psStructure->sDisplay.imd->displayModel() : nullptr; level != nullptr; level = level->next.get())
	{
		height = std::max(height, level->max.y);
	}
	const float top = static_cast<float>(psStructure->pos.z + height);
	for (float age = path.t1; age > 0.f; age -= 1.f / 60.f)
	{
		const glm::vec3 position = chipMotion(path, age).position;
		const int x = map_coord(static_cast<int>(position.x));
		const int y = map_coord(static_cast<int>(-position.z));
		if (position.y - path.radius >= top || !tileOnMap(gameWorld.map, x, y) || mapTile(gameWorld.map, x, y)->psObject != psStructure)
		{
			return age;
		}
	}
	return path.t1; // it was thrown from inside
}

/// Launches `models` as one piece from where they are, or crumbles it there if it would land off the map
static void launchPiece(const PieceModel *models, size_t count, const PieceLaunch& launch, unsigned effectTime, std::mt19937& rng)
{
	glm::vec3 velocity = launch.velocity;
	std::uniform_real_distribution<float> unit(0.f, 1.f);
	const glm::mat4& base = models[0].matrix;
	const glm::mat4 toBase = glm::inverse(base);

	// Bounds in the first model's frame
	glm::vec3 lo(FLT_MAX), hi(-FLT_MAX);
	for (size_t k = 0; k < count; ++k)
	{
		const glm::mat4 rel = toBase * models[k].matrix;
		const glm::vec3 mn = models[k].shape ? glm::vec3(models[k].shape->min) : models[k].place.lo;
		const glm::vec3 mx = models[k].shape ? glm::vec3(models[k].shape->max) : models[k].place.hi;
		for (int c = 0; c < 8; ++c)
		{
			const glm::vec3 corner((c & 1) ? mx.x : mn.x, (c & 2) ? mx.y : mn.y, (c & 4) ? mx.z : mn.z);
			const glm::vec3 p(rel * glm::vec4(corner, 1.f));
			lo = glm::min(lo, p);
			hi = glm::max(hi, p);
		}
	}
	const glm::vec3 extent = hi - lo;
	if (extent.x <= 0.f || extent.y <= 0.f || extent.z <= 0.f)
	{
		return;
	}
	const glm::vec3 centre = 0.5f * (lo + hi);

	Piece piece;
	for (size_t k = 0; k < count; ++k)
	{
		piece.shapes[k] = models[k].shape;
		piece.local[k] = glm::translate(-centre) * toBase * models[k].matrix;
	}
	piece.shapeCount = count;
	piece.wreck = launch.wreck;
	piece.batchPiece = models[0].place.batchPiece;
	piece.start = glm::normalize(glm::quat_cast(glm::mat3(base)));

	// Off-center pieces, like each side of the propulsion, fly away from the middle
	const glm::vec3 offset = glm::mat3(base) * glm::vec3(centre.x, 0.f, centre.z);
	if (glm::length(offset) > 1.f)
	{
		velocity += glm::normalize(offset) * launch.outward;
	}

	const float largest = std::max(extent.x, std::max(extent.y, extent.z));
	piece.path.restRadius = centre.y - lo.y;
	piece.path.p0 = glm::vec3(base * glm::vec4(centre, 1.f));
	// Tumbling clear of the ground needs about a third of its size, but a piece starting lower keeps its height
	const float ground = drawnGroundHeight(piece.path.p0.x, piece.path.p0.z);
	piece.path.radius = std::clamp(0.35f * largest, piece.path.restRadius, std::max(piece.path.restRadius, piece.path.p0.y - ground - 1.f));
	piece.path.p0.y = std::max(piece.path.p0.y, ground + piece.path.radius + 1.f);
	piece.path.v0 = velocity;
	piece.path.restitution = 0.3f;
	piece.path.retention = 0.4f;
	piece.path.spin = launch.spin;
	piece.path.maxHops = launch.hops;
	const bool lands = chipSolveLanding(piece.path.p0, piece.path.v0, piece.path.radius, CHIP_GRAVITY, drawnGroundHeight, piece.path.t1)
		|| chipFollowToLanding(piece.path.p0, piece.path.v0, piece.path.radius, CHIP_GRAVITY, drawnGroundHeight, piece.path.t1);
	const glm::vec2 landing(piece.path.p0.x + piece.path.v0.x * piece.path.t1, piece.path.p0.z + piece.path.v0.z * piece.path.t1);
	if (!lands || !worldOnMap(gameWorld.map, static_cast<int>(landing.x), static_cast<int>(-landing.y)))
	{
		ImpactContext rubble = launch.material;
		rubble.seed = effectTime * 2654435761u ^ static_cast<uint32_t>(pieces.size());
		rubble.shade = launch.brightness.byte.r / UNDAMAGED_BRIGHTNESS;
		chipsSpawnCrumble(rubble, piece.path.p0, largest, effectTime);
		return;
	}
	piece.path.slope = drawnGroundSlope(landing.x, landing.y);
	const MAPTILE *tile = mapTile(gameWorld.map, map_coord(static_cast<int>(landing.x)), map_coord(static_cast<int>(-landing.y)));
	piece.sinkAtLanding = terrainType(tile) == TER_WATER;
	piece.hitsStructure = !piece.sinkAtLanding && !launch.landOnStructures && TileHasStructure(tile);
	if (terrainType(tile) == TER_CLIFFFACE || glm::length(piece.path.slope) > 0.9f)
	{
		piece.path.maxHops = 0; // too steep to bounce: it slides to rest
	}

	const glm::vec3 flat(velocity.x, 0.f, velocity.z);
	const glm::vec3 across = (glm::length(flat) > 1.f) ? glm::normalize(glm::cross(glm::vec3(0.f, 1.f, 0.f), flat)) : randomFlat(rng);
	piece.axis = glm::normalize(across + glm::vec3(0.f, unit(rng) - 0.5f, 0.f));

	// It comes to rest on whichever side is nearest to down when it stops tumbling
	const glm::quat stopped = glm::angleAxis(chipMotion(piece.path, piece.path.t1 + 60.f).angle, piece.axis) * piece.start;
	piece.rest = restingPose(stopped, extent, piece.path.restRadius);

	// chipMotion bounces only when the ground-relative impact speed survives one bounce above the rest speed.
	// Otherwise the piece comes down at its resting height and turns onto its side after landing.
	const glm::vec3 v1 = piece.path.v0 - glm::vec3(0.f, CHIP_GRAVITY * piece.path.t1, 0.f);
	const float impact = -(v1.y - glm::dot(piece.path.slope, glm::vec2(v1.x, v1.z)));
	piece.softLanding = piece.path.maxHops == 0 || impact * piece.path.restitution < CHIP_REST_SPEED;
	// A piece of more than one model comes apart, and a piece of one breaks into what was cut from it
	const bool breakable = count > 1 || (launch.shards != nullptr && !launch.shards->places.empty());
	piece.breaks = breakable && launch.generation == 0 && !piece.softLanding && !piece.sinkAtLanding && !piece.hitsStructure && impact >= PIECE_BREAK_SPEED && largest >= PIECE_BREAK_SIZE;
	const float landingRadius = piece.softLanding ? piece.path.restRadius : std::max(piece.path.radius, piece.path.restRadius);
	// Where it never gets that high, it rises to its resting height as it settles
	float landingTime = 0.f;
	if (landingRadius != piece.path.radius
	    && chipSolveLanding(piece.path.p0, piece.path.v0, landingRadius, CHIP_GRAVITY, drawnGroundHeight, landingTime))
	{
		piece.path.radius = landingRadius;
		piece.path.t1 = landingTime;
	}

	piece.sinkDepth = largest + 4.f;
	piece.size = largest;
	piece.life = piece.path.t1 + (piece.softLanding ? PIECE_SOFT_SETTLE_TIME : PIECE_HOPS_TIME) + launch.groundTime;
	if (piece.hitsStructure)
	{
		piece.life = structureContact(piece.path, static_cast<const STRUCTURE *>(tile->psObject));
	}
	piece.landOnStructures = launch.landOnStructures;
	piece.crumbles = launch.crumbles;
	piece.shards = launch.shards;
	if (piece.crumbles)
	{
		piece.contactCount = std::min(chipContactTimes(piece.path, piece.contacts.data(), PIECE_CONTACTS), PIECE_CONTACTS);
	}
	piece.generation = launch.generation;
	piece.colour = launch.colour;
	piece.brightness = launch.brightness;
	piece.material = launch.material;
	piece.startTime = effectTime;
	piece.thrownWith = currentThrow;

	makeRoom(1, effectTime);
	if (pieces.size() >= PIECE_LIMIT)
	{
		// The one furthest into crumbling away goes, or failing that the oldest
		auto going = pieces.begin();
		for (auto it = pieces.begin(); it != pieces.end(); ++it)
		{
			if (it->retiring && (!going->retiring || static_cast<int32_t>(it->retireTime - going->retireTime) < 0))
			{
				going = it;
			}
		}
		pieces.erase(going);
	}
	pieces.push_back(piece);
}

/// The killing hit's horizontal push (drawn coordinates, unit or zero) and weight, or a moderate blast without one
static void killPush(const ImpactContext *kill, glm::vec3& push, float& weight)
{
	push = glm::vec3(0.f);
	weight = 0.3f;
	if (kill != nullptr)
	{
		const glm::vec3 flat(kill->direction.x, 0.f, -kill->direction.z);
		push = (glm::length(flat) > 0.f) ? glm::normalize(flat) : glm::vec3(0.f);
		weight = kill->weight;
	}
}

/// A turret's velocity: light, so it flies up and along the hit
static glm::vec3 turretVelocity(const glm::vec3& push, float weight, std::mt19937& rng)
{
	std::uniform_real_distribution<float> unit(0.f, 1.f);
	return glm::vec3(0.f, (140.f + 260.f * weight) * (0.8f + 0.4f * unit(rng)), 0.f)
		+ push * (60.f + 300.f * weight) * (0.75f + 0.5f * unit(rng))
		+ randomFlat(rng) * 60.f * unit(rng);
}

static float randomSpin(float lo, float hi, std::mt19937& rng)
{
	std::uniform_real_distribution<float> unit(0.f, 1.f);
	return (lo + (hi - lo) * unit(rng)) * (unit(rng) < 0.5f ? -1.f : 1.f);
}

void destructionThrowDroid(const DROID *psDroid, const ImpactContext *kill, unsigned effectTime)
{
	++currentThrow;
	if (!destructionRemastered() || !nearScreen(psDroid))
	{
		return;
	}
	const std::vector<DroidPartModel> models = droidPartModels(psDroid, effectTime);
	if (models.empty())
	{
		return;
	}
	std::mt19937 rng(psDroid->id * 2654435761u ^ effectTime);
	std::uniform_real_distribution<float> unit(0.f, 1.f);

	// Carried along at the droid's speed, and pushed along the killing hit
	const int speed = psDroid->sMove.speed;
	const glm::vec3 carried(iSinR(psDroid->sMove.moveDir, speed), 0.f, -iCosR(psDroid->sMove.moveDir, speed));
	glm::vec3 push;
	float weight;
	killPush(kill, push, weight);
	const int colour = getPlayerColour(psDroid->player);
	ImpactContext material;
	material.surface = ImpactSurface::Droid;
	material.paint = pal_GetTeamColour(colour);

	for (int part = 0; part < MAX_WEAPONS + 2; ++part)
	{
		std::array<PieceModel, PIECE_SHAPES> gathered;
		size_t count = 0;
		bool propulsion = false;
		for (const DroidPartModel& model : models)
		{
			if (model.part == part && count < PIECE_SHAPES)
			{
				gathered[count++] = {model.shape, model.matrix, CutPlace()};
				propulsion = model.propulsion;
			}
		}
		if (count == 0)
		{
			continue;
		}
		// The propulsion is heavy and mostly falls off to the sides, each side on its own
		auto launch = [&](const PieceModel *pieceModels, size_t pieceCount, Shards *shards) {
			PieceLaunch thrown;
			thrown.velocity = carried + (propulsion
				? glm::vec3(0.f, (70.f + 130.f * weight) * (0.8f + 0.4f * unit(rng)), 0.f)
					+ push * (27.f + 135.f * weight) * (0.75f + 0.5f * unit(rng))
					+ randomFlat(rng) * 60.f * unit(rng)
				: turretVelocity(push, weight, rng));
			thrown.outward = propulsion ? 30.f + 150.f * weight : 0.f;
			thrown.spin = propulsion ? randomSpin(2.f, 4.f, rng) : randomSpin(4.f, 9.f, rng);
			thrown.hops = 2;
			thrown.groundTime = 2.5f + 1.5f * unit(rng);
			thrown.colour = colour;
			thrown.brightness = pal_SetBrightness(static_cast<UBYTE>(110 + 40 * unit(rng)));
			thrown.material = material;
			thrown.shards = shards;
			launchPiece(pieceModels, pieceCount, thrown, effectTime, rng);
		};
		PropulsionCut *sides = (propulsion && count == 1) ? &destructionPropulsionCut(gathered[0].shape) : nullptr;
		if (sides != nullptr && !sides->sides.empty())
		{
			for (PropulsionSide& side : sides->sides)
			{
				const PieceModel sideModel = {destructionSideModel(side, *gathered[0].shape), gathered[0].matrix, CutPlace()};
				if (sideModel.shape != nullptr)
				{
					launch(&sideModel, 1, &side.shards);
				}
			}
		}
		else
		{
			launch(gathered.data(), count, (count == 1) ? &destructionShards(gathered[0].shape) : nullptr);
		}
	}
}

/// Throws a structure's weapon, sensor or ECM turrets on one model level, as its renderer places them
static void throwStructureTurrets(const STRUCTURE *psStructure, const iIMDShape *level, const glm::mat4& matrix, const glm::vec3& push,
                                  float weight, int colour, const ImpactContext& material, unsigned effectTime, std::mt19937& rng)
{
	std::uniform_real_distribution<float> unit(0.f, 1.f);
	for (int i = 0; i < std::max<int>(1, psStructure->numWeaps) && static_cast<size_t>(i) < level->connectors.size(); ++i)
	{
		const iIMDBaseShape *weapon = nullptr;
		const iIMDBaseShape *mount = nullptr;
		if (psStructure->asWeaps[i].nStat > 0)
		{
			weapon = asWeaponStats[psStructure->asWeaps[i].nStat].pIMD;
			mount = asWeaponStats[psStructure->asWeaps[i].nStat].pMountGraphic;
		}
		else if (i == 0 && psStructure->pStructureType->pECM != nullptr)
		{
			weapon = psStructure->pStructureType->pECM->pIMD;
			mount = psStructure->pStructureType->pECM->pMountGraphic;
		}
		else if (i == 0 && psStructure->pStructureType->pSensor != nullptr)
		{
			weapon = psStructure->pStructureType->pSensor->pIMD;
			mount = psStructure->pStructureType->pSensor->pMountGraphic;
		}
		if (weapon == nullptr)
		{
			continue;
		}
		const Rotation rot = structureGetInterpolatedWeaponRotation(psStructure, i, effectTime);
		glm::mat4 turret = matrix * glm::translate(glm::vec3(level->connectors[i].xzy())) * glm::rotate(UNDEG(-rot.direction), glm::vec3(0.f, 1.f, 0.f));
		std::array<PieceModel, PIECE_SHAPES> models;
		size_t count = 0;
		if (mount != nullptr)
		{
			const iIMDShape *mountShape = mount->displayModel();
			models[count++] = {mountShape, turret, CutPlace()};
			if (!mountShape->connectors.empty())
			{
				turret *= glm::translate(glm::vec3(mountShape->connectors[0].xzy()));
			}
		}
		turret *= glm::rotate(UNDEG(rot.pitch), glm::vec3(1.f, 0.f, 0.f));
		models[count++] = {weapon->displayModel(), turret, CutPlace()};
		PieceLaunch thrown;
		thrown.velocity = turretVelocity(push, weight, rng);
		thrown.spin = randomSpin(4.f, 9.f, rng);
		thrown.hops = 2;
		thrown.groundTime = 2.5f + 1.5f * unit(rng);
		thrown.colour = colour;
		thrown.brightness = pal_SetBrightness(static_cast<UBYTE>(110 + 40 * unit(rng)));
		thrown.landOnStructures = true;
		thrown.material = material;
		thrown.shards = (count == 1) ? &destructionShards(models[0].shape) : nullptr;
		launchPiece(models.data(), count, thrown, effectTime, rng);
	}
}

/// Whether what was thrown at `startTime` shows yet. An object is destroyed in a game tick, which is up to a tick ahead of
/// what is drawn, and is itself drawn until then.
static bool hasStarted(unsigned startTime, unsigned now)
{
	return static_cast<int32_t>(now - startTime) >= 0;
}

/// The textures and buffers the wrecks are drawn with, made the first time
static bool ensureWreckDrawing()
{
	WreckDrawing& d = wreckDrawing;
	if (d.ready || d.failed)
	{
		return d.ready;
	}
	const size_t sets = gfx_api::context::get().maxFramesInFlight() + 1;
	for (size_t i = 0; i < sets; ++i)
	{
		d.poseTextures.emplace_back(gfx_api::context::get().create_texture(1, POSES_PER_ROW * POSE_BYTES / 4, POSE_ROWS,
			gfx_api::pixel_format::FORMAT_RGBA8_UNORM_PACK8, "destruction piece poses"));
		d.instanceBuffers.emplace_back(gfx_api::context::get().create_buffer_object(gfx_api::buffer::usage::vertex_buffer,
			gfx_api::context::buffer_storage_hint::stream_draw, "destruction piece instances"));
		if (!d.poseTextures.back() || !d.instanceBuffers.back())
		{
			debug(LOG_ERROR, "Couldn't create what destroyed structures' pieces are drawn with: they crumble into rubble instead");
			d.poseTextures.clear();
			d.instanceBuffers.clear();
			d.failed = true;
			return false;
		}
	}
	d.ready = true;
	return true;
}

bool destructionPiecesBatched()
{
	return destructionRemastered() && pie_InstancedMeshRendering();
}

/// Whether a destroyed structure's pieces are drawn together now
static bool batching()
{
	return destructionPiecesBatched() && ensureWreckDrawing();
}

/// A wreck for a destroyed structure's pieces
static int startWreck(const PieceBatch *batch, const glm::vec3& origin, int colour)
{
	auto wreck = std::find_if(wrecks.begin(), wrecks.end(), [](const Wreck& candidate) { return !candidate.active; });
	if (wreck == wrecks.end())
	{
		wreck = wrecks.emplace(wrecks.end());
	}
	*wreck = Wreck();
	wreck->batch = batch;
	wreck->origin = origin;
	wreck->teamcolour = pal_GetTeamColour(colour).rgba();
	wreck->active = true;
	return static_cast<int>(wreck - wrecks.begin());
}

void destructionThrowStructure(const STRUCTURE *psStructure, const ImpactContext *kill, unsigned effectTime)
{
	++currentThrow;
	// One being built is drawn growing out of the ground
	if (!destructionRemastered() || psStructure->status != SS_BUILT || psStructure->sDisplay.imd == nullptr || !nearScreen(psStructure))
	{
		return;
	}
	const iIMDShape *model = getFactionDisplayIMD(getPlayerFaction(psStructure->player), psStructure->sDisplay.imd->displayModel());
	if (model == nullptr)
	{
		return;
	}
	std::mt19937 rng(psStructure->id * 2654435761u ^ effectTime);
	std::uniform_real_distribution<float> unit(0.f, 1.f);
	glm::vec3 push;
	float weight;
	killPush(kill, push, weight);
	const int colour = getPlayerColour(psStructure->player);
	ImpactContext material;
	material.surface = ImpactSurface::Structure;
	material.objectType = static_cast<uint8_t>(psStructure->pStructureType->type);
	const glm::vec3 middle(psStructure->pos.x, psStructure->pos.z, -psStructure->pos.y);
	const glm::mat4 matrix = glm::translate(middle) * glm::rotate(UNDEG(-psStructure->rot.direction), glm::vec3(0.f, 1.f, 0.f));

	// A large structure collapses into the ground, throwing fragments only from its top and edges.
	// A smaller one breaks apart. Which fragments it throws was chosen when its model was cut.
	const StructureBounds bounds = getStructureBounds(psStructure);
	const bool collapsing = bounds.size.x * bounds.size.y >= DESTRUCTION_COLLAPSE_TILES;
	StructureCut& cut = destructionStructureCut(model, collapsing);
	// Its pieces are drawn together where meshes are drawn instanced, otherwise one by one
	const PieceBatch *batch = batching() ? destructionStructureBatch(cut) : nullptr;
	const int wreck = (batch != nullptr) ? startWreck(batch, middle, colour) : -1;
	if (collapsing)
	{
		Collapse collapse;
		collapse.model = model;
		collapse.middle = middle;
		collapse.turn = glm::angleAxis(UNDEG(-psStructure->rot.direction), glm::vec3(0.f, 1.f, 0.f));
		const glm::vec3 toward = (glm::length(push) > 0.f) ? push : randomFlat(rng);
		collapse.tiltAxis = glm::normalize(glm::cross(glm::vec3(0.f, 1.f, 0.f), toward));
		collapse.tilt = glm::radians(4.f + 8.f * weight) * (0.8f + 0.4f * unit(rng));
		float height = 0.f;
		for (const iIMDShape *level = model; level != nullptr; level = level->next.get())
		{
			height = std::max(height, static_cast<float>(level->max.y));
		}
		collapse.depth = height + 16.f;
		collapse.halfSize = glm::vec2(world_coord(bounds.size.x), world_coord(bounds.size.y)) * 0.5f;
		collapse.colour = colour;
		collapse.material = material;
		collapse.startTime = effectTime;
		if (collapses.size() >= COLLAPSE_LIMIT)
		{
			collapses.erase(collapses.begin());
		}
		collapses.push_back(collapse);
	}
	// Where it is crowded, it throws fewer: the first of its fragments, which are spread over it
	const float crowding = std::clamp(2.f * static_cast<float>(standingPieces()) / static_cast<float>(pieceBudget()) - 1.f, 0.f, 1.f);
	const size_t throwing = std::max(std::min<size_t>(cut.fragments.size(), 4),
		static_cast<size_t>(std::lround(static_cast<float>(cut.fragments.size()) * pieceShare() * (1.f - 0.75f * crowding))));
	makeRoom(throwing, effectTime);
	// Out from the middle and along the hit: a heavy hit blows it apart, a light one lets it crumble
	auto fragmentVelocity = [&](const glm::vec3& out) {
		return glm::vec3(0.f, (60.f + 240.f * weight) * (0.5f + unit(rng)), 0.f)
			+ push * (40.f + 320.f * weight) * (0.5f + unit(rng))
			+ out * (40.f + 160.f * weight) * (0.5f + unit(rng))
			+ randomFlat(rng) * 30.f * unit(rng);
	};
	// What isn't thrown of a structure that breaks apart crumbles into rubble
	std::vector<const RubblePoint *> rubblePoints;
	auto leave = [&rubblePoints](const std::vector<RubblePoint>& points) {
		for (const RubblePoint& point : points)
		{
			rubblePoints.push_back(&point);
		}
	};
	leave(cut.rubble);
	for (size_t index = throwing; index < cut.fragments.size(); ++index)
	{
		leave(cut.fragments[index].rubble);
	}
	for (size_t index = 0; index < throwing; ++index)
	{
		CutFragment& fragment = cut.fragments[index];
		PieceModel piece = {nullptr, matrix, fragment.place};
		if (batch == nullptr)
		{
			piece.shape = destructionFragmentModel(fragment);
		}
		if (batch == nullptr && piece.shape == nullptr)
		{
			leave(fragment.rubble); // its mesh went into a batch that couldn't be drawn
			continue;
		}
		const glm::vec3 centre(matrix * glm::vec4(fragment.place.centre(), 1.f));
		glm::vec3 out(centre.x - middle.x, 0.f, centre.z - middle.z);
		out = (glm::length(out) > 1.f) ? glm::normalize(out) : randomFlat(rng);
		PieceLaunch launch;
		launch.velocity = fragmentVelocity(out);
		launch.spin = randomSpin(1.f, 4.f, rng);
		launch.hops = 2;
		launch.groundTime = 2.f + 1.5f * unit(rng);
		launch.crumbles = true;
		launch.colour = colour;
		launch.brightness = pal_SetBrightness(static_cast<UBYTE>(STRUCTURE_DESTROYED_BRIGHTNESS + 40 * unit(rng)));
		launch.landOnStructures = true;
		launch.material = material;
		launch.shards = &fragment.shards;
		launch.wreck = wreck;
		launchPiece(&piece, 1, launch, effectTime, rng);
	}
	if (!collapsing)
	{
		const float limit = glm::mix(static_cast<float>(RUBBLE_LIMIT), static_cast<float>(RUBBLE_CROWDED), crowding);
		const size_t count = std::min(rubblePoints.size(), static_cast<size_t>(limit));
		std::vector<RubbleSource> sources;
		for (size_t i = 0; i < count; ++i)
		{
			const RubblePoint& point = *rubblePoints[i * rubblePoints.size() / count];
			RubbleSource source;
			source.position = glm::vec3(matrix * glm::vec4(point.position, 1.f));
			source.normal = glm::vec3(matrix * glm::vec4(point.normal, 0.f));
			glm::vec3 out(source.position.x - middle.x, 0.f, source.position.z - middle.z);
			out = (glm::length(out) > 1.f) ? glm::normalize(out) : randomFlat(rng);
			source.velocity = RUBBLE_BLAST * fragmentVelocity(out);
			sources.push_back(source);
		}
		ImpactContext rubble = material;
		rubble.seed = psStructure->id * 2654435761u ^ (effectTime + 1);
		rubble.paint = pal_GetTeamColour(colour);
		rubble.shade = STRUCTURE_DESTROYED_BRIGHTNESS / UNDAMAGED_BRIGHTNESS;
		chipsSpawnRubble(rubble, sources, effectTime);
	}
	for (const iIMDShape *level = model; level != nullptr; level = level->next.get())
	{
		if (!level->connectors.empty())
		{
			throwStructureTurrets(psStructure, level, matrix, push, weight, colour, material, effectTime, rng);
		}
	}
}

/// Queues the collapsing structures near the screen, and forgets those that have sunk away
static void drawCollapses(const glm::mat4& viewMatrix, unsigned now)
{
	collapses.erase(std::remove_if(collapses.begin(), collapses.end(), [now](const Collapse& collapse) {
		return static_cast<float>(static_cast<int32_t>(now - collapse.startTime)) / 1000.f > COLLAPSE_TIME;
	}), collapses.end());
	for (const Collapse& collapse : collapses)
	{
		if (!hasStarted(collapse.startTime, now) || !clipXYNear(static_cast<int>(collapse.middle.x), static_cast<int>(-collapse.middle.z), DRAW_MARGIN))
		{
			continue;
		}
		const float t = std::clamp(static_cast<float>(static_cast<int32_t>(now - collapse.startTime)) / 1000.f / COLLAPSE_TIME, 0.f, 1.f);
		// It shudders, then sinks faster and faster while tipping over, darkening with dust
		const float shudder = (t < 0.2f) ? 2.f * std::sin(t * 90.f) * (1.f - t / 0.2f) : 0.f;
		const glm::vec3 position = collapse.middle + glm::vec3(shudder, -collapse.depth * t * t, 0.f);
		const float tip = collapse.tilt * t * t * (3.f - 2.f * t);
		const glm::mat4 matrix = glm::translate(position) * glm::mat4_cast(glm::angleAxis(tip, collapse.tiltAxis) * collapse.turn);
		const PIELIGHT brightness = pal_SetBrightness(static_cast<UBYTE>(STRUCTURE_DESTROYED_BRIGHTNESS - 40.f * t));
		for (const iIMDShape *level = collapse.model; level != nullptr; level = level->next.get())
		{
			pie_Draw3DShape(level, 0, collapse.colour, brightness, pie_SHADOW, 0, matrix, viewMatrix);
		}
	}
}

/// A piece breaks where it first lands, into smaller pieces bouncing off from there, with a little rubble.
/// A turret's mount and weapon come apart, and anything else breaks into the pieces cut from its model.
static void breakPiece(const Piece& piece, unsigned now)
{
	++currentThrow;
	const ChipPose pose = chipMotion(piece.path, piece.path.t1);
	const glm::mat4 frame = glm::translate(pose.position) * glm::mat4_cast(glm::angleAxis(pose.angle, piece.axis) * piece.start);
	std::vector<PieceModel> models;
	if (piece.shapeCount > 1)
	{
		for (size_t k = 0; k < piece.shapeCount; ++k)
		{
			models.push_back({piece.shapes[k], frame * piece.local[k], CutPlace()});
		}
	}
	else if (piece.shards != nullptr && piece.wreck >= 0)
	{
		for (const CutPlace& place : piece.shards->places)
		{
			models.push_back({nullptr, frame * piece.local[0], place});
		}
	}
	else if (piece.shards != nullptr)
	{
		for (const std::unique_ptr<iIMDShape>& shard : destructionShardModels(*piece.shards))
		{
			models.push_back({shard.get(), frame * piece.local[0], CutPlace()});
		}
	}
	if (models.empty())
	{
		Piece whole = piece;
		whole.breaks = false;
		pieces.push_back(whole);
		return;
	}

	std::mt19937 rng(piece.startTime * 2654435761u ^ static_cast<uint32_t>(piece.size * 1000.f));
	std::uniform_real_distribution<float> unit(0.f, 1.f);
	// Its landing speed, bounced: down turns up and loses most of it, sideways keeps some
	const glm::vec3 landing = piece.path.v0 - glm::vec3(0.f, CHIP_GRAVITY * piece.path.t1, 0.f);
	const glm::vec3 bounce(0.45f * landing.x, 0.3f * std::abs(landing.y), 0.45f * landing.z);
	for (const PieceModel& model : models)
	{
		const glm::vec3 middle = model.shape ? glm::vec3(model.shape->min + model.shape->max) * 0.5f : model.place.centre();
		const glm::vec3 centre(model.matrix * glm::vec4(middle, 1.f));
		glm::vec3 apart(centre.x - pose.position.x, 0.f, centre.z - pose.position.z);
		apart = (glm::length(apart) > 1.f) ? glm::normalize(apart) : randomFlat(rng);
		PieceLaunch thrown;
		thrown.velocity = bounce + apart * (50.f + 60.f * unit(rng)) + glm::vec3(0.f, 40.f + 40.f * unit(rng), 0.f);
		thrown.spin = randomSpin(3.f, 8.f, rng);
		thrown.hops = piece.crumbles ? 2 : 1;
		thrown.groundTime = 1.2f + 1.f * unit(rng);
		thrown.crumbles = piece.crumbles;
		thrown.colour = piece.colour;
		thrown.brightness = piece.brightness;
		thrown.landOnStructures = piece.landOnStructures;
		thrown.material = piece.material;
		thrown.generation = piece.generation + 1;
		thrown.wreck = piece.wreck;
		launchPiece(&model, 1, thrown, now, rng);
	}
	ImpactContext rubble = piece.material;
	rubble.seed = piece.startTime * 2654435761u ^ now;
	rubble.shade = piece.brightness.byte.r / UNDAMAGED_BRIGHTNESS;
	chipsSpawnCrumble(rubble, pose.position, 0.7f * piece.size, now);
}

/// Draws the wrecks in a mesh pass (the extra opaque mesh draw): the range of its fragments each shows, and of what they
/// break into, where the pass sees it. Instances next to each other that show the same pieces share a draw.
static void drawWrecks(const MeshPassContext& pass)
{
	WreckDrawing& d = wreckDrawing;
	if (d.instances.empty() || !d.ready)
	{
		return;
	}
	gfx_api::texture *poses = d.poseTextures[d.current].get();
	gfx_api::buffer *instanceBuffer = d.instanceBuffers[d.current].get();
	// A shadow map's depth reaches back to whatever casts into it, so only its sides cull
	const glm::mat4 viewProjection = pass.globalUniforms.ProjectionMatrix * pass.globalUniforms.ViewMatrix;
	const bool shadow = pass.depthPassMode == MeshDepthPassMode::ShadowMap;
	auto seen = [&](const PiecesShown& shown) {
		std::array<int, 6> outside = {};
		for (int corner = 0; corner < 8; ++corner)
		{
			const glm::vec4 p = viewProjection * glm::vec4((corner & 1) ? shown.hi.x : shown.lo.x, (corner & 2) ? shown.hi.y : shown.lo.y, (corner & 4) ? shown.hi.z : shown.lo.z, 1.f);
			outside[0] += p.x < -p.w;
			outside[1] += p.x > p.w;
			outside[2] += p.y < -p.w;
			outside[3] += p.y > p.w;
			outside[4] += p.z < -p.w;
			outside[5] += p.z > p.w;
		}
		const size_t planes = shadow ? 4 : 6;
		return std::none_of(outside.begin(), outside.begin() + planes, [](int count) { return count == 8; });
	};
	std::vector<uint8_t> inView;
	inView.reserve(d.instances.size());
	for (const WreckDrawing::Instance& instance : d.instances)
	{
		inView.push_back(seen(instance.shown));
	}
	auto drawAll = [&](auto& pso, auto&& perBatch) {
		gfx_api::buffer *boundIndices = nullptr;
		size_t run = 1;
		for (size_t i = 0; i < d.instances.size(); i += run)
		{
			run = 1;
			const WreckDrawing::Instance& first = d.instances[i];
			if (!inView[i])
			{
				continue;
			}
			while (i + run < d.instances.size() && inView[i + run] && d.instances[i + run].batch == first.batch && d.instances[i + run].shown.range == first.shown.range)
			{
				++run;
			}
			const PieceBatch& batch = *first.batch;
			if (boundIndices != batch.indices.get())
			{
				perBatch(batch);
				gfx_api::context::get().bind_index_buffer(*batch.indices, gfx_api::index_type::u32);
				boundIndices = batch.indices.get();
			}
			gfx_api::context::get().bind_vertex_buffers(0, {
				std::make_tuple(batch.positions.get(), size_t(0)),
				std::make_tuple(batch.normals.get(), size_t(0)),
				std::make_tuple(batch.texcoords.get(), size_t(0)),
				std::make_tuple(batch.tangents.get(), size_t(0)),
				std::make_tuple(instanceBuffer, i * sizeof(gfx_api::DestructionPieceInstance)) });
			const uint32_t firstIndex = batch.pieceIndices[first.shown.range.first];
			pso.draw_elements_instanced(batch.pieceIndices[first.shown.range.end] - firstIndex, firstIndex * sizeof(uint32_t), run);
		}
		if (boundIndices != nullptr)
		{
			gfx_api::context::get().unbind_index_buffer(*boundIndices);
		}
	};
	const gfx_api::Draw3DShapeInstancedDepthOnlyGlobalUniforms depthGlobals = {pass.globalUniforms.ProjectionMatrix, pass.globalUniforms.ViewMatrix};

	switch (pass.depthPassMode)
	{
	case MeshDepthPassMode::None:
	{
		auto& pso = gfx_api::DestructionPiecePSO::get();
		pso.bind();
		pso.set_uniforms_at<0>(pass.globalUniforms);
		drawAll(pso, [&](const PieceBatch& batch) {
			const iIMDShapeTextures& textures = batch.textures->getTextures();
			gfx_api::texture *tcmask = (textures.tcmaskpage != iV_TEX_INVALID) ? &pie_Texture(textures.tcmaskpage) : nullptr;
			gfx_api::texture *normalMap = (textures.normalpage != iV_TEX_INVALID) ? &pie_Texture(textures.normalpage) : nullptr;
			gfx_api::texture *specular = (textures.specularpage != iV_TEX_INVALID) ? &pie_Texture(textures.specularpage) : nullptr;
			const gfx_api::Draw3DShapeInstancedPerMeshUniforms mesh {
				tcmask ? 1 : 0, normalMap ? 1 : 0, specular ? 1 : 0, batch.tangentSpace ? 1 : 0, 0, static_cast<int>(gfx_api::ForwardFogOutput::Disabled),
				gfx_api::context::get().linearLightingEnabled() ? 1 : 0
			};
			pso.set_uniforms_at<1>(mesh);
			pso.bind_textures(&pie_Texture(textures.texpage), tcmask, normalMap, specular, pass.lighting.shadowMap, pass.lightmapTexture, pass.lighting.contactShadow, poses);
		});
		break;
	}
	case MeshDepthPassMode::ShadowMap:
	{
		auto& pso = gfx_api::DestructionPieceShadowPSO::get();
		pso.bind();
		pso.set_uniforms_at<0>(depthGlobals);
		pso.bind_textures(poses);
		drawAll(pso, [](const PieceBatch&) {});
		break;
	}
	case MeshDepthPassMode::ScenePrepass:
	{
		auto& pso = gfx_api::DestructionPieceDepthPrepassPSO::get();
		pso.bind();
		pso.set_uniforms_at<0>(depthGlobals);
		gfx_api::Draw3DShapeDepthPrepassMeshUniforms mesh;
		mesh.hasTangents = 0;
		pso.set_uniforms_at<1>(mesh);
		pso.bind_textures(poses);
		drawAll(pso, [](const PieceBatch&) {});
		break;
	}
	case MeshDepthPassMode::ScenePrepassDepthOnly:
	{
		auto& pso = gfx_api::DestructionPieceDepthPrepassDepthOnlyPSO::get();
		pso.bind();
		pso.set_uniforms_at<0>(depthGlobals);
		pso.bind_textures(poses);
		drawAll(pso, [](const PieceBatch&) {});
		break;
	}
	}
}

void destructionDeclarePipelines(MeshDepthPassMode depthPassMode, std::vector<void (*)()>& out)
{
	if (!destructionPiecesBatched())
	{
		return;
	}
	switch (depthPassMode)
	{
	case MeshDepthPassMode::None:
		out.push_back(&gfx_api::DestructionPiecePSO::prewarm);
		break;
	case MeshDepthPassMode::ShadowMap:
		out.push_back(&gfx_api::DestructionPieceShadowPSO::prewarm);
		break;
	case MeshDepthPassMode::ScenePrepass:
		out.push_back(&gfx_api::DestructionPieceDepthPrepassPSO::prewarm);
		break;
	case MeshDepthPassMode::ScenePrepassDepthOnly:
		out.push_back(&gfx_api::DestructionPieceDepthPrepassDepthOnlyPSO::prewarm);
		break;
	}
}

/// The time (as graphicsTime) `seconds` into something that started at `startTime`
static unsigned timeInto(unsigned startTime, float seconds)
{
	return startTime + static_cast<unsigned>(std::lround(1000.f * seconds));
}

void destructionUpdate()
{
	const unsigned now = graphicsTime;
	destructionModelsCollect();
	// Wrecks are drawn in the mesh passes, shadows included
	const bool batched = batching();
	if (batched != wreckDrawing.registered)
	{
		pie_SetExtraOpaqueMeshDraw(ExtraMeshDraw::DestructionPieces, batched ? drawWrecks : nullptr, true);
		wreckDrawing.registered = batched;
	}

	// A collapsing structure throws up dust around its footprint as it goes down
	for (Collapse& collapse : collapses)
	{
		const float t = static_cast<float>(static_cast<int32_t>(now - collapse.startTime)) / 1000.f / COLLAPSE_TIME;
		while (collapse.dustBursts < 3 && t >= 0.15f + 0.3f * collapse.dustBursts)
		{
			std::mt19937 rng(collapse.startTime * 2654435761u ^ static_cast<uint32_t>(collapse.dustBursts));
			std::uniform_real_distribution<float> unit(-1.f, 1.f);
			for (int i = 0; i < 4; ++i)
			{
				// A point on the footprint's edge
				glm::vec2 edge(unit(rng), unit(rng));
				(i % 2 == 0 ? edge.x : edge.y) = (unit(rng) < 0.f) ? -1.f : 1.f;
				const float x = collapse.middle.x + edge.x * collapse.halfSize.x;
				const float z = collapse.middle.z + edge.y * collapse.halfSize.y;
				ImpactContext dust = collapse.material;
				dust.seed = collapse.startTime * 2654435761u ^ static_cast<uint32_t>(collapse.dustBursts * 4 + i);
				dust.shade = (STRUCTURE_DESTROYED_BRIGHTNESS - 40.f * std::min(t, 1.f)) / UNDAMAGED_BRIGHTNESS;
				chipsSpawnCrumble(dust, glm::vec3(x, drawnGroundHeight(x, z), z), 64.f, timeInto(collapse.startTime, COLLAPSE_TIME * (0.15f + 0.3f * static_cast<float>(collapse.dustBursts))));
			}
			++collapse.dustBursts;
		}
	}

	if (pieces.empty())
	{
		wrecks.clear();
		return;
	}
	// A piece that lands hard enough breaks there. A crumbling one sheds rubble at each contact and crumbles away at its last,
	// and any other crumbles away when it has lain long enough. Rubble is thrown at the time each happened, so that
	// what happened a while ago (ex. while fast-forwarding) leaves none.
	std::vector<Piece> breaking;
	auto crumble = [](const Piece& piece, const glm::vec3& position, float size, float age) {
		const unsigned when = timeInto(piece.startTime, age);
		ImpactContext rubble = piece.material;
		rubble.seed = piece.startTime * 2654435761u ^ when ^ static_cast<uint32_t>(piece.contactsShed);
		rubble.shade = piece.brightness.byte.r / UNDAMAGED_BRIGHTNESS;
		chipsSpawnCrumble(rubble, position, size, when);
	};
	auto finished = [now, &breaking, &crumble](Piece& piece, size_t standing) {
		if (piece.retiring)
		{
			return static_cast<int32_t>(now - piece.retireTime) >= static_cast<int32_t>(1000.f * PIECE_RETIRE_TIME);
		}
		const float age = static_cast<float>(static_cast<int32_t>(now - piece.startTime)) / 1000.f;
		if (piece.sinkAtLanding)
		{
			return age > piece.path.t1 + PIECE_SINK_TIME;
		}
		if (piece.breaks && age >= piece.path.t1)
		{
			// Where it is crowded, it crumbles where it lands instead
			const size_t parts = (piece.shapeCount > 1) ? piece.shapeCount : (piece.shards != nullptr) ? piece.shards->places.size() : 0;
			if (standing + parts > pieceBudget() + 1)
			{
				crumble(piece, chipMotion(piece.path, piece.path.t1).position, piece.size, piece.path.t1);
				return true;
			}
			breaking.push_back(piece);
			return true;
		}
		if (piece.crumbles)
		{
			while (piece.contactsShed < piece.contactCount && age >= piece.contacts[piece.contactsShed])
			{
				const float left = 1.f - PIECE_CONTACT_SHED * static_cast<float>(piece.contactsShed);
				const glm::vec3 position = chipMotion(piece.path, piece.contacts[piece.contactsShed]).position;
				if (piece.contactsShed == piece.contactCount - 1)
				{
					crumble(piece, position, left * piece.size, piece.contacts[piece.contactsShed]);
					return true;
				}
				crumble(piece, position, PIECE_CONTACT_SHED * piece.size, piece.contacts[piece.contactsShed]);
				++piece.contactsShed;
			}
		}
		if (age > piece.life)
		{
			crumble(piece, chipMotion(piece.path, piece.life).position, piece.size, piece.life);
			if (piece.hitsStructure)
			{
				return true;
			}
			piece.retiring = true;
			piece.retireTime = timeInto(piece.startTime, piece.life);
		}
		return false;
	};
	do
	{
		breaking.clear();
		const size_t standing = standingPieces();
		size_t kept = 0;
		for (size_t i = 0; i < pieces.size(); ++i)
		{
			if (!finished(pieces[i], standing))
			{
				if (kept != i)
				{
					pieces[kept] = std::move(pieces[i]);
				}
				++kept;
			}
		}
		pieces.erase(pieces.begin() + static_cast<std::ptrdiff_t>(kept), pieces.end());
		for (const Piece& piece : breaking)
		{
			breakPiece(piece, timeInto(piece.startTime, piece.path.t1));
		}
		// What they broke into may already be done too, but doesn't break again
	} while (!breaking.empty());

	// A wreck is done once its last piece is
	std::vector<uint8_t> inUse(wrecks.size(), 0);
	for (const Piece& piece : pieces)
	{
		if (piece.wreck >= 0)
		{
			inUse[static_cast<size_t>(piece.wreck)] = 1;
		}
	}
	for (size_t i = 0; i < wrecks.size(); ++i)
	{
		wrecks[i].active = inUse[i] != 0;
	}
}

/// Writes a piece's pose into its slot's POSE_BYTES (see destruction_piece.glsl)
static void writePose(uint8_t *out, const glm::vec3& position, const glm::quat& rotation, float scale, uint8_t brightness)
{
	auto u16 = [](float value) { return static_cast<uint16_t>(std::clamp(std::lround(value), 0L, 65535L)); };
	const uint16_t values[7] = {
		u16(position.x * 16.f + 32768.f), u16(position.y * 16.f + 32768.f), u16(position.z * 16.f + 32768.f),
		u16((rotation.x + 1.f) * 32767.5f), u16((rotation.y + 1.f) * 32767.5f), u16((rotation.z + 1.f) * 32767.5f), u16((rotation.w + 1.f) * 32767.5f)
	};
	for (size_t i = 0; i < 7; ++i)
	{
		out[2 * i] = static_cast<uint8_t>(values[i] & 0xFF);
		out[2 * i + 1] = static_cast<uint8_t>(values[i] >> 8);
	}
	out[14] = static_cast<uint8_t>(std::clamp(scale, 0.f, 1.f) * 255.f + 0.5f);
	out[15] = brightness;
}

/// Gives the pieces that show slots in the pose texture, and uploads their poses and the instances that draw them
static void finishWreckDrawing()
{
	WreckDrawing& d = wreckDrawing;
	d.instances.clear();
	d.slots.clear();
	std::vector<std::pair<Wreck *, size_t>> parts; // each wreck's fragments and what they break into, where some show
	for (Wreck& wreck : wrecks)
	{
		for (size_t part = 0; part < wreck.shown.size(); ++part)
		{
			if (wreck.shown[part].range.end > 0)
			{
				parts.emplace_back(&wreck, part);
			}
		}
	}
	if (parts.empty())
	{
		return;
	}
	// Those that can share a draw go next to each other
	std::sort(parts.begin(), parts.end(), [](const auto& a, const auto& b) {
		const PieceRange& ra = a.first->shown[a.second].range;
		const PieceRange& rb = b.first->shown[b.second].range;
		return std::make_tuple(a.first->batch, ra.first, ra.end, a.first) < std::make_tuple(b.first->batch, rb.first, rb.end, b.first);
	});
	std::vector<gfx_api::DestructionPieceInstance> instances;
	for (const auto& entry : parts)
	{
		const Wreck& wreck = *entry.first;
		PiecesShown& shown = entry.first->shown[entry.second];
		shown.drawn = d.slots.take(shown.range, shown.firstSlot);
		if (!shown.drawn)
		{
			continue;
		}
		gfx_api::DestructionPieceInstance instance;
		instance.originAndSlot = glm::vec4(wreck.origin, static_cast<float>(shown.firstSlot));
		instance.teamcolour = wreck.teamcolour;
		instances.push_back(instance);
		d.instances.push_back({wreck.batch, shown});
	}

	// The slots of pieces in a range that don't show stay zero, which draws them at no size
	const size_t rows = (d.slots.used() + POSES_PER_ROW - 1) / POSES_PER_ROW;
	iV_Image image;
	if (instances.empty() || !image.allocate(POSES_PER_ROW * POSE_BYTES / 4, rows, 4, true))
	{
		d.instances.clear();
		return;
	}
	for (const WreckPose& pose : d.poses)
	{
		const Wreck& wreck = wrecks[pose.wreck];
		const PiecesShown& shown = wreck.shown[pose.batchPiece < wreck.batch->fragmentPieces ? 0 : 1];
		if (shown.drawn)
		{
			const size_t slot = static_cast<size_t>(shown.firstSlot + static_cast<int>(pose.batchPiece));
			writePose(image.bmp_w() + slot * POSE_BYTES, pose.position, pose.orientation, pose.scale, pose.brightness);
		}
	}
	d.poseTextures[d.current]->upload_sub(0, 0, 0, image);
	d.instanceBuffers[d.current]->upload(instances.size() * sizeof(gfx_api::DestructionPieceInstance), instances.data());
}

void destructionDrawPieces(const glm::mat4& viewMatrix)
{
	const unsigned now = graphicsTime;
	drawCollapses(viewMatrix, now);
	const bool batched = wreckDrawing.ready && wreckDrawing.registered;
	if (batched)
	{
		wreckDrawing.current = (wreckDrawing.current + 1) % wreckDrawing.poseTextures.size();
		wreckDrawing.poses.clear();
		for (Wreck& wreck : wrecks)
		{
			wreck.shown = {};
		}
	}
	for (const Piece& piece : pieces)
	{
		if (!hasStarted(piece.startTime, now))
		{
			continue;
		}
		const float age = static_cast<float>(static_cast<int32_t>(now - piece.startTime)) / 1000.f;
		const ChipPose pose = chipMotion(piece.path, age);
		float settle = pose.settle;
		if (piece.softLanding)
		{
			settle = pose.landed ? std::min(1.f, (age - piece.path.t1) / PIECE_SOFT_SETTLE_TIME) : 0.f;
		}
		settle = settle * settle * (3.f - 2.f * settle);
		const glm::quat tumbling = glm::angleAxis(pose.angle, piece.axis) * piece.start;
		const glm::quat orientation = glm::slerp(tumbling, piece.rest, settle);

		glm::vec3 position = pose.position;
		if (piece.softLanding && pose.landed)
		{
			position.y -= (piece.path.restRadius - piece.path.radius) * (1.f - settle);
		}
		if (piece.sinkAtLanding && age > piece.path.t1)
		{
			position.y -= piece.sinkDepth * std::min(1.f, (age - piece.path.t1) / PIECE_SINK_TIME);
		}

		// A crumbling piece shrinks after each contact, lowered so it still meets the ground
		float scale = 1.f;
		for (int k = 0; piece.crumbles && k < piece.contactCount - 1; ++k)
		{
			const float shrink = std::clamp((age - piece.contacts[k]) / PIECE_SHED_TIME, 0.f, 1.f);
			scale -= PIECE_CONTACT_SHED * shrink * shrink * (3.f - 2.f * shrink);
		}
		if (piece.retiring)
		{
			const float gone = std::clamp(static_cast<float>(static_cast<int32_t>(now - piece.retireTime)) / (1000.f * PIECE_RETIRE_TIME), 0.f, 1.f);
			scale *= 1.f - gone * gone * (3.f - 2.f * gone);
		}
		position.y -= (1.f - scale) * (piece.path.radius + (piece.path.restRadius - piece.path.radius) * pose.settle);

		if (piece.wreck >= 0)
		{
			if (batched)
			{
				Wreck& wreck = wrecks[static_cast<size_t>(piece.wreck)];
				wreckDrawing.poses.push_back({static_cast<size_t>(piece.wreck), piece.batchPiece, position - wreck.origin, orientation, scale, piece.brightness.byte.r});
				const float reach = 0.87f * piece.size * scale + 1.f; // half its bounds' diagonal, at most
				PiecesShown& shown = wreck.shown[piece.batchPiece < wreck.batch->fragmentPieces ? 0 : 1];
				shown.range.add(piece.batchPiece);
				shown.lo = glm::min(shown.lo, position - glm::vec3(reach));
				shown.hi = glm::max(shown.hi, position + glm::vec3(reach));
			}
			continue;
		}
		if (!clipXYNear(static_cast<int>(position.x), static_cast<int>(-position.z), DRAW_MARGIN))
		{
			continue;
		}
		const glm::mat4 frame = glm::translate(position) * glm::mat4_cast(orientation) * glm::scale(glm::vec3(scale));
		for (size_t k = 0; k < piece.shapeCount; ++k)
		{
			pie_Draw3DShape(piece.shapes[k], 0, piece.colour, piece.brightness, pie_SHADOW, 0, frame * piece.local[k], viewMatrix);
		}
	}
	if (batched)
	{
		finishWreckDrawing();
	}
}

void destructionStyleChanged()
{
	if (destructionRemastered() && GetGameMode() == GS_NORMAL && !destructionModelsPrepared())
	{
		destructionReset();
		destructionModelsBeginPreparing();
	}
}

void destructionReset()
{
	pieces.clear();
	collapses.clear();
	wrecks.clear();
	wreckDrawing.instances.clear();
}

void destructionShutdown()
{
	destructionReset();
	if (wreckDrawing.registered)
	{
		pie_SetExtraOpaqueMeshDraw(ExtraMeshDraw::DestructionPieces, nullptr);
	}
	wreckDrawing = WreckDrawing();
}
