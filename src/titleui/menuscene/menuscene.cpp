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
/** @file menuscene.cpp
 * The Design Bay: state, choreography and the layout contract (see menuscene.h).
 *
 * The cycle: Assemble -> Showcase -> Explode -> (exploded hold) -> Swap one component -> Collapse -> Showcase ...
 * and every few swaps, every part leaves and a whole new design assembles.
 * Behind a centered menu screen the cycle pauses: the tank settles (continuously, from wherever it is) to an
 * assembled pose at a "hero" angle, and only ambient motion remains, until the main menu has been back for a moment.
 */

#include "menuscene_internal.h"
#include "menuscene_graph.h"
#include "menuscene_adapt.h"

#include "lib/framework/frame.h"
#include "lib/framework/input.h"
#include "lib/framework/wzapp.h"
#include "lib/gamelib/gtime.h"
#include "lib/ivis_opengl/imd.h"
#include "lib/ivis_opengl/pieblitfunc.h"
#include "lib/ivis_opengl/piestate.h"
#include "lib/ivis_opengl/ivisdef.h"
#include "lib/ivis_opengl/pieclip.h"
#include "lib/ivis_opengl/piemode.h"
#include "lib/ivis_opengl/render_graph/cached_render_graph.h"
#include "lib/ivis_opengl/piepalette.h"
#include "lib/ivis_opengl/screen.h"
#include "lib/ivis_opengl/smaa_luts.h"
#include "lib/widget/widget.h"

#include "../mainmenu.h"
#include "../titleui.h"
#include "../menu/menulayout.h"
#include "../../challenge.h"
#include "../../display.h"
#include "../../display3d_render_internal.h"
#include "../../frontend.h"
#include "../../loadsave.h"
#include "../../main.h"
#include "../../render_topology_game.h"
#include "../../scene_effect_surfaces.h"
#include "../../warzoneconfig.h"
#include "../../wrappers.h"

#ifndef GLM_ENABLE_EXPERIMENTAL
	#define GLM_ENABLE_EXPERIMENTAL
#endif
#include <glm/gtx/transform.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <optional>


namespace menuscene
{

// Seconds the main menu must stay up before the cycle resumes
static constexpr double RESUME_HYSTERESIS = 1.0;
// The short showcase before the next swap, after resuming
static constexpr double RESUME_HOLD = 1.5;
// How long a settle takes
static constexpr double SETTLE_SECONDS = 0.7;
// Longest wait in the exploded view for the next part's models
static constexpr double MAX_EXPLODED_WAIT = 4.0;
// Settled background redraw rates (frames per second)
static constexpr double SETTLED_REDRAW_HZ = 15.0;
static constexpr double SETTLED_STILL_REDRAW_HZ = 1.0;
// The settled accumulation: frames in the running mean before the image is held
static constexpr int ACCUM_FRAMES = 16;

static std::optional<MENU_BACKGROUND_MODE> commandLineOverride;
static std::optional<MENU_SCENE_QUALITY> qualityOverride;
static bool timingsOverride = false;
static bool unsupported = false;

/// Debug: a reproducible run (menuScene_SetCapture)
struct Capture
{
	bool enabled = false;
	double stopAt = 0.0;
	uint32_t seed = 1;
	double step = 1.0 / 30.0;
	double clock = 0.0;      ///< the simulated time (the scene's own stops while it is paused)
	double behindFrom = 0.0; ///< acts as if a centered screen were open from here...
	double behindTo = 0.0;   ///< ... to here (scene time)
	bool frozen = false;
};
static Capture capture;

Scene& scene()
{
	static Scene s;
	return s;
}

// ---------------------------------------------------------------------------------------------------------------
// Mode and lifecycle

static MENU_BACKGROUND_MODE effectiveMode()
{
	if (commandLineOverride.has_value())
	{
		return commandLineOverride.value();
	}
	return war_getMenuBackgroundMode();
}

static MENU_SCENE_QUALITY effectiveQuality()
{
	MENU_SCENE_QUALITY quality = qualityOverride.has_value() ? qualityOverride.value() : war_getMenuSceneQuality();
	if (quality == MENU_SCENE_QUALITY::AUTO)
	{
#if defined(__EMSCRIPTEN__)
		quality = MENU_SCENE_QUALITY::MEDIUM;
#else
		quality = MENU_SCENE_QUALITY::HIGH;
#endif
		// (and the levels it has gone down, the GPU not keeping up: menuscene_adapt.cpp)
		for (int drop = adaptQualityDrops(); drop > 0; --drop)
		{
			quality = (quality == MENU_SCENE_QUALITY::HIGH) ? MENU_SCENE_QUALITY::MEDIUM : MENU_SCENE_QUALITY::LOW;
		}
	}
	return quality;
}

const QualitySettings& qualitySettings()
{
	static QualitySettings low;
	static QualitySettings medium = [] {
		QualitySettings q;
		q.atlasSize = 1024;
		q.domeCount = 32;
		q.volumeSteps = 16;
		q.reflection = true;
		q.glossyFloor = true;
		q.lensEffects = true;
		q.antiAliasing = true;
		q.contactShading = true;
		q.settledAccumulation = true;
		q.boundedSky = true;
		return q;
	}();
	static QualitySettings high = [] {
		QualitySettings q;
		q.atlasSize = 2048;
		q.domeCount = 32;
		q.volumeSteps = 28;
		q.reflection = true;
		q.glossyFloor = true;
		q.dof = true;
		q.dofTaps = 48;
		q.lensEffects = true;
		q.antiAliasing = true;
		q.contactShading = true;
		q.settledAccumulation = true;
		q.boundedSky = true;
		return q;
	}();
	// The design screen's cap in live games, testable here: Medium, with half the sky directions (on larger tiles)
	// and the painted shaft instead of the volumetric light
	static QualitySettings live = [] {
		QualitySettings q = medium;
		q.domeCount = 16;
		q.volumeSteps = 0;
		return q;
	}();
	switch (effectiveQuality())
	{
	case MENU_SCENE_QUALITY::LOW: return low;
	case MENU_SCENE_QUALITY::LIVE: return live;
	case MENU_SCENE_QUALITY::MEDIUM: return medium;
	default: return high;
	}
}

static bool sceneWanted()
{
	if (unsupported || headlessGameMode())
	{
		return false;
	}
	return effectiveMode() != MENU_BACKGROUND_MODE::CLASSIC;
}

static void syncBlurSurfaces()
{
	// The blur chain, shadow atlas and depth of field are pipeline surfaces.
	// (Re)commit the scene-effect request when what the scene wants changes.
	if (!gfx_api::context::isInitialized())
	{
		return;
	}
	const auto& stored = gfx_api::context::get().storedSceneEffectSurfaces();
	if (stored.menuBlur != menuScene_WantsBlurSurfaces()
		|| stored.menuShadowAtlasSize != menuScene_ShadowAtlasSize()
		|| stored.menuDof != menuScene_WantsDof()
		|| stored.menuHaze != menuScene_WantsHaze()
		|| stored.menuFloorShadow != menuScene_WantsFloorShadow()
		|| stored.menuLensFx != menuScene_WantsLensFx()
		|| stored.menuDetail != menuScene_WantsDetail()
		|| stored.menuAccum != menuScene_WantsAccumulation()
		|| stored.menuReflection != menuScene_WantsGlossyFloor()
		|| stored.menuSmaa != menuScene_WantsAntiAliasing())
	{
		applySceneEffectSurfaces();
	}
}

bool captureMode()
{
	return capture.enabled;
}

bool qualityOverridden()
{
	return qualityOverride.has_value();
}

static void releaseScene()
{
	Scene& s = scene();
	repairBayRelease();
	rearmPadRelease();
	touchesRelease();
	timingsRelease();
	formationRelease();
	s.rig.clear();
	s.particles.clear();
	s.frame = StudioFrame();
	s.atlasState = ShadowAtlasState();
	s.assets.clear();
	s.hasDesign = false;
	s.hasNext = false;
	s.previewing = false;
	s.hexPulseStart = -1.0;
	s.stage = Stage::Loading;
	s.active = false;
	s.prepared = false;
	s.offscreen = false;
	s.framingValid = false;
	s.captionWords.clear();
	s.captionWordsSmall.clear();
	s.captionStrings.clear();
	s.captionKicker = WzText();
	s.captionKickerGlitch = WzText();
	s.captionSeparator = WzText();
	s.captionSeparatorSmall = WzText();
	s.labelTexts.clear();
	s.labelStrings.clear();
	s.labels.set(0.f);
	s.lastSceneDraw = -1.0;
	s.heldSurfaces.clear();
	s.accum = Scene::Accumulation();
	s.paused = false;
	adaptRelease();
}

/// What the camera frames, in UI units: the screen
static float viewWidth()
{
	return static_cast<float>(std::max(1, pie_GetVideoBufferWidth()));
}

static float viewHeight()
{
	return static_cast<float>(std::max(1, pie_GetVideoBufferHeight()));
}

// ---------------------------------------------------------------------------------------------------------------
// Layout hints

static WzRect legacyBoxRect()
{
	const int w = pie_GetVideoBufferWidth();
	const int h = pie_GetVideoBufferHeight();
	return WzRect((w - HIDDEN_FRONTEND_WIDTH) / 2, (h - HIDDEN_FRONTEND_HEIGHT) / 2, HIDDEN_FRONTEND_WIDTH, HIDDEN_FRONTEND_HEIGHT);
}

static bool isShowcaseTitleUI()
{
	if (std::dynamic_pointer_cast<WzMainMenuTitleUI>(wzTitleUICurrent))
	{
		return true;
	}
	auto oldTitle = std::dynamic_pointer_cast<WzOldTitleUI>(wzTitleUICurrent);
	if (!oldTitle)
	{
		return false;
	}
	switch (oldTitle->getMode())
	{
	case TITLE:
	case SINGLE:
	case TUTORIAL:
	case MULTI:
		return !bLoadSaveUp && !challengesUp;
	default:
		return false;
	}
}

/// Hints for a frame no menu layout gives them for (the start-up, a screen still in the old style)
static MenuSceneLayoutHints stubLayoutHints()
{
	MenuSceneLayoutHints hints;
	hints.valid = true;
	const int w = pie_GetVideoBufferWidth();
	const int h = pie_GetVideoBufferHeight();
	if (!wzTitleUICurrent || std::dynamic_pointer_cast<WzMainMenuTitleUI>(wzTitleUICurrent))
	{
		// The start-up (and the main menu's first frame, before it says where it is): where the main menu's column
		// will be, so the bay doesn't move when the menu shows
		const WzRect panel = mainMenuPanelRect(MenuLayout::current());
		const int sceneLeft = std::min(panel.right() + panel.x(), w);
		hints.sceneRect = (w - sceneLeft >= w / 3) ? WzRect(sceneLeft, 0, w - sceneLeft, h) : WzRect(0, 0, w, h);
		hints.occluders.push_back(panel);
		hints.focus = MenuSceneLayoutHints::Focus::Showcase;
		return hints;
	}
	const WzRect box = legacyBoxRect();

	// The centered menu: the scene takes the free area to the right of it if there is enough room
	const int boxRight = box.x() + box.width();
	const int freeRight = w - boxRight;
	if (freeRight >= w * 0.22f)
	{
		hints.sceneRect = WzRect(boxRight - 40, 0, freeRight + 40, h);
	}
	else
	{
		hints.sceneRect = WzRect(0, 0, w, h);
	}
	hints.occluders.push_back(WzRect(box.x() + FRONTEND_TOPFORMX, box.y() + FRONTEND_TOPFORMY, FRONTEND_TOPFORMW, FRONTEND_TOPFORMH));
	hints.occluders.push_back(WzRect(box.x() + FRONTEND_BOTFORMX, box.y() + FRONTEND_BOTFORMY, FRONTEND_BOTFORMW, FRONTEND_BOTFORMH));

	// (with no title UI yet, at start-up, nothing is in front of the scene, so the first unit's arrival isn't settled)
	hints.focus = (!wzTitleUICurrent || isShowcaseTitleUI()) ? MenuSceneLayoutHints::Focus::Showcase : MenuSceneLayoutHints::Focus::Background;
	return hints;
}

static bool mapPreviewOwnsBackdrop()
{
	return screen_IsMapPreview();
}

// ---------------------------------------------------------------------------------------------------------------
// Designs

bool vignetteFloorPosition(float screenX, float depth, glm::vec3& out)
{
	const Scene& s = scene();
	const CameraFrame& cam = s.restCamera;
	if (!cam.valid)
	{
		return false;
	}
	const float z = -depth;
	glm::vec2 a, b;
	if (!cam.project(glm::vec3(0.f, 0.f, z), a) || !cam.project(glm::vec3(100.f, 0.f, z), b) || std::abs(b.x - a.x) < 1e-3f)
	{
		return false;
	}
	const float targetX = s.framing.x + s.framing.z * screenX;
	float x = (targetX - a.x) / (b.x - a.x) * 100.f;
	const float limit = std::max(depth * 2.5f, 200.f);
	x = std::clamp(x, -limit, limit);
	out = glm::vec3(x, 0.f, z);
	return true;
}

float randomFloat(float lo, float hi)
{
	std::uniform_real_distribution<float> dist(lo, hi);
	return dist(scene().rng);
}

static void refreshCaption();

static void applyFullDesign(double now)
{
	Scene& s = scene();
	s.design = s.next;
	s.hasNext = false;
	s.hasDesign = true;
	s.swapsDone = 0;
	if (s.design.spec.team >= 0)
	{
		s.teamColour = s.design.spec.team % 16;
	}
	else
	{
		s.teamColour = (s.teamColour + 3) % 16;
	}
	touchesOnFullDesign(now);
	// (each new design arrives the other way: as holograms flying in, or fabricated in place)
	// (the first is built in place)
	s.rig.setArrivalStyle((s.firstArrival || s.rig.arrivalStyle() == ArrivalStyle::Hologram) ? ArrivalStyle::Fabricate : ArrivalStyle::Hologram);
	UnitParts parts = unitParts(s.design, s.assets);
	touchesAdjustDesign(s.design, parts, true, SwapKind::Body);
	s.rig.assemble(parts, now);
	s.captionHighlight.set(0.f);
	refreshCaption();
	repairBayRemember(s.design.spec);
	rearmPadRemember(s.design.spec);
}

static void applySwap(double now)
{
	Scene& s = scene();
	if (s.previewing)
	{
		s.rig.setHologram(UnitParts(), now, 0.25);
		s.previewing = false;
	}
	s.design = s.next;
	s.hasNext = false;
	++s.swapsDone;
	s.lastSwap = s.nextSwap;
	if (s.nextSwap == SwapKind::Conversion)
	{
		s.swapsDone = 0; // (a new design: it gets its own swaps)
	}
	// When the body changes, its propulsion model (per body) morphs in place under it, as does a conversion's
	UnitParts parts = unitParts(s.design, s.assets);
	touchesAdjustDesign(s.design, parts, false, s.nextSwap);
	s.rig.swapTo(parts, now, s.nextSwap == SwapKind::Body || s.nextSwap == SwapKind::Conversion);

	s.highlightKind = s.nextSwap;
	s.captionHighlight.set(1.f);
	s.captionHighlight.tweenTo(0.f, now + 4.0, 1.5, Ease::InOut);
	s.captionHighlight.start = now + 4.0;
	refreshCaption();
	repairBayRemember(s.design.spec);
	rearmPadRemember(s.design.spec);
}

// ---------------------------------------------------------------------------------------------------------------
// Captions

/// The caption shows this design (the unit on show's, or a formation's highlighted unit's)
static void refreshCaptionFor(const ResolvedDesign& design)
{
	Scene& s = scene();
	std::vector<std::string> words;
	std::vector<SwapKind> kinds;
	words.push_back(design.bodyName);
	kinds.push_back(SwapKind::Body);
	words.push_back(design.propulsionName);
	kinds.push_back(SwapKind::Propulsion);
	std::string weapons;
	for (size_t i = 0; i < design.turrets.size(); ++i)
	{
		if (i > 0)
		{
			weapons += " + ";
		}
		weapons += design.turrets[i].name;
	}
	words.push_back(weapons);
	kinds.push_back(SwapKind::Weapon);

	if (words != s.captionStrings)
	{
		s.captionStrings = words;
		s.captionKinds = kinds;
		s.captionWords.clear();
		s.captionWordsSmall.clear();
		for (const auto& word : words)
		{
			s.captionWords.push_back(std::make_unique<WzText>(WzString::fromUtf8(word), font_large));
			s.captionWordsSmall.push_back(std::make_unique<WzText>(WzString::fromUtf8(word), font_medium));
		}
	}
	s.captionKicker.setText(_("UNIT DESIGN"), font_small);
	s.captionSeparator.setText(WzString::fromUtf8("  \u00B7  "), font_large);
	s.captionSeparatorSmall.setText(WzString::fromUtf8("  \u00B7  "), font_medium);
}

static void refreshCaption()
{
	refreshCaptionFor(scene().design);
}

// ---------------------------------------------------------------------------------------------------------------
// Choreography

static void enterStage(Stage stage, double now, double duration)
{
	Scene& s = scene();
	s.stage = stage;
	s.stageStart = now;
	s.stageDuration = duration;
}

static bool requestNext(bool full)
{
	Scene& s = scene();
	DesignSpec spec;
	SwapKind kind = SwapKind::Weapon;
	if (full)
	{
		// (Sometimes the unit converts between ground and air instead: then it is a swap, not a whole new design)
		bool converted = false;
		spec = s.catalog.nextFullDesign(s.rng, s.hasDesign ? &s.design.spec : nullptr, converted);
		if (converted)
		{
			full = false;
			kind = SwapKind::Conversion;
		}
	}
	else
	{
		bool found = false;
		for (int attempt = 0; attempt < 3 && !found; ++attempt)
		{
			kind = s.catalog.pickSwapKind(s.rng, s.lastSwap, s.design.flying);
			found = s.catalog.swapOne(s.design.spec, kind, s.rng, spec);
		}
		if (!found)
		{
			return false;
		}
	}
	ResolvedDesign resolved;
	if (!s.catalog.resolve(spec, resolved))
	{
		return false;
	}
	s.next = resolved;
	s.hasNext = true;
	s.nextIsFull = full;
	s.nextSwap = kind;
	s.assets.request(s.next);
	return true;
}

static void settle(double now)
{
	Scene& s = scene();
	if (s.stage == Stage::Settled)
	{
		return;
	}
	if (s.stage == Stage::FullSwapOut && s.hasNext && s.assets.ready(s.next))
	{
		// Every part already left: bring the next design in (settled) rather than an empty pad
		applyFullDesign(now);
	}
	// What was coming next doesn't come: the change's hologram fades, and the showcase picks a change again on the
	// way back
	if (s.previewing)
	{
		s.rig.setHologram(UnitParts(), now, 0.25);
		s.previewing = false;
	}
	if (s.stage != Stage::FullSwapOut)
	{
		s.hasNext = false;
	}
	s.rig.settle(now, SETTLE_SECONDS);
	s.labels.tweenTo(0.f, now, 0.25, Ease::Out);
	s.caption.tweenTo(0.f, now, 0.3, Ease::Out);
	s.dolly.tweenTo(1.f, now, SETTLE_SECONDS, Ease::InOut);
	s.fog.tweenTo(0.f, now, SETTLE_SECONDS, Ease::InOut);

	s.resumeStage = Stage::Showcase;
	enterStage(Stage::Settled, now, 0.0);
}

static void resume(double now)
{
	Scene& s = scene();
	s.rig.stopSettling(now);
	s.caption.tweenTo(1.f, now, 0.6, Ease::InOut);
	if (!s.hasDesign)
	{
		enterStage(Stage::Loading, now, 0.0);
		return;
	}
	// A short showcase first
	enterStage(Stage::Showcase, now, RESUME_HOLD);
}

/// A light sweep: a bright bar passes over the unit (when it's complete). Not in minimal motion
static void lightSweep(double now)
{
	Scene& s = scene();
	if (s.minimalMotion)
	{
		return;
	}
	s.sweep.set(0.f);
	s.sweep.tweenTo(1.f, now + 0.15, 1.3, Ease::InOut);
}

static void startShowcase(double now)
{
	Scene& s = scene();
	enterStage(Stage::Showcase, now, s.catalog.timing().showcase);
	s.caption.tweenTo(1.f, now, 0.6, Ease::InOut);
	touchesOnShowcase(now);
}

static void advanceStage(double now)
{
	Scene& s = scene();
	const CatalogTiming& timing = s.catalog.timing();
	const double elapsed = now - s.stageStart;

	switch (s.stage)
	{
	case Stage::Loading:
		if (!s.hasNext)
		{
			requestNext(true);
		}
		if (s.hasNext && s.assets.ready(s.next))
		{
			applyFullDesign(now);
			if (s.firstArrival && !s.minimalMotion)
			{
				s.dolly.set(1.45f);
				s.dolly.tweenTo(1.f, now, timing.arrive + 0.8, Ease::Out);
				s.fog.set(0.85f);
				s.fog.tweenTo(0.f, now, timing.arrive, Ease::InOut);
			}
			s.firstArrival = false;
			enterStage(Stage::Assemble, now, timing.assemble);
		}
		break;

	case Stage::Assemble:
		if (elapsed >= s.stageDuration)
		{
			lightSweep(now);
			s.hexPulseStart = now; // (a design is complete: a pulse runs across the floor)
			startShowcase(now);
		}
		break;

	case Stage::Showcase:
		if (!s.hasNext)
		{
			requestNext(s.swapsDone >= s.catalog.swapsPerDesign());
		}
		if (elapsed >= s.stageDuration)
		{
			if (s.hasNext && s.nextIsFull)
			{
				s.rig.departAll(now);
				s.caption.tweenTo(0.f, now, 0.4, Ease::Out);
				enterStage(Stage::FullSwapOut, now, 1.0);
			}
			else if (s.minimalMotion)
			{
				// No exploded view: swap in place with a cross-dissolve
				if (s.hasNext && s.assets.ready(s.next))
				{
					applySwap(now);
					enterStage(Stage::Swap, now, timing.swap + 0.6 + ((s.lastSwap == SwapKind::Conversion) ? 1.2 : 0.0));
				}
			}
			else
			{
				s.rig.setExplode(1.f, now, timing.explode, Ease::InOut);
				enterStage(Stage::Explode, now, timing.explode);
			}
		}
		break;

	case Stage::Explode:
		if (elapsed >= s.stageDuration * 0.6)
		{
			s.labels.retarget(1.f, now, 0.4, Ease::Out);
		}
		if (elapsed >= s.stageDuration)
		{
			enterStage(Stage::ExplodedHold, now, timing.explodedHold);
		}
		break;

	case Stage::ExplodedHold:
		if (!s.previewing && s.hasNext && !s.nextIsFull && s.nextSwap != SwapKind::Conversion && s.assets.ready(s.next))
		{
			// The change shows first as a hologram over the unit (as a design screen previews a hovered part)
			ResolvedDesign next = s.next;
			UnitParts preview = unitParts(next, s.assets);
			touchesAdjustDesign(next, preview, false, s.nextSwap);
			s.rig.setHologram(preview, now, 0.3);
			s.previewing = true;
		}
		if (elapsed >= s.stageDuration)
		{
			if (s.hasNext && !s.nextIsFull && s.assets.ready(s.next))
			{
				applySwap(now);
				// (a conversion also lifts off or lands)
				enterStage(Stage::Swap, now, timing.swap + ((s.lastSwap == SwapKind::Conversion) ? 1.6 : 0.0));
			}
			else if (elapsed >= s.stageDuration + MAX_EXPLODED_WAIT)
			{
				// The part never became ready: give up on this swap
				s.hasNext = false;
				if (s.previewing)
				{
					s.rig.setHologram(UnitParts(), now, 0.25);
					s.previewing = false;
				}
				s.labels.tweenTo(0.f, now, 0.3, Ease::Out);
				s.rig.setExplode(0.f, now, timing.collapse, Ease::InOut);
				enterStage(Stage::Collapse, now, timing.collapse);
			}
		}
		break;

		case Stage::Swap:
		if (elapsed >= s.stageDuration)
		{
			s.hexPulseStart = now; // (the new part is in)
			if (s.minimalMotion)
			{
				startShowcase(now);
			}
			else
			{
				s.labels.tweenTo(0.f, now, 0.3, Ease::Out);
				s.rig.setExplode(0.f, now, timing.collapse, Ease::InOut);
				enterStage(Stage::Collapse, now, timing.collapse);
			}
		}
		break;

	case Stage::Collapse:
		if (elapsed >= s.stageDuration)
		{
			if (s.lastSwap == SwapKind::Conversion)
			{
				lightSweep(now); // (a new unit, as much as a new design is)
			}
			s.rig.flashSeated(now, 0.8f, 0.45);
			startShowcase(now);
		}
		break;

	case Stage::FullSwapOut:
		if (elapsed >= s.stageDuration && s.hasNext && s.assets.ready(s.next))
		{
			applyFullDesign(now);
			enterStage(Stage::Assemble, now, timing.assemble);
		}
		break;

	case Stage::Settled:
	case Stage::Formation: // (menuscene_formation.cpp directs it)
		break;
	}
}

// ---------------------------------------------------------------------------------------------------------------
// The formation view's first unit: the scene's own (menuscene_formation.cpp)

void formationHeroEnters(double now)
{
	Scene& s = scene();
	if (s.stage == Stage::Formation)
	{
		return; // (back while it was ending)
	}
	// The showcase stops where it is: the unit settles (whole, its turrets home, a VTOL landed),
	// and what was coming next doesn't come
	if (s.previewing)
	{
		s.rig.setHologram(UnitParts(), now, 0.25);
		s.previewing = false;
	}
	s.hasNext = false;
	s.rig.settle(now, SETTLE_SECONDS);
	s.labels.tweenTo(0.f, now, 0.25, Ease::Out);
	s.caption.tweenTo(0.f, now, 0.3, Ease::Out);
	s.captionHighlight.set(0.f);
	s.dolly.tweenTo(1.f, now, SETTLE_SECONDS, Ease::InOut);
	s.fog.tweenTo(0.f, now, SETTLE_SECONDS, Ease::InOut);
	s.dragging = false;
	enterStage(Stage::Formation, now, 0.0);
}

void formationHeroShows(const ResolvedDesign& design, double now)
{
	Scene& s = scene();
	s.design = design;
	s.hasDesign = true;
	s.swapsDone = 0;
	refreshCaption();
	repairBayRemember(s.design.spec);
	rearmPadRemember(s.design.spec);
}

void formationHeroCleared()
{
	scene().hasDesign = false;
}

void formationHeroLeaves(double now)
{
	Scene& s = scene();
	// (the turntable turns again as it goes back to the middle, and a VTOL takes off)
	s.rig.stopSettling(now);
	s.caption.tweenTo(0.f, now, 0.3, Ease::Out);
}

void formationHeroBack(double now)
{
	Scene& s = scene();
	refreshCaption();
	const bool showing = s.hasDesign && std::any_of(s.rig.parts().begin(), s.rig.parts().end(), [](const PartInstance& p) { return !p.leaving; });
	if (!showing)
	{
		s.hasDesign = false;
		enterStage(Stage::Loading, now, 0.0);
		return;
	}
	s.caption.tweenTo(1.f, now, 0.6, Ease::InOut);
	// (a short showcase, then the cycle goes on from this design)
	enterStage(Stage::Showcase, now, RESUME_HOLD);
}

static void updateParticles(double now, float dt)
{
	Scene& s = scene();
	const float r = s.rig.radius();

	// Dust motes drifting through the light
	const size_t wantedDust = static_cast<size_t>(90.f * s.ambient.value);
	size_t dust = 0;
	for (const auto& p : s.particles)
	{
		dust += (p.kind == ParticleKind::Dust) ? 1 : 0;
	}
	while (dust < wantedDust && now >= s.nextDust)
	{
		Particle p;
		p.pos = glm::vec3(randomFloat(-3.2f * r, 3.2f * r), randomFloat(0.f, 2.6f * r), randomFloat(-3.2f * r, 2.0f * r));
		p.vel = glm::vec3(randomFloat(-3.f, 3.f), randomFloat(0.5f, 3.5f), randomFloat(-3.f, 3.f));
		p.life = randomFloat(6.f, 12.f);
		p.size = randomFloat(0.45f, 1.3f);
		p.intensity = randomFloat(0.12f, 0.32f);
		p.colour = touchesDustColour(glm::vec3(1.0f, 0.93f, 0.82f));
		s.particles.push_back(p);
		++dust;
		s.nextDust = now + (dust < wantedDust / 2 ? 0.0 : 0.06);
	}

	studioUpdateParticles(s.particles, now, dt, 3.2f * r);
}

/// Minimal motion: one framed size for every unit (a large one's, so the smaller ones show smaller), and its center
/// height (a share of it). A unit up to STEADY_OVERFILL of it just fills more of the scene.
/// Only a larger one grows it.
static constexpr float STEADY_RADIUS = 66.f;
static constexpr float STEADY_OVERFILL = 1.2f;
static constexpr float STEADY_CENTER_Y = 0.48f;
/// Minimal motion: how much of the scene rect's height the framed size fills (the camera's fill is for the
/// regular motion, whose exploded view is wider still)
static constexpr float STEADY_FILL = 0.62f;

float sceneFramedRadius()
{
	const Scene& s = scene();
	return (s.minimalMotion && s.steadyRadius > 0.f) ? s.steadyRadius : s.rig.framedRadius();
}

/// The Design Bay's shot: the unit on show, framed in the scene rect (`explode`: wider for the exploded view,
/// `dolly`: the arrival's dolly-in)
static CameraShot designBayShot(float explode, float dolly)
{
	Scene& s = scene();
	const float uiW = viewWidth();
	const float uiH = viewHeight();
	const CatalogCamera& cam = s.catalog.camera();
	CameraShot shot;
	shot.fovY = glm::radians(cam.fovY);
	const float tanHalf = std::tan(shot.fovY * 0.5f);
	const float aspect = uiW / uiH;
	// (minimal motion: one framing for every unit - the camera doesn't zoom to each)
	const float framedRadius = sceneFramedRadius();
	const float r = framedRadius * (1.f + 0.3f * explode);
	const float rectFracH = s.framing.w / uiH;
	const float rectFracW = s.framing.z / uiW;

	const float fill = s.minimalMotion ? STEADY_FILL : cam.fill;
	float distance = r / (fill * rectFracH * tanHalf);
	distance = std::max(distance, r / (0.8f * rectFracW * tanHalf * aspect));
	shot.distance = distance * dolly;

	const float centerY = s.minimalMotion ? STEADY_CENTER_Y * s.steadyRadius : s.rig.framedCenterY();
	shot.target = glm::vec3(0.f, centerY * 0.85f + explode * 0.45f * framedRadius, 0.f);
	shot.elevation = glm::radians(cam.elevation);
	return shot;
}

CameraShot blendShots(const CameraShot& a, const CameraShot& b, float t)
{
	if (t <= 0.f)
	{
		return a;
	}
	if (t >= 1.f)
	{
		return b;
	}
	CameraShot shot;
	shot.target = glm::mix(a.target, b.target, t);
	// (the distance in equal ratios: a long pull back doesn't rush at its start)
	shot.distance = std::exp(glm::mix(std::log(std::max(a.distance, 1.f)), std::log(std::max(b.distance, 1.f)), t));
	shot.elevation = glm::mix(a.elevation, b.elevation, t);
	shot.fovY = glm::mix(a.fovY, b.fovY, t);
	return shot;
}

/// The camera for a shot: it looks along -z from in front of the scene (+z), up from the horizon by the shot's
/// elevation, with its lens shifted to put the target at the center of the scene rect
static void buildCamera(CameraFrame& out, const CameraShot& shot)
{
	Scene& s = scene();
	const float uiW = viewWidth();
	const float uiH = viewHeight();
	const float aspect = uiW / uiH;
	const float distance = shot.distance;
	const glm::vec3 lookAt = shot.target;
	const float el = shot.elevation;
	const glm::vec3 position = lookAt + distance * glm::vec3(0.f, std::sin(el), std::cos(el));
	// The game's conventions (piematrix.cpp): a left-handed view space looking down +z, and a projection that
	// mirrors z. (A right-handed camera would show every model mirrored, with its winding - and so the
	// back-face culling - inverted.)
	out.view = glm::lookAtLH(position, lookAt, glm::vec3(0.f, 1.f, 0.f));
	out.nearPlane = std::max(1.f, distance * 0.05f);
	out.farPlane = distance * 40.f;
	glm::mat4 proj = glm::perspective(shot.fovY, aspect, out.nearPlane, out.farPlane) * glm::scale(glm::vec3(1.f, 1.f, -1.f));

	// Lens shift: put the target at the center of the scene rect without turning the camera
	const float cx = ((s.framing.x + s.framing.z * 0.5f) / uiW) * 2.f - 1.f;
	const float cy = 1.f - ((s.framing.y + s.framing.w * 0.5f) / uiH) * 2.f - 0.05f;
	proj = glm::translate(glm::vec3(cx, cy, 0.f)) * proj;

	out.proj = proj;
	out.viewProj = proj * out.view;
	out.position = position;
	out.target = lookAt;
	// Screen right, in world space (world -x, with the camera on +z)
	out.right = glm::normalize(glm::vec3(out.view[0][0], out.view[1][0], out.view[2][0]));
	out.uiWidth = uiW;
	out.uiHeight = uiH;
	out.aspect = aspect;
	out.valid = true;
}

static void updateCamera(float dt)
{
	Scene& s = scene();
	const float uiW = viewWidth();
	const float uiH = viewHeight();
	const glm::vec2 view(uiW, uiH);
	const WzRect& rect = s.hints.sceneRect;
	glm::vec4 target(rect.x(), rect.y(), std::max(1, rect.width()), std::max(1, rect.height()));
	// Hints laid out before a resize (the menu lays itself out for the new size after this frame): scaled to the view
	const bool staleHints = s.hintsView != view;
	if (staleHints && s.hintsView.x > 0.f && s.hintsView.y > 0.f)
	{
		const glm::vec2 scale = view / s.hintsView;
		target *= glm::vec4(scale.x, scale.y, scale.x, scale.y);
	}
	if (s.hints.formation.has_value() && target.z < uiW * 0.3f)
	{
		// (a formation with too little room beside the menu: framed in the whole view, behind the panels)
		target = glm::vec4(0.f, 0.f, uiW, uiH);
	}
	// A resize moves the framing at once, without a glide
	if (!s.framingValid || s.framingView != view || (s.framingFromStaleHints && !staleHints))
	{
		s.framing = target;
		s.framingView = view;
		s.framingFromStaleHints = staleHints;
		s.framingValid = true;
	}
	else if (s.minimalMotion)
	{
		// No gliding: the framing of the menu the scene is shown beside, held behind the others (and a change of it
		// between two such menus, cut)
		if (s.focus == MenuSceneLayoutHints::Focus::Showcase)
		{
			s.framing = target;
		}
	}
	else
	{
		const float k = 1.f - std::exp(-dt * 5.f);
		s.framing += (target - s.framing) * k;
	}
	if (s.minimalMotion)
	{
		// One framed size for every unit: smoothly larger for a unit larger than it - by more than a little (not
		// creeping with each slightly larger one)
		const float wanted = std::max(STEADY_RADIUS, s.rig.hasUnit() ? s.rig.radius() / STEADY_OVERFILL : 0.f);
		if (s.steadyTarget <= 0.f || wanted > s.steadyTarget * 1.03f)
		{
			s.steadyTarget = wanted;
		}
		s.steadyRadius = (s.steadyRadius <= 0.f) ? s.steadyTarget
			: s.steadyRadius + (s.steadyTarget - s.steadyRadius) * (1.f - std::exp(-dt * 1.5f));
	}

	CameraShot shot = designBayShot(s.rig.explode(), s.dolly.value);
	const float formation = formationAmount();
	if (formation > 0.f)
	{
		// (the formation view: the camera cranes up and back to frame it)
		shot = blendShots(shot, formationShot(uiW, uiH, s.framing, shot.fovY), formation);
	}
	buildCamera(s.camera, shot);
	// The Design Bay's framing without the explode / arrival dolly: the Repair Bay is placed with it, so it holds still
	// (in the formation view too, as it fades out)
	buildCamera(s.restCamera, designBayShot(0.f, 1.f));
}

static void handleInput(double now)
{
	Scene& s = scene();
	if (s.focus != MenuSceneLayoutHints::Focus::Showcase || formationActive())
	{
		s.dragging = false;
		return;
	}
	const int mx = mouseX();
	const int my = mouseY();
	auto overScene = [&]() {
		if (!s.hints.sceneRect.contains(mx, my))
		{
			return false;
		}
		// (a press on a widget in front, ex. a notification or a link, is the widget's)
		const auto widget = getMouseOverWidget().lock();
		if (widget && widget->parent() != nullptr)
		{
			return false;
		}
		for (const auto& occluder : s.hints.occluders)
		{
			if (occluder.contains(mx, my))
			{
				return false;
			}
		}
		return true;
	};
	if (mousePressed(MOUSE_LMB) && overScene())
	{
		s.dragging = true;
		s.dragLastX = mx;
		s.dragTravel = 0;
	}
	if (s.dragging)
	{
		if (mouseDown(MOUSE_LMB))
		{
			const int dx = mx - s.dragLastX;
			s.dragLastX = mx;
			s.dragTravel += std::abs(dx);
			s.rig.turn(static_cast<float>(dx) * 0.45f);
			s.dragResumeAt = now + 2.5;
		}
		else
		{
			s.dragging = false;
			if (s.dragTravel < 4 && s.stage == Stage::Showcase)
			{
				// A click on the tank: skip ahead to the next swap
				s.stageDuration = std::min(s.stageDuration, now - s.stageStart + 0.05);
				s.dragResumeAt = now;
			}
		}
	}
}

/// A hover bobs (and on leap day, everything hops)
static bool bobs()
{
	const Scene& s = scene();
	return s.design.propulsionType == "Hover" || (touchesHop() && !s.design.flying);
}

/// With the settled accumulation, a settled scene pauses, to be accumulated into a clean image
static bool restsWhenSettled()
{
	return scene().offscreen && menuScene_WantsAccumulation();
}

static void updateFocus(double now)
{
	Scene& s = scene();
	MenuSceneLayoutHints::Focus wanted = s.hints.focus;
	if (mapPreviewOwnsBackdrop() || !screen_GetBackDrop())
	{
		wanted = MenuSceneLayoutHints::Focus::Hidden;
	}
	// A narrow window leaves no room to show off: keep it calm
	if (wanted == MenuSceneLayoutHints::Focus::Showcase && s.hints.sceneRect.width() < viewWidth() * 0.25f)
	{
		wanted = MenuSceneLayoutHints::Focus::Background;
	}

	const auto previous = s.focus;
	s.focus = wanted;
	if (wanted == MenuSceneLayoutHints::Focus::Showcase && previous != MenuSceneLayoutHints::Focus::Showcase)
	{
		s.showcaseFocusSince = now;
	}
	if (formationActive() || s.hints.formation.has_value())
	{
		// A formation is what its screen shows: live and undimmed (menuscene_formation.cpp directs the units)
		if (wanted != MenuSceneLayoutHints::Focus::Hidden)
		{
			s.dim.retarget(0.f, now, 0.3, Ease::Out);
			s.ambient.retarget(s.minimalMotion ? 0.f : 1.f, now, 0.6, Ease::InOut);
			s.rig.setHoverBob(0.f, now, 0.6);
		}
		return;
	}

	if (wanted == MenuSceneLayoutHints::Focus::Background || wanted == MenuSceneLayoutHints::Focus::Hidden)
	{
		if (s.hasDesign)
		{
			settle(now);
		}
		s.dim.retarget(s.offscreen ? 0.1f : 0.3f, now, 0.3, Ease::Out);
		s.ambient.retarget(s.minimalMotion ? 0.f : 0.55f, now, 0.6, Ease::InOut);
		s.rig.setHoverBob(bobs() ? 0.4f : 0.f, now, 0.6);
	}
	else
	{
		if (s.stage == Stage::Settled && (now - s.showcaseFocusSince) >= RESUME_HYSTERESIS)
		{
			resume(now);
		}
		s.dim.retarget(0.f, now, 0.3, Ease::Out);
		s.ambient.retarget(s.minimalMotion ? 0.f : 1.f, now, 0.6, Ease::InOut);
		s.rig.setHoverBob((bobs() && !s.minimalMotion) ? 1.f : 0.f, now, 0.6);
	}
}

/// What the held image lives in: if any of these surfaces was (re)allocated, nothing is held yet
static std::vector<uintptr_t> heldSurfaceSignature()
{
	auto& ctx = gfx_api::context::get();
	std::vector<uintptr_t> signature;
	for (auto id : {gfx_api::PipelineSurfaceId::SceneColor, gfx_api::PipelineSurfaceId::MenuDofColor, gfx_api::PipelineSurfaceId::MenuSceneDepth,
		gfx_api::PipelineSurfaceId::MenuDetailColor, gfx_api::PipelineSurfaceId::MenuAccumColor})
	{
		signature.push_back(reinterpret_cast<uintptr_t>(ctx.getPipelineSurface(id)));
		const auto dims = ctx.getPipelineSurfaceDimensions(id);
		signature.push_back(dims.has_value() ? (static_cast<uintptr_t>(dims->first) << 16) ^ dims->second : 0);
	}
	// (and the part of them drawn: the resolution, adapted)
	const auto used = ctx.getSceneRenderTargetDimensions();
	signature.push_back((static_cast<uintptr_t>(used.first) << 16) ^ used.second);
	return signature;
}

/// What a frame would draw: its draws, sprites and camera (to tell a still scene)
static uint64_t drawnHash()
{
	const Scene& s = scene();
	uint64_t h = 1469598103934665603ull;
	auto mix = [&h](const void* data, size_t size) {
		const unsigned char* bytes = static_cast<const unsigned char*>(data);
		for (size_t i = 0; i < size; ++i)
		{
			h = (h ^ bytes[i]) * 1099511628211ull;
		}
	};
	auto mixFloat = [&mix](float v) { mix(&v, sizeof(v)); };
	mix(&s.camera.viewProj, sizeof(s.camera.viewProj));
	for (const PartDraw& d : s.frame.draws)
	{
		mix(&d.shape, sizeof(d.shape));
		mix(&d.matrix, sizeof(d.matrix));
		for (float v : {d.materialize, d.holo, d.alpha, d.flash, d.damage, d.ember, d.emissive.a, d.slice.y})
		{
			mixFloat(v);
		}
	}
	for (const SpriteDraw& sprite : s.frame.sprites)
	{
		mix(&sprite.shape, sizeof(sprite.shape));
		mix(&sprite.pos, sizeof(sprite.pos));
		mix(&sprite.matrix, sizeof(sprite.matrix));
		mixFloat(sprite.intensity);
		mix(&sprite.frame, sizeof(sprite.frame));
	}
	for (float v : {s.dim.value, s.fog.value, s.ambient.value, s.sweep.value})
	{
		mixFloat(v);
	}
	return h;
}

/// The settled accumulation: paused (settled behind a screen)
static bool settledAndStill()
{
	return scene().paused;
}

static void updateRedrawPacing(double now)
{
	Scene& s = scene();
	s.redrawThisFrame = true;
	s.accum.index = -1;
	s.accum.held = false;
	if (!s.offscreen)
	{
		return;
	}
	// A frame the scene skips shows the image it drew last: only possible while the surfaces holding it stay the same
	const std::vector<uintptr_t> signature = heldSurfaceSignature();
	const bool surfacesKept = (signature == s.heldSurfaces);
	const bool msaa = gfx_api::context::get().isSceneMSAAEnabled();

	// The settled accumulation: while still, frames blend into a running mean (forced, however slow the settled
	// redraw rate), then the image is held until something changes
	// (not while a capture simulates up to its time: nothing is drawn, so nothing would be in the mean)
	if (menuScene_WantsAccumulation() && !msaa && !(capture.enabled && !capture.frozen))
	{
		const uint64_t hash = drawnHash();
		const bool still = settledAndStill();
		if (!still || hash != s.accum.hash || !surfacesKept)
		{
			s.accum.count = 0;
		}
		s.accum.hash = hash;
		if (still)
		{
			if (s.accum.count >= ACCUM_FRAMES)
			{
				s.redrawThisFrame = false;
				s.accum.held = true;
				return;
			}
			if (s.accum.count == 0)
			{
				s.accum.time = s.time;
			}
			s.accum.index = s.accum.count++;
			++s.accum.serial;
			s.heldSurfaces = signature;
			return;
		}
	}

	// Back on the main menu, the settled scene draws every frame until it resumes
	if (s.stage == Stage::Settled && s.focus != MenuSceneLayoutHints::Focus::Showcase && surfacesKept && !msaa)
	{
		const bool stillSettling = (now - s.stageStart) < SETTLE_SECONDS * 1.6;
		const double hz = (s.ambient.value > 0.01f) ? SETTLED_REDRAW_HZ : SETTLED_STILL_REDRAW_HZ;
		if (!stillSettling && s.lastSceneDraw >= 0.0 && (now - s.lastSceneDraw) < (1.0 / hz))
		{
			s.redrawThisFrame = false;
			return;
		}
	}
	s.heldSurfaces = signature;
}

/// Halton sequence (base 2 or 3), for the accumulation's sub-pixel offsets
static float halton(int index, int base)
{
	float f = 1.f;
	float r = 0.f;
	while (index > 0)
	{
		f /= static_cast<float>(base);
		r += f * static_cast<float>(index % base);
		index /= base;
	}
	return r;
}

/// The settled accumulation: this frame's weight in the running mean, the shaders' time held, and the camera a
/// fraction of a pixel aside (the first frame centered, while the labels use the scene's own camera)
static void applyAccumulation(StudioFrame& f)
{
	const Scene& s = scene();
	f.accumWeight = 1.f;
	if (s.accum.index < 0)
	{
		return;
	}
	f.accumWeight = 1.f / static_cast<float>(s.accum.index + 1);
	f.time = s.accum.time;
	if (s.accum.index > 0)
	{
		const auto drawable = gfx_api::context::get().getDrawableDimensions();
		const glm::vec2 jitter(halton(s.accum.index, 2) - 0.5f, halton(s.accum.index, 3) - 0.5f);
		const glm::vec2 ndc = 2.f * jitter / glm::vec2(std::max<uint32_t>(drawable.first, 1), std::max<uint32_t>(drawable.second, 1));
		f.camera.proj = glm::translate(glm::vec3(ndc, 0.f)) * f.camera.proj;
		f.camera.viewProj = f.camera.proj * f.camera.view;
	}
}

/// The rest of what the studio draws this frame (the draw list and sprites are already in it)
static void buildFrame(size_t heroDraws)
{
	Scene& s = scene();
	StudioFrame& f = s.frame;
	f.camera = s.camera;
	// The studio's look (data)
	f.rig = s.catalog.look().rig;
	f.grade = s.catalog.look().grade;
	f.skyDiscs.clear();
	f.quality = qualitySettings();
	f.particles = s.particles;
	f.pointLight = StudioPointLight();
	const float setVisible = formationSetVisibility();
	if (s.bay.lightRadius > 0.f && setVisible > 0.f)
	{
		f.pointLight.position = s.bay.lightPos;
		f.pointLight.colour = s.bay.lightColour * setVisible;
		f.pointLight.radius = s.bay.lightRadius;
	}
	if (setVisible < 1.f)
	{
		// (the Repair Bay's and the Rearming Pad's sparks, smoke and dust fade with them)
		for (auto& p : f.particles)
		{
			if (p.group == kParticleGroupRepairBay || p.group == kParticleGroupRearmPad)
			{
				p.intensity *= setVisible;
			}
		}
	}
	f.radius = sceneFramedRadius();
	f.coverRadius = std::max(f.radius, s.rig.radius());
	f.centerY = s.rig.framedCenterY();
	f.contactCenter = s.rig.contactCenter();
	// (a VTOL's contact shadow widens and fades as it rises)
	const float lift = std::max(0.f, s.rig.height()) / std::max(f.radius, 1.f);
	f.contactRadius = s.rig.contactRadius() * (1.f + 0.8f * lift);
	f.contactFade = std::clamp(lift / 1.2f, 0.f, 0.85f);
	f.explode = s.rig.explode();
	f.sweep = StudioFrame::Sweep();
	if (s.sweep.value < 1.f && s.camera.valid)
	{
		// Diagonally across the screen, top left to bottom right, over the unit and a little past it
		const float r = s.rig.framedRadius();
		f.sweep.amount = std::sin(s.sweep.value * 3.1415926f) * (1.f - s.dim.value);
		f.sweep.center = glm::vec3(0.f, s.rig.framedCenterY(), 0.f);
		f.sweep.dir = glm::normalize(s.camera.right * 0.85f - glm::vec3(0.f, 0.55f, 0.f));
		f.sweep.position = (s.sweep.value * 2.f - 1.f) * 1.5f * r;
		f.sweep.halfWidth = 0.2f * r;
		f.sweep.colour = glm::vec3(1.f, 0.97f, 0.92f) * 2.4f;
	}
	f.dim = s.dim.value;
	f.fog = s.fog.value;
	f.ambient = s.ambient.value;
	f.teamColour = s.teamColour;
	f.time = s.time;
	f.minimalMotion = s.minimalMotion;
	f.hexPulse = (s.hexPulseStart >= 0.0) ? static_cast<float>(s.time - s.hexPulseStart) : -1.f;
	// The occasions' look
	touchesApplyFrame(f, heroDraws);
	// A formation's sizes, contact shadows, lighting and highlight
	f.spread = 1.f;
	f.ring = glm::vec4(0.f);
	f.fade = 0.f;
	f.contacts.clear();
	formationApplyFrame(f);

	applyAccumulation(f);
}

/// A frozen capture of a still, settled scene goes on accumulating (as the live scene would), then holds
static void continueFrozenAccumulation()
{
	Scene& s = scene();
	if (s.accum.held || !s.offscreen || !menuScene_WantsAccumulation() || gfx_api::context::get().isSceneMSAAEnabled()
		|| !settledAndStill())
	{
		return;
	}
	if (s.accum.count >= ACCUM_FRAMES)
	{
		s.redrawThisFrame = false;
		s.accum.held = true;
		s.accum.index = -1;
		debug(LOG_INFO, "Design Bay: capture accumulated (%d frames)", s.accum.count);
		return;
	}
	if (s.accum.count == 0)
	{
		s.accum.time = s.time;
		debug(LOG_INFO, "Design Bay: capture accumulating");
	}
	s.accum.index = s.accum.count++;
	++s.accum.serial;
	s.redrawThisFrame = true;
	s.frame.camera = s.camera;
	s.frame.time = s.time;
	applyAccumulation(s.frame);
}

/// The quality level changed under the scene (Auto, the GPU not keeping up): what the frames hold is stale, and its
/// pipelines are built now rather than as they first show
static void qualityChanged()
{
	Scene& s = scene();
	s.heldSurfaces.clear();
	s.atlasState = ShadowAtlasState();
	s.accum = Scene::Accumulation();
	syncBlurSurfaces();
	menuScene_PrewarmAll();
}

/// The formation view: the Design Bay's set - the Repair Bay, the Rearming Pad, the occasions' props (the draws and
/// sprites after `firstDraw` / `firstSprite`) - fades out as it comes, and back as it goes
static void fadeSet(size_t firstDraw, size_t firstSprite)
{
	Scene& s = scene();
	const float visible = formationSetVisibility();
	if (visible >= 1.f)
	{
		return;
	}
	auto& draws = s.frame.draws;
	auto& sprites = s.frame.sprites;
	if (visible <= 0.001f)
	{
		draws.erase(draws.begin() + static_cast<std::ptrdiff_t>(std::min(firstDraw, draws.size())), draws.end());
		sprites.erase(sprites.begin() + static_cast<std::ptrdiff_t>(std::min(firstSprite, sprites.size())), sprites.end());
		return;
	}
	for (size_t i = firstDraw; i < draws.size(); ++i)
	{
		draws[i].alpha *= visible;
		draws[i].castsShadow = draws[i].castsShadow && visible > 0.5f;
	}
	for (size_t i = firstSprite; i < sprites.size(); ++i)
	{
		sprites[i].intensity *= visible;
	}
}

/// A formation's caption: its highlighted unit's design (none without a highlight)
static void updateFormationCaption(double now)
{
	Scene& s = scene();
	if (!formationActive())
	{
		return;
	}
	static DesignSpec captioned;
	ResolvedDesign highlighted;
	if (formationHighlightDesign(highlighted))
	{
		if (highlighted.spec != captioned || s.captionStrings.empty())
		{
			captioned = highlighted.spec;
			refreshCaptionFor(highlighted);
		}
		s.caption.retarget(1.f, now, 0.4, Ease::InOut);
	}
	else
	{
		captioned = DesignSpec();
		s.caption.retarget(0.f, now, 0.3, Ease::Out);
	}
}

/// The catalog (loaded once): false without it (the classic backdrop instead)
static bool ensureCatalog()
{
	Scene& s = scene();
	if (!s.catalogTried)
	{
		s.catalogTried = true;
		s.seed = capture.enabled ? capture.seed : static_cast<uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count());
		s.rng.seed(s.seed);
		if (!s.catalog.load())
		{
			debug(LOG_WARNING, "Design Bay: falling back to the classic backdrop");
		}
		s.lastRealTime = realTime;
	}
	return s.catalog.loaded();
}

/// Draws offscreen (through the title scene passes) rather than straight into the backdrop pass
static bool wantsOffscreen()
{
	return !war_getMenuSceneForceDirect() && display3d_ensureScreenTriangleVBO() != nullptr;
}

static void update()
{
	Scene& s = scene();

	if (!sceneWanted() || GetGameMode() != GS_TITLE_SCREEN)
	{
		if (s.hasDesign || s.active)
		{
			releaseScene();
		}
		s.active = false;
		syncBlurSurfaces();
		return;
	}

	if (!ensureCatalog())
	{
		s.active = false;
		return;
	}
	if (!s.touches.started)
	{
		touchesStart(s.time);
	}

	// The frontend released its models (a game started and ended): start over
	s.assets.validate();
	if (s.hasDesign && !s.assets.ready(s.design))
	{
		releaseScene();
	}

	if (capture.frozen)
	{
		// (a still, settled frame goes on accumulating)
		continueFrozenAccumulation();
		return;
	}
	const uint32_t nowMs = realTime;
	float dt = static_cast<float>(nowMs - s.lastRealTime) / 1000.f;
	s.lastRealTime = nowMs;
	dt = std::clamp(dt, 0.f, 0.1f);
	const float realDt = dt;
	if (capture.enabled)
	{
		dt = static_cast<float>(std::min(capture.step, capture.stopAt - capture.clock));
	}

	s.minimalMotion = (effectiveMode() == MENU_BACKGROUND_MODE::DESIGN_BAY_MINIMAL_MOTION);
	UnitRig::Settings rigSettings;
	rigSettings.minimalMotion = s.minimalMotion;
	touchesRigSettings(rigSettings);
	if (formationActive())
	{
		// (the formation's lead is the scene's unit: never golden, as the formation's other units)
		rigSettings.tint = glm::vec4(0.f);
	}
	s.rig.setSettings(rigSettings);
	s.rig.setRandom(&s.rng);
	if (!s.layoutHintsThisFrame)
	{
		s.hints = stubLayoutHints();
		s.hintsView = glm::vec2(viewWidth(), viewHeight());
	}
	s.layoutHintsThisFrame = false;
	formationDebugHints(s.time, s.hints, viewWidth(), viewHeight());
	if (capture.enabled && capture.clock >= capture.behindFrom && capture.clock < capture.behindTo)
	{
		s.hints.focus = MenuSceneLayoutHints::Focus::Background;
	}

	updateFocus(s.time + dt);
	if (s.focus == MenuSceneLayoutHints::Focus::Hidden)
	{
		// Paused: nothing is visible behind the UI
		s.active = false;
		return;
	}
	if (capture.enabled)
	{
		capture.clock += dt;
	}
	// With the settled accumulation, a scene that has settled behind a screen pauses - the set (the Repair Bay, the
	// rearming pad, the occasions) and the particles with it - so its image can be accumulated and held (once the
	// floor's pulse and the light sweep have run their course)
	s.paused = restsWhenSettled() && s.stage == Stage::Settled && s.focus != MenuSceneLayoutHints::Focus::Showcase
		&& (s.time - s.stageStart) >= SETTLE_SECONDS * 1.6
		&& (s.hexPulseStart < 0.0 || (s.time - s.hexPulseStart) > 3.0)
		&& s.sweep.value >= 1.f;
	if (s.paused)
	{
		dt = 0.f;
	}
	s.time += dt;
	const double now = s.time;

	s.assets.update(4);

	// Pick the render path: offscreen (with frosted glass) when the render graph can do it
	const bool offscreen = wantsOffscreen();
	if (s.pipelinesBroken)
	{
		debug(LOG_ERROR, "Design Bay: its shaders failed to build; falling back to the classic backdrop");
		s.pipelinesBroken = false;
		menuScene_MarkUnsupported();
		syncBlurSurfaces();
		if (!screen_IsMapPreview())
		{
			pie_LoadBackDrop(SCREEN_RANDOMBDROP);
		}
		return;
	}
	if (offscreen != s.offscreen || !s.active)
	{
		debug(LOG_INFO, "Design Bay: drawing %s", offscreen ? "through the title scene passes (frosted glass available)" : "straight into the backdrop pass");
	}
	s.offscreen = offscreen;
	syncBlurSurfaces();
	if (s.prewarmPending && (s.active || s.prepared) && s.offscreen)
	{
		s.prewarmPending = false;
		menuScene_PrewarmAll();
	}

	formationUpdate(now, dt);
	if (s.stage != Stage::Settled || s.focus == MenuSceneLayoutHints::Focus::Showcase)
	{
		advanceStage(now);
	}
	updateFormationCaption(now);

	handleInput(now);

	for (auto* anim : {&s.labels, &s.caption, &s.captionHighlight, &s.dim, &s.dolly, &s.fog, &s.ambient, &s.sweep})
	{
		anim->update(now);
	}
	const bool spinning = !s.dragging && now >= s.dragResumeAt && s.stage != Stage::Settled;
	const bool aiming = (s.stage == Stage::Showcase || (s.stage == Stage::Formation && s.rig.settling()))
		&& !s.minimalMotion && s.focus == MenuSceneLayoutHints::Focus::Showcase;
	s.rig.update(now, dt, spinning ? s.catalog.camera().orbitDegPerSec * dt : 0.f, aiming, s.stage != Stage::Settled);
	updateCamera(dt);
	s.rig.setScreenRight(s.camera.valid ? s.camera.right : glm::vec3(1.f, 0.f, 0.f));
	s.frame.draws.clear();
	s.frame.sprites.clear();
	s.frame.glowLight = StudioPointLight();
	s.rig.buildDraws(now, s.frame.draws, (s.focus == MenuSceneLayoutHints::Focus::Showcase) ? &s.particles : nullptr,
		&s.frame.sprites, &s.frame.glowLight);
	// (a formation's other units count with the unit on show, ex. for the occasions' looks)
	formationBuildDraws(now, dt, s.frame.draws, (s.focus == MenuSceneLayoutHints::Focus::Showcase) ? &s.particles : nullptr);
	const size_t heroDraws = s.frame.draws.size();
	const size_t setSprites = s.frame.sprites.size();
	repairBayUpdate(now, dt);
	rearmPadUpdate(now, dt);
	touchesUpdate(now, dt);
	fadeSet(heroDraws, setSprites);
	updateParticles(now, dt);
	// Auto quality: adapt the resolution (then the quality level) to how fast the GPU draws the scene.
	// Before the redraw pacing, so a change draws a frame rather than holding one.
	if (s.offscreen)
	{
		const bool centerStage = s.focus == MenuSceneLayoutHints::Focus::Showcase && s.stage != Stage::FullSwapOut && s.stage != Stage::Loading;
		if (adaptUpdate(realDt, centerStage))
		{
			qualityChanged();
		}
	}
	updateRedrawPacing(now);
	adaptNoteFrame(s.offscreen && s.redrawThisFrame);
	buildFrame(heroDraws);

	s.active = true;
	s.prepared = false; // (active now: its surfaces stay for that)
	if (capture.enabled && capture.clock >= capture.stopAt - 1e-9)
	{
		capture.frozen = true;
		s.redrawThisFrame = true; // (a settled scene may be throttled: the frozen frame must still be drawn)
		s.accum.held = false;
		debug(LOG_INFO, "Design Bay: capture frozen at t=%.3f (stage %d)", capture.clock, static_cast<int>(s.stage));
	}
}

} // namespace menuscene

// ---------------------------------------------------------------------------------------------------------------
// Public API

using namespace menuscene;

void menuScene_Update()
{
	update();
}

void menuScene_Shutdown()
{
	releaseScene();
	syncBlurSurfaces();
	studioRenderShutdown();
	menuScene_ShutdownGraphResources();
	// Only ever called outside a game (frontend / system shutdown). The 3D view makes its own again.
	display3d_releaseScreenTriangleVBO();
	// (the anti-aliasing's lookup textures: the game's SMAA uploads them again on first use)
	smaaFreeLutTextures();
}

// ---------------------------------------------------------------------------------------------------------------
// Pipelines built ahead (behind the start-up loading screen, and after a quality change)

static gfx_api::PipelinePrewarmJob prewarmJob;
static uint64_t prewarmGraphHash = 0;
static bool offscreenActive();

/// The pipelines of the graph the title will show, to build ahead
static void startPrewarm()
{
	const gfx_api::RenderTopologySnapshot snapshot = titleSceneTopologySnapshot();
	prewarmGraphHash = snapshot.materializeHash();
	prewarmJob = pie_GetCachedFrameRenderGraph().prewarmJob(snapshot);
}

bool menuScene_WillShow()
{
	return sceneWanted() && GetGameMode() == GS_TITLE_SCREEN;
}

bool menuScene_Wanted()
{
	return sceneWanted();
}

bool menuScene_Prepare()
{
	Scene& s = scene();
	if (!menuScene_WillShow() || !gfx_api::context::isInitialized() || !ensureCatalog())
	{
		return false;
	}
	s.offscreen = wantsOffscreen();
	s.prepared = true;
	syncBlurSurfaces();
	startPrewarm();
	// The first design's models too (menuScene_PrewarmStep loads them), so the first frame frames the unit
	if (!s.hasDesign && !s.hasNext)
	{
		requestNext(true);
	}
	debug(LOG_INFO, "Design Bay: building its %zu pipelines ahead", prewarmJob.total());
	return true;
}

bool menuScene_PrewarmStep(uint32_t budgetMs)
{
	Scene& s = scene();
	if (s.prepared && s.assets.pendingCount() > 0)
	{
		s.assets.update(budgetMs);
		return false;
	}
	// (the surfaces reallocated meanwhile, ex. the window resized: the graph again, skipping what is built already)
	if (!prewarmJob.finished() && titleSceneTopologySnapshot().materializeHash() != prewarmGraphHash)
	{
		startPrewarm();
	}
	const bool done = prewarmJob.step(std::chrono::milliseconds(budgetMs));
	if (done)
	{
		prewarmJob = gfx_api::PipelinePrewarmJob();
	}
	return done;
}

bool menuScene_PreparedOffscreen()
{
	return offscreenActive();
}

void menuScene_PrewarmAll()
{
	startPrewarm();
	while (!menuScene_PrewarmStep(1000u))
	{
	}
}

void menuScene_OptionChanged()
{
	Scene& s = scene();
	if (!sceneWanted())
	{
		releaseScene();
		syncBlurSurfaces();
		// Back to the still images
		if (GetGameMode() == GS_TITLE_SCREEN && !screen_IsMapPreview())
		{
			pie_LoadBackDrop(SCREEN_RANDOMBDROP);
		}
		return;
	}
	// Turned on (or switched between motion modes) behind the Options screen: start settled, not with a fly-in
	s.firstArrival = false;
	// (Seasonal Surprises may have changed: resolve the occasions again)
	if (s.touches.started)
	{
		touchesRelease();
		s.rig.setAttachments({}, s.time);
	}
	// (A quality change reallocates surfaces: draw the next frame rather than hold one)
	s.heldSurfaces.clear();
	// ... and may want pipelines not built yet: built at the next update (behind the Options screen), not as they
	// first show
	s.prewarmPending = true;
}

void menuScene_SetFormationFile(const std::string& path)
{
	formationSetDebugFile(path);
}

void menuScene_SetLayoutHints(const MenuSceneLayoutHints& hints)
{
	Scene& s = scene();
	s.hints = hints;
	s.hintsView = glm::vec2(viewWidth(), viewHeight());
	s.layoutHintsThisFrame = hints.valid;
}

void menuScene_OnMenuHover(MenuSceneCue cue)
{
	// Reserved for a menu-reactive scene: the layout forwards hovered entries here
	(void)cue;
}

bool menuScene_IsActive()
{
	const Scene& s = scene();
	if (capture.enabled && !capture.frozen)
	{
		return false; // (simulating up to the capture time: nothing to draw yet)
	}
	return s.active && GetGameMode() == GS_TITLE_SCREEN && !screen_IsMapPreview() && screen_GetBackDrop();
}

bool menuScene_UsesOffscreenPasses()
{
	return menuScene_IsActive() && scene().offscreen;
}

bool menuScene_WantsShadowPass()
{
	return menuScene_UsesOffscreenPasses() && qualitySettings().atlasSize > 0;
}

/// The scene draws offscreen, on the title screen (or will: readied behind the start-up loading screen)
static bool offscreenActive()
{
	const Scene& s = scene();
	return (s.active || s.prepared) && s.offscreen && GetGameMode() == GS_TITLE_SCREEN;
}

uint32_t menuScene_ShadowAtlasSize()
{
	return offscreenActive() ? qualitySettings().atlasSize : 0u;
}

bool menuScene_WantsDof()
{
	return menuScene_WantsBlurSurfaces() && qualitySettings().dof;
}

bool menuScene_WantsHaze()
{
	return menuScene_WantsDetail() && menuScene_ShadowAtlasSize() > 0u && qualitySettings().volumeSteps > 0;
}

bool menuScene_WantsFloorShadow()
{
	return menuScene_WantsBlurSurfaces() && menuScene_ShadowAtlasSize() > 0u;
}

bool menuScene_WantsLensFx()
{
	return menuScene_WantsBlurSurfaces() && qualitySettings().lensEffects;
}

bool menuScene_WantsDetail()
{
	return menuScene_WantsBlurSurfaces() && qualitySettings().contactShading;
}

bool menuScene_WantsAccumulation()
{
	return menuScene_WantsBlurSurfaces() && qualitySettings().settledAccumulation;
}

bool menuScene_WantsAntiAliasing()
{
	return menuScene_WantsBlurSurfaces() && qualitySettings().antiAliasing;
}

bool menuScene_WantsGlossyFloor()
{
	return menuScene_WantsBlurSurfaces() && qualitySettings().glossyFloor && qualitySettings().atlasSize > 0;
}

bool menuScene_WantsBlurSurfaces()
{
	return offscreenActive();
}

bool menuScene_ShouldRedrawThisFrame()
{
	return scene().redrawThisFrame;
}

bool menuScene_Unsupported()
{
	return unsupported || headlessGameMode();
}

void menuScene_SetCommandLineOverride(MENU_BACKGROUND_MODE mode)
{
	commandLineOverride = mode;
}

void menuScene_SetTimingsOverride(bool enabled)
{
	timingsOverride = enabled;
}

void menuScene_SetTimingsFrameOnlyOverride(bool enabled)
{
	timingsFrameOnly = enabled;
	if (enabled)
	{
		timingsOverride = true;
	}
}

void menuScene_SetQualityOverride(MENU_SCENE_QUALITY quality)
{
	qualityOverride = quality;
}

void menuScene_SetCapture(double stopAt, uint32_t seed, double stepSeconds, double behindFrom, double behindTo)
{
	capture.enabled = true;
	capture.stopAt = stopAt;
	capture.seed = seed;
	capture.step = stepSeconds;
	capture.behindFrom = behindFrom;
	capture.behindTo = behindTo;
	capture.clock = 0.0;
	capture.frozen = false;
}

MENU_SCENE_QUALITY menuScene_EffectiveQuality()
{
	return effectiveQuality();
}

MENU_BACKGROUND_MODE menuScene_EffectiveMode()
{
	return effectiveMode();
}

/// The title render graph's surfaces the studio draws with
static StudioSurfaces titleSurfaces()
{
	StudioSurfaces surfaces;
	surfaces.atlasState = &scene().atlasState;
	auto& ctx = gfx_api::context::get();
	surfaces.shadowAtlas = ctx.getPipelineSurface(gfx_api::PipelineSurfaceId::MenuShadowAtlas);
	const auto dims = ctx.getPipelineSurfaceDimensions(gfx_api::PipelineSurfaceId::MenuShadowAtlas);
	if (surfaces.shadowAtlas != nullptr && dims.has_value())
	{
		surfaces.shadowAtlasWidth = dims->first;
		surfaces.shadowAtlasHeight = dims->second;
	}
	else
	{
		surfaces.shadowAtlas = nullptr;
	}
	// (and the sky-visibility maps, in a target of their own)
	if (surfaces.shadowAtlas != nullptr)
	{
		gfx_api::abstract_texture* dome = ctx.getPipelineSurface(gfx_api::PipelineSurfaceId::MenuShadowDome);
		const auto domeDims = ctx.getPipelineSurfaceDimensions(gfx_api::PipelineSurfaceId::MenuShadowDome);
		if (dome != nullptr && domeDims.has_value())
		{
			surfaces.shadowDome = dome;
			surfaces.shadowDomeWidth = domeDims->first;
			surfaces.shadowDomeHeight = domeDims->second;
		}
		else
		{
			surfaces.shadowAtlas = nullptr;
		}
	}
	// The glossy floor's reflection and its blur (when the graph has them: the pass exists only then)
	if (gfx_api::context::get().storedSceneEffectSurfaces().menuReflection)
	{
		const gfx_api::PipelineSurfaceId ids[2] = {gfx_api::PipelineSurfaceId::MenuReflection,
			gfx_api::PipelineSurfaceId::MenuReflectionBlur};
		for (size_t i = 0; i < 2; ++i)
		{
			gfx_api::abstract_texture* texture = ctx.getPipelineSurface(ids[i]);
			const auto used = ctx.usedPipelineSurfaceExtent(ids[i]);
			const auto size = ctx.getRenderTargetDimensions(texture);
			if (texture == nullptr || !size.has_value() || used.first == 0 || used.second == 0)
			{
				surfaces.reflection = {nullptr, nullptr};
				break;
			}
			const float w = static_cast<float>(std::max<uint32_t>(size->first, 1));
			const float h = static_cast<float>(std::max<uint32_t>(size->second, 1));
			surfaces.reflection[i] = texture;
			surfaces.reflectionUv[i] = glm::vec4(used.first / w, used.second / h, (used.first - 0.5f) / w, (used.second - 0.5f) / h);
		}
	}
	// The beam's haze at half resolution (as the graph has it: with the detail pass and the shadow atlas)
	const auto& stored = ctx.storedSceneEffectSurfaces();
	surfaces.hazePass = stored.menuHaze && stored.menuDetail && menuScene_WantsShadowPass() && !ctx.isSceneMSAAEnabled()
		&& ctx.getPipelineSurface(gfx_api::PipelineSurfaceId::MenuHazeColor) != nullptr;
	// The floor's shadows at half resolution (as the graph has them: with the shadow atlas)
	if (stored.menuFloorShadow && menuScene_WantsShadowPass())
	{
		gfx_api::abstract_texture* texture = ctx.getPipelineSurface(gfx_api::PipelineSurfaceId::MenuFloorShadowColor);
		const auto used = ctx.usedPipelineSurfaceExtent(gfx_api::PipelineSurfaceId::MenuFloorShadowColor);
		const auto size = ctx.getRenderTargetDimensions(texture);
		if (texture != nullptr && size.has_value() && used.first > 0 && used.second > 0)
		{
			const float w = static_cast<float>(std::max<uint32_t>(size->first, 1));
			const float h = static_cast<float>(std::max<uint32_t>(size->second, 1));
			surfaces.floorShadow = texture;
			surfaces.floorShadowUv = glm::vec4(used.first / w, used.second / h, (used.first - 0.5f) / w, (used.second - 0.5f) / h);
		}
	}
	return surfaces;
}

bool menuScene_DrawsThisFrame()
{
	Scene& s = scene();
	if (s.offscreen && heldSurfaceSignature() != s.heldSurfaces)
	{
		// The surfaces were reallocated after the update (ex. by the Render Resolution or quality option) and hold nothing:
		// draw whatever the update decided, and start any accumulation over
		s.redrawThisFrame = true;
		s.accum.held = false;
		s.accum.index = -1;
		s.accum.count = 0;
		s.frame.accumWeight = 1.f;
		s.heldSurfaces = heldSurfaceSignature();
	}
	return s.redrawThisFrame;
}

void menuScene_RecordHaze(const gfx_api::RenderPassContext& passCtx)
{
	const Scene& s = scene();
	if (!menuScene_IsActive() || !menuScene_DrawsThisFrame())
	{
		// The scene skipped this frame: keep the last output
		return;
	}
	studioDrawHaze(s.frame, titleSurfaces(), passCtx);
}

void menuScene_RecordFloorShadow(const gfx_api::RenderPassContext& passCtx)
{
	const Scene& s = scene();
	if (!menuScene_IsActive() || !menuScene_DrawsThisFrame())
	{
		// The scene skipped this frame: keep the last output
		return;
	}
	studioDrawFloorShadow(s.frame, titleSurfaces(), passCtx);
}

void menuScene_RecordReflection(const gfx_api::RenderPassContext&)
{
	const Scene& s = scene();
	if (!menuScene_IsActive() || !menuScene_DrawsThisFrame())
	{
		return;
	}
	studioDrawReflection(s.frame, titleSurfaces());
}

static void drawScene(bool directToSwapchain)
{
	Scene& s = scene();
	// (Direct: no shadow atlas)
	const StudioDrawResult result = studioDrawScene(s.frame, directToSwapchain ? StudioSurfaces() : titleSurfaces(), directToSwapchain);
	if (result.pipelinesBroken)
	{
		s.pipelinesBroken = true;
	}
}

void menuScene_RecordDirect()
{
	if (!menuScene_IsActive() || scene().offscreen)
	{
		return;
	}
	if (display3d_ensureScreenTriangleVBO() == nullptr)
	{
		return;
	}
	drawScene(true);
}

void menuScene_RecordShadow()
{
	const Scene& s = scene();
	if (!menuScene_IsActive() || !menuScene_DrawsThisFrame())
	{
		return;
	}
	studioDrawShadowAtlas(s.frame, titleSurfaces(), ShadowAtlasPart::Key);
}

void menuScene_RecordShadowDome()
{
	const Scene& s = scene();
	if (!menuScene_IsActive() || !menuScene_DrawsThisFrame())
	{
		return;
	}
	studioDrawShadowAtlas(s.frame, titleSurfaces(), ShadowAtlasPart::Dome);
}

void menuScene_RecordScene()
{
	Scene& s = scene();
	if (!menuScene_IsActive() || !menuScene_DrawsThisFrame())
	{
		// Throttled: the scene color keeps the last frame
		return;
	}
	drawScene(false);
	s.lastSceneDraw = s.time;
}

void menuScene_RecordOverlay()
{
	if (menuScene_IsActive())
	{
		overlayRender();
		if (timingsOverride || war_getMenuSceneTimings())
		{
			timingsRender();
		}
	}
}

void menuScene_MarkUnsupported()
{
	unsupported = true;
	releaseScene();
}
