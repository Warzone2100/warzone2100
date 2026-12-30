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
/** @file
 *  Definitions for the structures.
 */

#ifndef __INCLUDED_SRC_STRUCTURE_H__
#define __INCLUDED_SRC_STRUCTURE_H__

#include "lib/framework/string_ext.h"
#include "lib/framework/wzconfig.h"

#include "objectdef.h"
#include "structuredef.h"
#include "visibility.h"
#include "baseobject.h"

#include <nonstd/optional.hpp>

// how long to wait between CALL_STRUCT_ATTACKED's - plus how long to flash on radar for
#define ATTACK_CB_PAUSE		5000

/// Extra z padding for assembly points
#define ASSEMBLY_POINT_Z_PADDING 10

#define	STRUCTURE_DAMAGE_SCALING	400

//production loop max
#define INFINITE_PRODUCTION	 9//10

/*This should correspond to the structLimits! */
#define	MAX_FACTORY			5
/// Upper bound on factory numbers
#define MAX_FACTORY_NUMBER	256

//used to flag when the Factory is ready to start building
#define ACTION_START_TIME	0

struct GameWorld;
struct ImpactContext;
struct WorldMapState;
struct WorldObjectState;

extern std::vector<ProductionRun> asProductionRun[NUM_FACTORY_TYPES];

//Value is stored for easy access to this structure stat
extern UDWORD	factoryModuleStat;
extern UDWORD	powerModuleStat;
extern UDWORD	researchModuleStat;

// the structure that was last hit
extern STRUCTURE	*psLastStructHit;

//stores which player the production list has been set up for
extern SBYTE         productionPlayer;

//holder for all StructureStats
extern STRUCTURE_STATS		*asStructureStats;
extern UDWORD				numStructureStats;

//used to hold the modifiers cross refd by weapon effect and structureStrength
extern STRUCTSTRENGTH_MODIFIER		asStructStrengthModifier[WE_NUMEFFECTS][NUM_STRUCT_STRENGTH];

void handleAbandonedStructures();

int getMaxDroids(UDWORD player);
int getMaxCommanders(UDWORD player);
int getMaxConstructors(UDWORD player);
void setMaxDroids(UDWORD player, int value);
void setMaxCommanders(UDWORD player, int value);
void setMaxConstructors(UDWORD player, int value);

bool structureExists(const WorldObjectState& objState, int player, STRUCTURE_TYPE type, bool built);

bool IsPlayerDroidLimitReached(int player);

int getStructureDamageBaseExperienceLevel();

bool loadStructureStats(WzConfig &ini);
/*Load the Structure Strength Modifiers from the file exported from Access*/
bool loadStructureStrengthModifiers(WzConfig &ini);

bool structureStatsShutDown();

int requestOpenGate(STRUCTURE *psStructure);
int gateCurrentOpenHeight(const STRUCTURE *psStructure, uint32_t time, int minimumStub);  ///< Returns how far open the gate is, or 0 if the structure is not a gate.

int32_t structureDamage(GameWorld& world, STRUCTURE *psStructure, PROJECTILE *psProjectile, unsigned damage, WEAPON_CLASS weaponClass, WEAPON_SUBCLASS weaponSubClass, unsigned impactTime, bool isDamagePerSecond, int minDamage, bool empRadiusHit);
void structureBuild(GameWorld& world, STRUCTURE *psStructure, DROID *psDroid, int buildPoints, int buildRate = 1);
void structureDemolish(GameWorld& world, STRUCTURE *psStructure, DROID *psDroid, int buildPoints);
void structureRepair(STRUCTURE *psStruct, DROID *psDroid, int buildRate);
/* Set the type of droid for a factory to build */
bool structSetManufacture(STRUCTURE *psStruct, DROID_TEMPLATE *psTempl, QUEUE_MODE mode);
uint32_t structureBuildPointsToCompletion(const STRUCTURE & structure);
float structureCompletionProgress(const STRUCTURE & structure);  ///< For display only (not for the synchronized game state)

//builds a specified structure at a given location
STRUCTURE *buildStructure(GameWorld& world, STRUCTURE_STATS *pStructureType, UDWORD x, UDWORD y, UDWORD player, bool FromSave);
/// ignoreLimits: restore a structure that exists in a save even if it puts its owner over the structure limit
/// (structures taken over by electronic warfare or gifted are not limit-checked, so a game can be over it).
STRUCTURE *buildStructureDir(GameWorld& world, STRUCTURE_STATS *pStructureType, UDWORD x, UDWORD y, uint16_t direction, UDWORD player, bool FromSave, uint32_t id, bool forceWallOrientation = false, bool deferWallRemoval = false, bool ignoreLimits = false);
STRUCTURE *buildStructureDir(GameWorld& world, STRUCTURE_STATS *pStructureType, UDWORD x, UDWORD y, uint16_t direction, UDWORD player, bool FromSave);
/// Create a blueprint structure, with just enough information to render it
/// IMPORTANT: Do not save the reference to this instance anywhere, since it's
/// not heap-allocated and thus doesn't have a stable address!
nonstd::optional<STRUCTURE> buildBlueprint(WorldMapState& mapState, STRUCTURE_STATS const *psStats, Vector3i xy, uint16_t direction, unsigned moduleIndex, STRUCT_STATES state, uint8_t ownerPlayer);
/* The main update routine for all Structures */
void structureUpdate(STRUCTURE *psBuilding, GameWorld& world);

/* Remove a structure and free it's memory */
/// `kill`, when given, says which way and how hard the killing hit throws the structure's debris
bool destroyStruct(STRUCTURE *psDel, unsigned impactTime, GameWorld& world, const ImpactContext *kill = nullptr);

// remove a structure from a game without any visible effects
// bDestroy = true if the object is to be destroyed
// (for example used to change the type of wall at a location)
bool removeStruct(STRUCTURE *psDel, bool bDestroy, GameWorld& world);

//fills the list with Structures that can be built
std::vector<STRUCTURE_STATS *> fillStructureList(const WorldObjectState& objState, UDWORD selectedPlayer, UDWORD limit, bool showFavorites);

/// Checks if the two structures would be too close to build together.
bool isBlueprintTooClose(STRUCTURE_STATS const *stats1, Vector2i pos1, uint16_t dir1, STRUCTURE_STATS const *stats2, Vector2i pos2, uint16_t dir2);

/// Checks that the location is valid to build on.
/// pos in world coords
bool validLocation(GameWorld& world, BASE_STATS *psStats, Vector2i pos, uint16_t direction, unsigned player, bool bCheckBuildQueue);

bool isWall(STRUCTURE_TYPE type);                                    ///< Structure is a wall. Not completely sure it handles all cases.
bool isBuildableOnWalls(STRUCTURE_TYPE type);                        ///< Structure can be built on walls. Not completely sure it handles all cases.

void alignStructure(STRUCTURE *psBuilding, WorldMapState& mapState);

/* set the current number of structures of each type built */
void setCurrentStructQuantity(const WorldObjectState& objState, bool displayError);
/* get a stat inc based on the name */
int32_t getStructStatFromName(const WzString &name);
/*sets the point new droids go to - x/y in world coords for a Factory*/
void setAssemblyPoint(GameWorld& world, FLAG_POSITION *psAssemblyPoint, UDWORD x, UDWORD y, UDWORD player, bool bCheck);

/*initialises the flag before a new data set is loaded up*/
void initFactoryNumFlag();

//called at start of missions
void resetFactoryNumFlag(const WorldObjectState& objState);

/* get demolish stat */
STRUCTURE_STATS *structGetDemolishStat();

/*find a location near to the factory to start the droid of*/
bool placeDroid(STRUCTURE *psStructure, const DROID_TEMPLATE * psTempl, UDWORD *droidX, UDWORD *droidY);

//Set the factory secondary orders to a droid
void setFactorySecondaryState(DROID *psDroid, STRUCTURE *psStructure);

/* is this a lassat structure? */
static inline bool isLasSat(STRUCTURE_STATS *pStructureType)
{
	ASSERT_OR_RETURN(false, pStructureType != nullptr, "LasSat is invalid?");

	return (pStructureType->psWeapStat[0]
	        && pStructureType->psWeapStat[0]->weaponSubClass == WSC_LAS_SAT);
}

/*sets the flag to indicate a SatUplink Exists - so draw everything!*/
void setSatUplinkExists(bool state, UDWORD player);

/*returns the status of the flag*/
bool getSatUplinkExists(UDWORD player);

/*sets the flag to indicate a Las Sat Exists - ONLY EVER WANT ONE*/
void setLasSatExists(bool state, UDWORD player);

/* added int weapon_slot to fix the alway slot 0 hack */
bool calcStructureMuzzleLocation(const STRUCTURE *psStructure, Vector3i *muzzle, int weapon_slot);
bool calcStructureMuzzleBaseLocation(const STRUCTURE *psStructure, Vector3i *muzzle, int weapon_slot);

/*this is called whenever a structure has finished building*/
void buildingComplete(STRUCTURE *psBuilding, GameWorld& world);

/// Take a structure off the map tiles it occupies (tile object pointers and blocking flags), as its removal does.
void removeStructFromMap(STRUCTURE *psStruct, WorldMapState& mapState);

// Reapply a gate's tile blocking bits to match its restored SAS_* animation state (GameState restore).
void structureApplyGateStateBlocking(STRUCTURE *psStructure, WorldMapState& mapState);

/// Whether a rearm pad's tiles are set blocking (from its last update that had a VTOL to rearm,
/// until its next update).
bool structureRearmPadBlocking(const STRUCTURE *psStructure, const WorldMapState& mapState);
/// Set a rearm pad's tiles blocking (GameState restore, and a pad given to another player).
void structureApplyRearmPadBlocking(STRUCTURE *psStructure, WorldMapState& mapState);

// these functions are used in game.c inplace of  building complete
void checkForResExtractors(STRUCTURE *psPowerGen, WorldObjectState& objState);
void checkForPowerGen(STRUCTURE *psPowerGen, WorldObjectState& objState);

uint16_t countPlayerUnusedDerricks(const WorldObjectState& objState);

// Set the command droid that factory production should go to struct _command_droid;
void assignFactoryCommandDroid(STRUCTURE *psStruct, struct DROID *psCommander, QUEUE_MODE clearMode = ModeImmediate);

// remove all factories from a command droid
void clearCommandDroidFactory(DROID *psDroid);

/*for a given structure, return a pointer to its module stat */
STRUCTURE_STATS *getModuleStat(const STRUCTURE *psStruct);

/*called when a Res extractor is destroyed or runs out of power or is disconnected
adjusts the owning Power Gen so that it can link to a different Res Extractor if one
is available*/
void releaseResExtractor(STRUCTURE *psRelease, WorldObjectState& objState);

/*called when a Power Gen is destroyed or is disconnected
adjusts the associated Res Extractors so that they can link to different Power
Gens if any are available*/
void releasePowerGen(STRUCTURE *psRelease, WorldObjectState& objState);

//print some info at the top of the screen dependent on the structure
void printStructureInfo(STRUCTURE *psStructure);

/*Checks the template type against the factory type - returns false
if not a good combination!*/
bool validTemplateForFactory(const DROID_TEMPLATE *psTemplate, STRUCTURE *psFactory, bool complain);

/*calculates the damage caused to the resistance levels of structures*/
bool electronicDamage(BASE_OBJECT *psTarget, BASE_OBJECT *psAttacker, UDWORD damage, UBYTE attackPlayer, bool tpCapture);

/* EW works differently in multiplayer mode compared with single player.*/
bool validStructResistance(const STRUCTURE *psStruct);

/*checks to see if a specific structure type exists -as opposed to a structure
stat type*/
bool checkSpecificStructExists(const WorldObjectState& objState, UDWORD structInc, UDWORD player);

int32_t getStructureDamage(const STRUCTURE *psStructure);

unsigned structureBodyBuilt(const STRUCTURE *psStruct);  ///< Returns the maximum body points of a structure with the current number of build points.
UDWORD structureResistance(const STRUCTURE_STATS *psStats, UBYTE player);

void hqReward(GameWorld& world, UBYTE losingPlayer, UBYTE rewardPlayer);

// Is a flag a factory delivery point?
bool FlagIsFactory(const FLAG_POSITION *psCurrFlag);

// Find a factories corresonding delivery point.
FLAG_POSITION *FindFactoryDelivery(const STRUCTURE *Struct);

//Find the factory associated with the delivery point - returns NULL if none exist
STRUCTURE *findDeliveryFactory(FLAG_POSITION *psDelPoint);

/*this is called when a factory produces a droid. The Template returned is the next
one to build - if any*/
DROID_TEMPLATE *factoryProdUpdate(STRUCTURE *psStructure, DROID_TEMPLATE *psTemplate);

//increment the production run for this type
void factoryProdAdjust(STRUCTURE *psStructure, DROID_TEMPLATE *psTemplate, bool add);

//returns the quantity of a specific template in the production list
ProductionRunEntry getProduction(STRUCTURE *psStructure, DROID_TEMPLATE *psTemplate);

//check that delivery points haven't been put down in invalid location
void checkDeliveryPoints(GameWorld& world, UDWORD version);

//adjust the loop quantity for this factory
void factoryLoopAdjust(STRUCTURE *psStruct, bool add);

/*cancels the production run for the factory and returns any power that was
accrued but not used*/
void cancelProduction(STRUCTURE *psBuilding, QUEUE_MODE mode, bool mayClearProductionRun = true);

/*set a factory's production run to hold*/
void holdProduction(STRUCTURE *psBuilding, QUEUE_MODE mode);

/*release a factory's production run from hold*/
void releaseProduction(STRUCTURE *psBuilding, QUEUE_MODE mode);

/// Does the next item in the production list.
void doNextProduction(STRUCTURE *psStructure, DROID_TEMPLATE *current, QUEUE_MODE mode);

// Count number of factories assignable to a command droid.
UWORD countAssignableFactories(UBYTE player, UWORD FactoryType);

/*Used for determining how much of the structure to draw as being built or demolished*/
float structHeightScale(const STRUCTURE *psStruct);

/*compares the structure sensor type with the droid weapon type to see if the
FIRE_SUPPORT order can be assigned*/
bool structSensorDroidWeapon(const STRUCTURE *psStruct, const DROID *psDroid);

/*checks if the structure has a Counter Battery sensor attached - returns
true if it has*/
bool structCBSensor(const STRUCTURE *psStruct);
/*checks if the structure has a Standard Turret sensor attached - returns
true if it has*/
bool structStandardSensor(const STRUCTURE *psStruct);

/*checks if the structure has a VTOL Intercept sensor attached - returns
true if it has*/
bool structVTOLSensor(const STRUCTURE *psStruct);

/*checks if the structure has a VTOL Counter Battery sensor attached - returns
true if it has*/
bool structVTOLCBSensor(const STRUCTURE *psStruct);

// return the nearest rearm pad
// psTarget can be NULL
STRUCTURE *findNearestReArmPad(DROID *psDroid, STRUCTURE *psTarget, bool bClear);

// check whether a rearm pad is clear
bool clearRearmPad(const STRUCTURE *psStruct);

// clear a rearm pad for a vtol to land on it
void ensureRearmPadClear(STRUCTURE *psStruct, DROID *psDroid);

// return whether a rearm pad has a vtol on it
bool vtolOnRearmPad(const STRUCTURE *psStruct, const DROID *psDroid);

// give a structure from one player to another - used in Electronic Warfare
STRUCTURE *giftSingleStructure(STRUCTURE *psStructure, UBYTE attackPlayer, bool electronic_warfare = true, bool grantReward = true);

/*Initialise the production list and set up the production player*/
void changeProductionPlayer(UBYTE player);

// La!
bool IsStatExpansionModule(const STRUCTURE_STATS *psStats);

/// is this a blueprint and not a real structure?
bool isBlueprint(const BASE_OBJECT *psObject);

/*returns the power cost to build this structure, or to add its next module */
UDWORD structPowerToBuildOrAddNextModule(const STRUCTURE *psStruct);

// check whether a factory of a certain number and type exists
bool checkFactoryExists(UDWORD player, UDWORD factoryType, UDWORD inc);

/*checks the structure passed in is a Las Sat structure which is currently
selected - returns true if valid*/
bool lasSatStructSelected(const STRUCTURE *psStruct);

void cbNewDroid(STRUCTURE *psFactory, DROID *psDroid);

StructureBounds getStructureBounds(const STRUCTURE *object);
StructureBounds getStructureBounds(const STRUCTURE_STATS *stats, Vector2i pos, uint16_t direction);
/// Whether any part of the structure is within TOO_NEAR_EDGE tiles of the map edge
bool structureTooNearEdge(const StructureBounds &b, int mapWidth, int mapHeight);

bool canStructureHaveAModuleAdded(const STRUCTURE* const structure);

static inline int structSensorRange(const STRUCTURE *psObj)
{
	return objSensorRange((const BASE_OBJECT *)psObj);
}

static inline int structJammerPower(const STRUCTURE *psObj)
{
	return objJammerPower((const BASE_OBJECT *)psObj);
}

static inline Rotation structureGetInterpolatedWeaponRotation(const STRUCTURE *psStructure, int weaponSlot, uint32_t time)
{
	return interpolateRot(psStructure->asWeaps[weaponSlot].prevRot, psStructure->asWeaps[weaponSlot].rot, psStructure->prevTime, psStructure->time, time);
}

void gridNoteTargeting(const BASE_OBJECT *psObj);  // mapgrid.h

#define setStructureTarget(_psBuilding, _psNewTarget, _idx, _targetOrigin) _setStructureTarget(_psBuilding, _psNewTarget, _idx, _targetOrigin, __LINE__, __FUNCTION__)
static inline void _setStructureTarget(STRUCTURE *psBuilding, BASE_OBJECT *psNewTarget, UWORD idx, TARGET_ORIGIN targetOrigin, int line, const char *func)
{
	ASSERT_OR_RETURN(, idx < MAX_WEAPONS, "Bad index");
	ASSERT_OR_RETURN(, psNewTarget == nullptr || !psNewTarget->died, "setStructureTarget set dead target");
	psBuilding->psTarget[idx] = psNewTarget;
	psBuilding->asWeaps[idx].origin = targetOrigin;
	if (idx == 0 && psNewTarget != nullptr)
	{
		gridNoteTargeting(psBuilding);
	}
#ifdef DEBUG
	psBuilding->targetLine[idx] = line;
	sstrcpy(psBuilding->targetFunc[idx], func);
#else
	// Prevent warnings about unused parameters
	(void)line;
	(void)func;
#endif
}

// Functions for the GUI to know what's pending, before it's synchronised.
template<typename Functionality, typename Subject>
static inline void setStatusPendingStart(Functionality &functionality, Subject *subject)
{
	functionality.psSubjectPending = subject;
	functionality.statusPending = FACTORY_START_PENDING;
	++functionality.pendingCount;
}

template<typename Functionality>
static inline void setStatusPendingCancel(Functionality &functionality)
{
	functionality.psSubjectPending = nullptr;
	functionality.statusPending = FACTORY_CANCEL_PENDING;
	++functionality.pendingCount;
}

template<typename Functionality>
static inline void setStatusPendingHold(Functionality &functionality)
{
	if (functionality.psSubjectPending == nullptr)
	{
		functionality.psSubjectPending = functionality.psSubject;
	}
	functionality.statusPending = FACTORY_HOLD_PENDING;
	++functionality.pendingCount;
}

template<typename Functionality>
static inline void setStatusPendingRelease(Functionality &functionality)
{
	if (functionality.psSubjectPending == nullptr && functionality.statusPending != FACTORY_CANCEL_PENDING)
	{
		functionality.psSubjectPending = functionality.psSubject;
	}
	if (functionality.psSubjectPending != nullptr)
	{
		functionality.statusPending = FACTORY_START_PENDING;
	}
	++functionality.pendingCount;
}

template<typename Functionality>
static inline void popStatusPending(Functionality &functionality)
{
	if (functionality.pendingCount == 0)
	{
		++functionality.pendingCount;
	}
	if (--functionality.pendingCount == 0)
	{
		// Subject is now synchronised, remove pending.
		functionality.psSubjectPending = nullptr;
		functionality.statusPending = FACTORY_NOTHING_PENDING;
	}
}

void checkStructure(const STRUCTURE *psStructure, const char *const location_description, const char *function, const int recurse);

#define CHECK_STRUCTURE(object) checkStructure((object), AT_MACRO, __FUNCTION__, max_check_object_recursion)

void structureInitVars();
void initStructLimits();

#define syncDebugStructure(psStruct, ch) _syncDebugStructure(__FUNCTION__, psStruct, ch)
void _syncDebugStructure(const char *function, STRUCTURE const *psStruct, char ch);


// True iff object is a structure.
static inline bool isStructure(SIMPLE_OBJECT const *psObject)
{
	return psObject != nullptr && psObject->type == OBJ_STRUCTURE;
}
// Returns STRUCTURE * if structure or NULL if not.
static inline STRUCTURE *castStructure(SIMPLE_OBJECT *psObject)
{
	return isStructure(psObject) ? (STRUCTURE *)psObject : (STRUCTURE *)nullptr;
}
// Returns STRUCTURE const * if structure or NULL if not.
static inline STRUCTURE const *castStructure(SIMPLE_OBJECT const *psObject)
{
	return isStructure(psObject) ? (STRUCTURE const *)psObject : (STRUCTURE const *)nullptr;
}

static inline int getBuildingResearchPoints(const STRUCTURE *psStruct)
{
	const auto &upgrade = psStruct->pStructureType->upgrade[psStruct->player];
	return upgrade.research + upgrade.moduleResearch * psStruct->capacity;
}

static inline int getBuildingProductionPoints(const STRUCTURE *psStruct)
{
	const auto &upgrade = psStruct->pStructureType->upgrade[psStruct->player];
	return upgrade.production + upgrade.moduleProduction * psStruct->capacity;
}

static inline int getBuildingPowerPoints(const STRUCTURE *psStruct)
{
	const auto &upgrade = psStruct->pStructureType->upgrade[psStruct->player];
	return upgrade.power + upgrade.modulePower * psStruct->capacity;
}

static inline int getBuildingRepairPoints(const STRUCTURE *psStruct)
{
	return psStruct->pStructureType->upgrade[psStruct->player].repair;
}

static inline int getBuildingRearmPoints(const STRUCTURE *psStruct)
{
	return psStruct->pStructureType->upgrade[psStruct->player].rearm;
}

bool loadFavoriteStructsFile(const char* path);
bool writeFavoriteStructsFile(const char* path);

struct LineBuild
{
	Vector2i back() const { return (*this)[count - 1]; }
	Vector2i operator [](int i) const { return begin + i*step; }

	Vector2i begin = {0, 0};
	Vector2i step = {0, 0};
	int count = 0;
};

LineBuild calcLineBuild(Vector2i size, STRUCTURE_TYPE type, Vector2i pos, Vector2i pos2);
LineBuild calcLineBuild(STRUCTURE_STATS const *stats, uint16_t direction, Vector2i pos, Vector2i pos2);

// Split the struct storage into pages containing 256 structs, disable slot reuse
// to guard against memory-related issues when some object pointers won't get
// updated properly, e.g. when transitioning between the base and offworld missions.
using StructContainer = PagedEntityContainer<STRUCTURE, 256, false>;
StructContainer& GlobalStructContainer();

#endif // __INCLUDED_SRC_STRUCTURE_H__
