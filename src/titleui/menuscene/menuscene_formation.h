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
/** @file menuscene_formation.h
 * The formation view: a menu screen shows a few units (MenuSceneFormation, in its layout hints) standing together on
 * a wider pad, seen from higher up, about as the game's camera sees a battlefield. The Design Bay's unit becomes the
 * first of them, the camera cranes up and back to frame them all, and the Repair Bay, the Rearming Pad and the
 * occasions' props stand down. When the screen stops asking, the others dissolve, the camera comes back down and the showcase
 * goes on with that first unit.
 */

#pragma once

#include "menuscene.h"
#include "menuscene_anim.h"
#include "menuscene_catalog.h"
#include "menuscene_studio.h"
#include "menuscene_unitrig.h"

#include <memory>
#include <random>
#include <string>
#include <vector>

namespace menuscene
{

struct CameraShot;

/// One place in the formation (slot 0 is the Design Bay's own unit: the scene's rig)
struct FormationSlot
{
	std::unique_ptr<UnitRig> rig; ///< (slot 0: none - the scene's rig)
	DesignSpec spec;              ///< what it is asked to show
	bool tried = false;           ///< (the spec was resolved, or found unresolvable)
	bool valid = false;           ///< the spec resolved (else the slot is left out)
	ResolvedDesign wanted;        ///< (resolved, shown once its models are loaded)
	bool waiting = false;         ///< its models are loading
	DesignSpec shown;             ///< what the rig shows (or is changing to)
	bool hasShown = false;
	int team = 0;
	glm::vec3 position = glm::vec3(0.f);  ///< where it stands (following its place smoothly)
	glm::vec3 velocity = glm::vec3(0.f);
	bool placed = false;
};

struct FormationState
{
	bool requested = false;       ///< asked for by this frame's hints
	MenuSceneFormation wanted;    ///< the last description asked for
	bool active = false;          ///< the scene is in the formation view (or moving into or out of it)
	bool leaving = false;         ///< moving back to the Design Bay
	Anim<float> amount { 0.f };   ///< 0: the Design Bay's shot .. 1: the formation's
	double cutAt = -1.0;          ///< minimal motion: when the faded-out view cuts to the other shot (< 0: none)
	double othersFrom = 0.0;      ///< the other units appear from then (the first moves out of their way first)
	float cutTo = 0.f;
	Anim<float> fade { 0.f };     ///< minimal motion: the image fades out and in around the cut
	std::vector<FormationSlot> slots;
	struct Departing
	{
		std::unique_ptr<UnitRig> rig;
		int team = 0;
	};
	std::vector<Departing> departing; ///< removed units, dissolving
	std::mt19937 rng;             ///< (its own, apart from the showcase's)
	bool rngSeeded = false;
	float unitRadius = 50.f;      ///< the largest unit's framed size (smoothed)
	float unitRadiusVelocity = 0.f;
	float fitRadius = 50.f;       ///< how far the units reach from the center (smoothed)
	float fitRadiusVelocity = 0.f;
	float centerY = 25.f;         ///< the units' framed center height (smoothed)
	/// What the camera frames: each unit's place and size (x, z: where it stands, reach: from its axis, height)
	struct Footprint
	{
		glm::vec3 position = glm::vec3(0.f);
		float reach = 30.f;
		float height = 40.f;
	};
	std::vector<Footprint> footprints;
	/// The room for MenuSceneFormation::frameAtLeast units, where it's more than there are (a typical unit's footprint
	/// at each place they'd stand)
	std::vector<Footprint> frameFootprints;
	float shotDistance = 0.f;     ///< the camera's distance (following the formation's size, held while there are no units)
	float shotDistanceVelocity = 0.f;
	double shotTime = 0.0;
	float centerYVelocity = 0.f;
	int highlight = -1;           ///< the slot picked out (-1: none)
	Anim<float> highlightAmount { 0.f };
	glm::vec3 highlightCenter = glm::vec3(0.f);
	float highlightRadius = 40.f;
	float highlightCenterY = 20.f;
	std::vector<std::string> loggedInvalid; ///< (unresolvable designs: logged once)
};

/// Follows the hints' formation: starts the formation view, keeps its units to the description (adding, changing
/// and removing them as it changes), and ends it. Before the stage advances and the scene's rig updates
void formationUpdate(double now, float dt);
/// Updates the formation's other units and appends their draws (after the scene's unit's)
void formationBuildDraws(double now, float dt, std::vector<PartDraw>& out, std::vector<Particle>* sparks);
/// The scene is in the formation view, or moving into or out of it
bool formationActive();
/// 0: the Design Bay .. 1: the formation view (eased)
float formationAmount();
/// How visible the Design Bay's set is (the Repair Bay, the Rearming Pad, the occasions' props): 1 - the amount
float formationSetVisibility();
/// The formation's shot (meaningful while active)
CameraShot formationShot(float uiWidth, float uiHeight, const glm::vec4& framing, float fovY);
/// The frame's sizes, contact shadows, lighting and focus for the formation (blended by the amount)
void formationApplyFrame(StudioFrame& f);
/// Drops the formation (the scene is put away)
void formationRelease();

/// The highlighted unit's design, for the caption (false: none)
bool formationHighlightDesign(ResolvedDesign& out);

// The scene's side of it (menuscene.cpp): its own unit, the formation's first
/// The formation view begins (or comes back while it was ending): the showcase stops, the unit settles
void formationHeroEnters(double now);
/// The scene's unit shows the formation's first design (it is the scene's design now)
void formationHeroShows(const ResolvedDesign& design, double now);
/// The scene's unit dissolved (the formation has no first unit)
void formationHeroCleared();
/// The formation view ends: the unit goes back to the middle and its turntable turns again
void formationHeroLeaves(double now);
/// The camera is back: the showcase goes on with the unit
void formationHeroBack(double now);

/// Debug (--menu-scene-formation): a formation from a file, shown on the title screen without its menu screen.
/// Its steps change the formation at scene times, and its window ("show": [from, to]) starts and ends it.
void formationSetDebugFile(const std::string& path);
/// The debug formation for this frame's stub hints (false: none now)
bool formationDebugHints(double sceneTime, MenuSceneLayoutHints& hints, float uiWidth, float uiHeight);

} // namespace menuscene
