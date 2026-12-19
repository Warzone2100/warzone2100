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
/** @file menuscene_internal.h
 * Design Bay internals shared by the choreography (menuscene.cpp), the renderer (menuscene_render.cpp)
 * and the overlay (menuscene_overlay.cpp).
 */

#pragma once

#include "lib/framework/frame.h"
#include "lib/framework/vector.h" // (before glm: enables the swizzles)
#include "menuscene.h"
#include "menuscene_assets.h"
#include "menuscene_catalog.h"
#include "menuscene_studio.h"
#include "menuscene_anim.h"
#include "menuscene_unitrig.h"
#include "menuscene_labels.h"
#include "menuscene_occasions.h"
#include "menuscene_formation.h"

#include "lib/ivis_opengl/textdraw.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace menuscene
{

/// What the camera frames: where it looks, from how far and how high. It always looks along -z, from in front of the
/// scene (+z). Shots are blended as these numbers, so a move from one to another is one crane (an arc around what
/// it looks at) rather than a cut through the scene.
struct CameraShot
{
	glm::vec3 target = glm::vec3(0.f);
	float distance = 400.f;
	float elevation = 0.2f; ///< radians above the horizon
	float fovY = 0.55f;     ///< radians (vertical)
};

/// From shot `a` (t = 0) to shot `b` (t = 1)
CameraShot blendShots(const CameraShot& a, const CameraShot& b, float t);

/// The Rearming Pad vignette: a VTOL rearming pad behind the tank, where VTOLs fly in, land, rearm and fly off
struct RearmPad
{
	enum class Phase : uint8_t { Off, Loading, Approach, Descend, Landed, Rearming, Ascend, Depart, Waiting, Flyby };
	Phase phase = Phase::Off;
	double phaseStart = 0.0;
	std::mt19937 rng;                    ///< its own (it doesn't draw from the tank's)
	bool seeded = false;

	glm::vec3 position = glm::vec3(0.f); ///< the pad's center (world, on the floor)
	bool positionValid = false;

	ResolvedDesign visitor;
	UnitParts visitorParts;
	Assembly visitorAssembly;
	bool hasVisitor = false;
	std::vector<DesignSpec> recent;      ///< VTOLs the tank showed (visitors come from these)

	// (all relative to the pad, so the visitor stays with it when the layout moves the pad)
	glm::vec3 visitorPos = glm::vec3(0.f); ///< where the visitor is (its model origin)
	float heading = 0.f;                   ///< degrees
	glm::vec3 pathFrom = glm::vec3(0.f);
	glm::vec3 pathTo = glm::vec3(0.f);
	double waitSeconds = 0.0;              ///< until the next visitor
	float headingFrom = 0.f;
	Anim<float> materialize { 0.f };
	Anim<float> engines { 0.f };
	Anim<float> rearm { 0.f };             ///< 0..1: its weapons flicker out as holograms and back
	float prevEngines = 0.f;
	float seed = 0.f;
};

/// Occasions and surprises in the scene (menuscene_touches.cpp)
struct Touches
{
	OccasionBook book;
	bool started = false;
	bool enabled = false;                 ///< the option (or a forced occasion)
	std::vector<const Occasion*> active;  ///< what is on (the day's occasion first)
	double nextResolve = 0.0;
	std::mt19937 rng;                     ///< its own (it never draws from the tank's)

	LookMod look;                         ///< what the frame gets (eases towards the occasions' combined look)
	std::vector<float> emitCarry;         ///< fractional particles owed, per emitter
	double nextFirework = 0.0;
	double flickerStart = -1.0;
	double nextFlicker = 0.0;

	// Rare surprises
	bool forcedSurprise = false;          ///< --menu-occasion named a surprise
	std::string forcedId;
	double glitchStart = -1.0;
	bool golden = false;                  ///< the design on show is golden
	Anim<float> goldenAmount { 0.f };

	std::vector<Attachment> attachments;  ///< (set on the rig once their models load)
	bool attachmentsSet = false;
	float patientGhost = 0.f;             ///< the Repair Bay's patient's hologram look
	double sceneStart = 0.0;
	int fullDesigns = 0;                  ///< whole designs shown since the start
	bool bodyOverride = false;            ///< the design on show wears the occasion's body
};

enum class Stage : uint8_t
{
	Loading,      ///< waiting for the first design's models
	Assemble,     ///< parts fly in and lock on
	Showcase,     ///< turntable
	Explode,      ///< parts separate into the exploded view
	ExplodedHold, ///< labeled, waiting for the next part to be ready
	Swap,         ///< one part leaves, its replacement arrives
	Collapse,     ///< parts re-seat
	FullSwapOut,  ///< every part leaves (a whole new design comes next)
	Settled,      ///< behind a centered menu screen: assembled, ambient motion only
	Formation,    ///< a menu screen shows a formation: the unit is its first (menuscene_formation.h)
};

/// The Repair Bay vignette: a repair facility behind the tank, working on a damaged unit
struct RepairBay
{
	enum class Phase : uint8_t { Off, Loading, Arriving, Repairing, Repaired, Leaving, Waiting };
	Phase phase = Phase::Off;
	double phaseStart = 0.0;
	bool modelsRequested = false;

	glm::vec3 position = glm::vec3(0.f); ///< the pad's center (world, on the floor)
	bool positionValid = false;
	float facing = 0.f;                  ///< degrees: the patient's yaw

	ResolvedDesign patient;
	UnitParts patientParts;
	Assembly patientAssembly;
	bool hasPatient = false;
	std::vector<DesignSpec> recent;      ///< designs the tank showed (patients come from these)
	float damage = 1.f;
	Anim<float> materialize { 0.f };
	Anim<float> holo { 0.f };
	float seed = 0.f;
	float ghost = 0.f;  ///< the patient's hologram look (a ghost, on Halloween)
	bool special = false; ///< the patient is an occasion's model (a gift, the duck): no scorch marks

	// The arc: bursts of flickering light separated by gaps with a dim afterglow
	bool inBurst = false;
	double burstEnd = 0.0;
	double nextBurst = 0.0;
	double nextPop = 0.0;
	float arc = 0.f;        ///< current arc intensity (0..~1.3)
	float shown = 0.f;      ///< what is lit (low-passed behind centered screens)
	float afterglow = 0.f;
	double nextSparks = 0.0;
	double nextSmoke = 0.0;

	float armYaw = 0.f;                    ///< degrees: where the repair arm points (eased towards its target)
	bool armYawValid = false;
	glm::vec3 weldPoint = glm::vec3(0.f);  ///< world: where the arc works on the patient (under the arm's end)
	glm::vec3 emitter = glm::vec3(0.f);    ///< world: the end of the repair arm (where the game draws its flash)
	// The light the shaders use
	glm::vec3 lightPos = glm::vec3(0.f);
	glm::vec3 lightColour = glm::vec3(0.f);
	float lightRadius = 0.f;
};

/// The whole Design Bay state
struct Scene
{
	Catalog catalog;
	bool catalogTried = false;
	AssetCache assets;
	std::mt19937 rng;

	// The design on show, and the next one
	ResolvedDesign design;
	bool hasDesign = false;
	ResolvedDesign next;
	bool hasNext = false;
	bool nextIsFull = false;
	SwapKind nextSwap = SwapKind::Weapon;
	bool previewing = false; ///< the next swap shows as a hologram over the exploded unit
	double hexPulseStart = -1.0; ///< when the floor's hex grid last pulsed (a design completed, < 0: never)
	SwapKind lastSwap = SwapKind::Body;
	int swapsDone = 0;
	int teamColour = 0;

	/// The tank on show
	UnitRig rig;

	Anim<float> labels { 0.f };
	Anim<float> caption { 0.f };
	Anim<float> captionHighlight { 0.f };
	SwapKind highlightKind = SwapKind::Weapon;
	Anim<float> dim { 0.f };
	Anim<float> dolly { 1.f };         ///< camera distance multiplier (the arrival dolly-in)
	Anim<float> fog { 0.f };           ///< extra fog (the arrival)
	Anim<float> ambient { 1.f };       ///< dust density / light breathing amount
	Anim<float> sweep { 1.f };         ///< a light sweep's progress (0..1: across the unit, 1 = done)
	double dragResumeAt = 0.0;
	bool dragging = false;
	int dragLastX = 0;
	int dragTravel = 0;

	Stage stage = Stage::Loading;
	double stageStart = 0.0;
	double stageDuration = 0.0;
	Stage resumeStage = Stage::Showcase;

	double time = 0.0;
	uint32_t lastRealTime = 0;
	bool firstArrival = true;

	MenuSceneLayoutHints hints;
	bool layoutHintsThisFrame = false;
	MenuSceneLayoutHints::Focus focus = MenuSceneLayoutHints::Focus::Showcase;
	double showcaseFocusSince = 0.0;

	std::vector<Particle> particles;
	double nextDust = 0.0;
	RepairBay bay;
	RearmPad pad;
	FormationState formation;
	Touches touches;
	uint32_t seed = 0;                 ///< what the random source was seeded with

	CameraFrame camera;
	CameraFrame restCamera; ///< the camera without the explode / arrival dolly
	glm::vec4 framing = glm::vec4(0.f); ///< smoothed scene rect (x, y, w, h) in UI coordinates
	bool framingValid = false;
	glm::vec2 framingView = glm::vec2(0.f); ///< the view size the framing is for
	bool framingFromStaleHints = false;     ///< the framing was set from hints laid out for an earlier view size
	glm::vec2 hintsView = glm::vec2(0.f);   ///< the view size the hints were laid out for

	// Frame-pacing for a settled background
	double lastSceneDraw = -1.0;
	std::vector<uintptr_t> heldSurfaces; ///< the surfaces (and sizes) the last drawn frame lives in
	bool redrawThisFrame = true;
	bool paused = false; ///< settled behind a screen, with the settled accumulation: the scene's time stands still
	/// The settled accumulation: while settled and still, frames (each drawn a fraction of a pixel aside) blend into
	/// a running mean, then the image is held
	struct Accumulation
	{
		uint64_t hash = 0;     ///< what was drawn last frame (the draws, sprites and camera, unjittered)
		int count = 0;         ///< frames in the mean so far
		int index = -1;        ///< this frame's place in the mean (-1: not accumulating - a copy)
		bool held = false;     ///< the mean is complete: the image is held (not even copied over)
		uint32_t serial = 0;   ///< counts the frames given a place (one may be drawn more than once)
		uint32_t recorded = ~0u; ///< the serial last blended in
		double time = 0.0;     ///< the shaders' time, held while accumulating
	} accum;

	// Caption text
	WzText captionKicker;
	WzText captionKickerGlitch; ///< (scrambled, in a Nexus glitch)
	std::vector<std::unique_ptr<WzText>> captionWords;
	std::vector<std::unique_ptr<WzText>> captionWordsSmall; ///< fallback when the caption doesn't fit
	WzText captionSeparator;
	WzText captionSeparatorSmall;
	std::vector<std::string> captionStrings;
	std::vector<SwapKind> captionKinds;
	std::vector<std::unique_ptr<WzText>> labelTexts;
	std::vector<std::string> labelStrings;
	std::vector<LabelPlacement> labelLayout; ///< the labels' last layout (held while they fade out)

	bool active = false;
	/// Readied behind the start-up loading screen (menuScene_Prepare): its surfaces allocated as if active, so its
	/// graph can be built and its pipelines built ahead. Drawn from its first update.
	bool prepared = false;
	/// An option changed (the quality): build the pipelines its graph wants at the next update, once its surfaces are
	/// synced there (not in the option's callback: that comes after the update, and the frame would draw with surfaces
	/// reallocated under the frame it built)
	bool prewarmPending = false;
	bool offscreen = false;
	bool pipelinesBroken = false; ///< set by the renderer: a pipeline it used failed to build (shader errors)
	bool minimalMotion = false;
	/// Minimal motion: the size the camera frames, whatever unit is on show (one framing for them all: it only grows,
	/// for a unit larger than any before)
	float steadyRadius = 0.f;
	float steadyTarget = 0.f; ///< (what steadyRadius grows to)

	/// What the studio draws this frame (filled by the update: the draw list and sprites as it goes, the rest at its end)
	StudioFrame frame;
	ShadowAtlasState atlasState; ///< what the shadow atlas holds from earlier frames
};

Scene& scene();

/// The size the scene is set at: the camera's framing, the floor's grid and light, the occasions' touches.
/// In minimal motion it's the steady one, so nothing rescales when a part changes
float sceneFramedRadius();

/// Particle groups (Particle::group)
constexpr uint8_t kParticleGroupRepairBay = 1;
constexpr uint8_t kParticleGroupRearmPad = 2;

/// Where a vignette stands: on the floor, `depth` behind the tank, at `screenX` across the scene rect (solved with
/// the rest camera, so explodes and dolly-ins don't move it). False until there is a camera.
bool vignetteFloorPosition(float screenX, float depth, glm::vec3& out);

/// The effective quality level's settings
const QualitySettings& qualitySettings();

// menuscene_overlay.cpp
void overlayRender();
/// The GPU timing overlay (menuscene_timings.cpp: --menu-scene-timings)
/// (debug) the timings with the frame span and interval only (--menu-scene-timings-frame)
extern bool timingsFrameOnly;
void timingsRender();
void timingsRelease();

// menuscene_repairbay.cpp
/// Advances the Repair Bay and appends its draws, sprites, particles and light (after the camera and the tank's draws)
void repairBayUpdate(double now, float dt);
void repairBayRelease();
/// The tank showed a design (a future patient)
void repairBayRemember(const DesignSpec& spec);
/// The patient leaves now, and the next comes soon (the Occasion option chose one with a patient of its own)
void repairBayHurry(double now);

// menuscene_rearmpad.cpp
/// Advances the Rearming Pad and appends its draws, exhaust sprites and particles
void rearmPadUpdate(double now, float dt);
void rearmPadRelease();
/// The tank showed a design (a future visitor, if it is a VTOL)
void rearmPadRemember(const DesignSpec& spec);

// menuscene_touches.cpp
/// Resolves the occasions (once the catalog loaded: a featured design must come first)
void touchesStart(double now);
void touchesRelease();
/// Advances the occasions: what is on, particles, fireworks, flickers, surprises, props and attachments
/// (after the camera, the tank's draws and the vignettes')
void touchesUpdate(double now, float dt);
/// The rig's settings for the occasions (spark colors, the lock-on flash, a golden finish)
void touchesRigSettings(UnitRig::Settings& settings);
/// The look (rig and grade), the sky, and the surprises' effects on this frame's draws
void touchesApplyFrame(StudioFrame& frame, size_t heroDrawsEnd);
/// A whole new design is on show (a golden one, now and then, and the occasion's team color)
void touchesOnFullDesign(double now);
/// A showcase began (a Nexus glitch, now and then)
void touchesOnShowcase(double now);
/// Every propulsion bobs (leap day)
bool touchesHop();
/// The next Rearming Pad visitor flies across the background instead of landing (a rare surprise)
bool touchesFlyby();
/// The tank's parts (an occasion may replace its body, ex. the duck), and its caption names
void touchesAdjustDesign(ResolvedDesign& design, UnitParts& parts, bool fullDesign, SwapKind swap);
/// The dust's color (colored powder on some occasions)
glm::vec3 touchesDustColour(const glm::vec3& usual);
/// The caption's glitch, 0..1 (scrambled while > 0)
float touchesCaptionGlitch(double now);
/// The Repair Bay's next patient: replaced by a model (an occasion's, or a surprise), or as chosen
void touchesChoosePatient(ResolvedDesign& patient);

// menuscene.cpp
float randomFloat(float lo, float hi);
/// A reproducible capture run (--menu-scene-capture)
bool captureMode();
/// A quality was given on the command line (--menu-scene-quality): as given, not adapted
bool qualityOverridden();

} // namespace menuscene
