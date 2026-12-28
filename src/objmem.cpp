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
/*
 * ObjMem.c
 *
 * Object memory management functions.
 *
 */
#include <string.h>

#include "lib/framework/frame.h"
#include "objects.h"
#include "lib/gamelib/gtime.h"
#include "lib/netplay/sync_debug.h"
#include "lib/sound/audio.h"
#include "hci.h"
#include "map.h"
#include "power.h"
#include "objects.h"
#include "mission.h"
#include "structuredef.h"
#include "structure.h"
#include "droid.h"
#include "mapgrid.h"
#include "combat.h"
#include "visibility.h"
#include "qtscript.h"
#include "wzapi.h"
#include "order.h"
#include "wzcrashhandlingproviders.h"
#include "world_object_state.h"
#include "game_world.h"
#include "perfcounters.h"

#include <algorithm>
#include <functional>
#include <vector>

// the initial value for the object ID
#define OBJ_ID_INIT 20000

/* The id number for the next object allocated
 * Each object will have a unique id number irrespective of type
 */
uint32_t                unsynchObjID;
uint32_t                synchObjID;

/* The list of destroyed objects */
DestroyedObjectsList psDestroyedObj;

/* Forward function declarations */
#ifdef DEBUG
static void objListIntegCheck();
#endif


ObjectIdState getObjectIdState()
{
	return ObjectIdState{ synchObjID, unsynchObjID };
}

void setObjectIdState(const ObjectIdState &s)
{
	synchObjID = s.synchObjID;
	unsynchObjID = s.unsynchObjID;
}

/* Initialise the object heaps */
bool objmemInitialise()
{
	// reset the object ID number
	unsynchObjID = OBJ_ID_INIT / 2; // /2 so that object IDs start around OBJ_ID_INIT*8, in case that's important when loading maps.
	synchObjID   = OBJ_ID_INIT * 4; // *4 so that object IDs start around OBJ_ID_INIT*8, in case that's important when loading maps.

	return true;
}

template<typename T>
static void objMemShutdownContainerImpl(T& container)
{
	for (const auto& entity : container)
	{
		// Make sure to get rid of some final references in the sound code to this object first
		audio_RemoveObj(&entity);
	}
	container.clear();
}

/* Release the object heaps */
void objmemShutdown()
{
	objMemShutdownContainerImpl(GlobalDroidContainer());
	objMemShutdownContainerImpl(GlobalStructContainer());
	objMemShutdownContainerImpl(GlobalFeatureContainer());
	wzapi::scriptQueuedObjectRemovals().clear();
}

static const char* objTypeToStr(OBJECT_TYPE type)
{
	switch (type)
	{
		case OBJ_DROID: return "droid";
		case OBJ_STRUCTURE: return "struct";
		case OBJ_FEATURE: return "feat";
		case OBJ_PROJECTILE: return "proj";
		default: return "object";
	}
	return "object";
}

static const char* getObjDebugDescriptiveName(const BASE_OBJECT *psObj)
{
	OBJECT_TYPE type = psObj->type;
	switch (type)
	{
	case OBJ_DROID:
		return droidGetName(((const DROID *)psObj));
	case OBJ_STRUCTURE:
		return getID(((const STRUCTURE *)psObj)->pStructureType);
	case OBJ_FEATURE:
		return getID(((const FEATURE *)psObj)->psStats);
	default:
		break;
	}
	return "n/a";
}

// Check that psVictim is not referred to by any other object in the game. We can dump out some extra data in debug builds that help track down sources of dangling pointer errors.
#ifdef DEBUG
#define BADREF(func, line, obj) "Illegal reference to p%d:%s:%d (%s) from %s line %d in %s[%u] (%s:%d - %s)", (int)psVictim->player, objTypeToStr(psVictim->type), psVictim->id, getObjDebugDescriptiveName(psVictim), func, line, listName, player, objTypeToStr(obj->type), obj->id, getObjDebugDescriptiveName(obj)
#else
#define BADREF(func, line, obj) "Illegal reference to p%d:%s:%d (%s) in %s[%u] (%s:%d - %s)", (int)psVictim->player, objTypeToStr(psVictim->type), psVictim->id, getObjDebugDescriptiveName(psVictim), listName, player, objTypeToStr(obj->type), obj->id, getObjDebugDescriptiveName(obj)
#endif

/// The objects about to be freed, for checkReferences().
class ReferenceVictims
{
public:
	explicit ReferenceVictims(const DestroyedObjectsList &objects)
		: unreferenced(objects.begin(), objects.end())
	{
		std::sort(unreferenced.begin(), unreferenced.end(), std::less<const BASE_OBJECT *>());
	}

	/// The victim that psRef points to, if nothing was found referring to it yet (and psRef isn't psOwner itself).
	BASE_OBJECT *find(const BASE_OBJECT *psRef, const BASE_OBJECT *psOwner) const
	{
		if (psRef == nullptr || psRef == psOwner)
		{
			return nullptr;
		}
		auto it = std::lower_bound(unreferenced.begin(), unreferenced.end(), psRef, std::less<const BASE_OBJECT *>());
		return it != unreferenced.end() && *it == psRef ? *it : nullptr;
	}

	void markReferenced(BASE_OBJECT *psVictim)
	{
		unreferenced.erase(std::lower_bound(unreferenced.begin(), unreferenced.end(), psVictim, std::less<const BASE_OBJECT *>()));
		referenced.push_back(psVictim);
	}

	bool isReferenced(const BASE_OBJECT *psObj) const
	{
		return std::find(referenced.begin(), referenced.end(), psObj) != referenced.end();
	}

private:
	std::vector<BASE_OBJECT *> unreferenced;  ///< Sorted by address.
	std::vector<BASE_OBJECT *> referenced;
};

/// Reports ref if it points to one of victims' objects not yet reported.
#define CHECK_REFERENCE(owner, ref, ...) \
do { \
	if (BASE_OBJECT *psVictim = victims.find(ref, owner)) { \
		victims.markReferenced(psVictim); \
		ASSERT_FAILURE((ref) != psVictim, #ref " != psVictim", AT_MACRO, __FUNCTION__, __VA_ARGS__); \
		crashHandlingProviderCaptureException(__FUNCTION__, #ref " != psVictim", astringf(__VA_ARGS__), false, true); \
	} \
} while (0)

static void _checkStructReferences(ReferenceVictims &victims, const StructureList& psPlayerStructList, unsigned player, const char* listName)
{
	for (const STRUCTURE *psStruct : psPlayerStructList)
	{
		for (unsigned i = 0; i < MAX_WEAPONS; ++i)
		{
			CHECK_REFERENCE(psStruct, psStruct->psTarget[i], BADREF(psStruct->targetFunc[i], psStruct->targetLine[i], psStruct));
		}

		if (psStruct->pFunctionality && psStruct->pStructureType)
		{
			switch (psStruct->pStructureType->type)
			{
				case REF_FACTORY:
				case REF_CYBORG_FACTORY:
				case REF_VTOL_FACTORY:
				{
					FACTORY *psFactory = &psStruct->pFunctionality->factory;
					CHECK_REFERENCE(psStruct, psFactory->psCommander, "Illegal reference to p%d:%s:%" PRIu32 " (%s) in FACTORY.psCommander in %s[%u]", (int)psVictim->player, objTypeToStr(psVictim->type), psVictim->id, getObjDebugDescriptiveName(psVictim), listName, player);
					break;
				}
				case REF_POWER_GEN:
				{
					POWER_GEN *powerGen = &psStruct->pFunctionality->powerGenerator;
					for (int i = 0; i < NUM_POWER_MODULES; ++i)
					{
						CHECK_REFERENCE(psStruct, powerGen->apResExtractors[i], "Illegal reference to p%d:%s:%" PRIu32 " (%s) in POWER_GEN.apResExtractors[%d] in %s[%u]", (int)psVictim->player, objTypeToStr(psVictim->type), psVictim->id, getObjDebugDescriptiveName(psVictim), i, listName, player);
					}
					break;
				}
				case REF_RESOURCE_EXTRACTOR:
				{
					RES_EXTRACTOR *psResExtracter = &psStruct->pFunctionality->resourceExtractor;
					CHECK_REFERENCE(psStruct, psResExtracter->psPowerGen, "Illegal reference to p%d:%s:%" PRIu32 " (%s) in RES_EXTRACTOR.psPowerGen in %s[%u]", (int)psVictim->player, objTypeToStr(psVictim->type), psVictim->id, getObjDebugDescriptiveName(psVictim), listName, player);
					break;
				}
				case REF_REPAIR_FACILITY:
				{
					REPAIR_FACILITY *psRepairFac = &psStruct->pFunctionality->repairFacility;
					CHECK_REFERENCE(psStruct, psRepairFac->psObj, "Illegal reference to p%d:%s:%" PRIu32 " (%s) in REPAIR_FACILITY.psObj in %s[%u] (state=%d) (struct.status: %d)", (int)psVictim->player, objTypeToStr(psVictim->type), psVictim->id, getObjDebugDescriptiveName(psVictim), listName, player, (int)psRepairFac->state, (int)psStruct->status);
					break;
				}
				case REF_REARM_PAD:
				{
					REARM_PAD *psReArmPad = &psStruct->pFunctionality->rearmPad;
					CHECK_REFERENCE(psStruct, psReArmPad->psObj, "Illegal reference to p%d:%s:%" PRIu32 " (%s) in REARM_PAD.psObj in %s[%u] (struct.status: %d)", (int)psVictim->player, objTypeToStr(psVictim->type), psVictim->id, getObjDebugDescriptiveName(psVictim), listName, player, (int)psStruct->status);
					break;
				}
				default:
					break;
			}
		}
	}
}

static void _checkDroidReferences(ReferenceVictims &victims, const DroidList& psPlayerDroidList, unsigned player, const char* listName)
{
	for (const DROID *psDroid : psPlayerDroidList)
	{
		CHECK_REFERENCE(psDroid, psDroid->order.psObj, "Illegal reference to p%d:%s:%d (%s) in order.psObj in %s[%u] (%s:%d - %s) (order.type: %s)", (int)psVictim->player, objTypeToStr(psVictim->type), psVictim->id, getObjDebugDescriptiveName(psVictim), listName, player, objTypeToStr(psDroid->type), psDroid->id, getObjDebugDescriptiveName(psDroid), getDroidOrderName(psDroid->order.type));

		CHECK_REFERENCE(psDroid, psDroid->psBaseStruct, "Illegal reference to p%d:%s:%d (%s) in psBaseStruct in %s[%u] (%s:%d - %s)", (int)psVictim->player, objTypeToStr(psVictim->type), psVictim->id, getObjDebugDescriptiveName(psVictim), listName, player, objTypeToStr(psDroid->type), psDroid->id, getObjDebugDescriptiveName(psDroid));

		for (unsigned i = 0; i < MAX_WEAPONS; ++i)
		{
			CHECK_REFERENCE(psDroid, psDroid->psActionTarget[i], BADREF(psDroid->actionTargetFunc[i], psDroid->actionTargetLine[i], psDroid));
		}

		for (size_t i = 0; i < psDroid->asOrderList.size(); ++i)
		{
			const DROID_ORDER_DATA &queued = psDroid->asOrderList[i];
			CHECK_REFERENCE(psDroid, queued.psObj, "Illegal reference to p%d:%s:%d (%s) in asOrderList[%zu] in %s[%u] (%s:%d - %s) (order.type: %s)", (int)psVictim->player, objTypeToStr(psVictim->type), psVictim->id, getObjDebugDescriptiveName(psVictim), i, listName, player, objTypeToStr(psDroid->type), psDroid->id, getObjDebugDescriptiveName(psDroid), getDroidOrderName(queued.type));
		}
	}
}

#define checkPlrStructReferences(victims, psPerPlayerStructLists) \
	_checkStructReferences(victims, psPerPlayerStructLists[plr], plr, #psPerPlayerStructLists)

#define checkPlrDroidReferences(victims, psPerPlayerDroidLists) \
	_checkDroidReferences(victims, psPerPlayerDroidLists[plr], plr, #psPerPlayerDroidLists)

/// Reports each of victims' objects that something still refers to (at the first reference found).
static void checkReferences(ReferenceVictims &victims)
{
	WZ_PERF_SCOPE(T_checkReferences);
	for (unsigned plr = 0; plr < MAX_PLAYERS; ++plr)
	{
		checkPlrStructReferences(victims, gameWorld.objects.structures);
		checkPlrStructReferences(victims, mission.gameWorld.objects.structures);

		checkPlrDroidReferences(victims, gameWorld.objects.droids);
		checkPlrDroidReferences(victims, mission.gameWorld.objects.droids);
		checkPlrDroidReferences(victims, apsLimboDroids);
	}
}

static void prepareToFree(BASE_OBJECT *psObj)
{
	gridMarkDirty();  // The grid may still point to it
	switch (psObj->type)
	{
	case OBJ_DROID:
		debug(LOG_MEMORY, "freeing droid at %p", static_cast<void *>(psObj));
		break;

	case OBJ_STRUCTURE:
		debug(LOG_MEMORY, "freeing structure at %p", static_cast<void *>(psObj));
		break;

	case OBJ_FEATURE:
		debug(LOG_MEMORY, "freeing feature at %p", static_cast<void *>(psObj));
		break;

	default:
		ASSERT(!"unknown object type", "unknown object type in destroyed list at 0x%p", static_cast<void *>(psObj));
	}

	// Make sure to get rid of some final references in the sound code to this object first
	audio_RemoveObj(psObj);

	wzapi::scriptForgetQueuedObjectRemoval(psObj);
}

static bool freeObject(BASE_OBJECT *psObj)
{
	if (psObj->type == OBJ_DROID)
	{
		// Droids are managed by a separate droid container.
		auto& droidContainer = GlobalDroidContainer();
		auto it = droidContainer.find(*static_cast<DROID*>(psObj));
		ASSERT_OR_RETURN(false, it != droidContainer.end(), "Droid not found in the global container!");
		const bool erased = droidContainer.erase(it);
		ASSERT_OR_RETURN(false, erased, "Droid was already freed!");
	}
	else if (psObj->type == OBJ_STRUCTURE)
	{
		// Structs are managed by a separate struct container.
		auto& structContainer = GlobalStructContainer();
		auto it = structContainer.find(*static_cast<STRUCTURE*>(psObj));
		ASSERT_OR_RETURN(false, it != structContainer.end(), "Structure not found in the global container!");
		const bool erased = structContainer.erase(it);
		ASSERT_OR_RETURN(false, erased, "Structure was already freed!");
	}
	else if (psObj->type == OBJ_FEATURE)
	{
		// Features are managed by a separate feature container.
		auto& featureContainer = GlobalFeatureContainer();
		auto it = featureContainer.find(*static_cast<FEATURE*>(psObj));
		ASSERT_OR_RETURN(false, it != featureContainer.end(), "Feature not found in the global container!");
		const bool erased = featureContainer.erase(it);
		ASSERT_OR_RETURN(false, erased, "Feature was already freed!");
	}
	else
	{
		delete psObj;
	}
	debug(LOG_MEMORY, "BASE_OBJECT* is freed.");
	return true;
}

/* Remove an object from the destroyed list, finally freeing its memory
 * Hopefully by this time, no pointers still refer to it! */
bool objmemDestroy(BASE_OBJECT *psObj, bool checkRefs)
{
	prepareToFree(psObj);
	if (checkRefs)
	{
		ReferenceVictims victims(DestroyedObjectsList{psObj});
		checkReferences(victims);
		if (victims.isReferenced(psObj))
		{
			return false;
		}
	}
	return freeObject(psObj);
}

void objmemDestroyObjects(const DestroyedObjectsList &objects)
{
	if (objects.empty())
	{
		return;
	}
	for (BASE_OBJECT *psObj : objects)
	{
		prepareToFree(psObj);
	}
	ReferenceVictims victims(objects);
	checkReferences(victims);
	for (BASE_OBJECT *psObj : objects)
	{
		if (!victims.isReferenced(psObj))
		{
			freeObject(psObj);
		}
	}
}

/* General housekeeping for the object system */
void objmemUpdate()
{
	WZ_PERF_SCOPE(T_objmemUpdate);
#ifdef DEBUG
	// do a general validity check first
	objListIntegCheck();
#endif

	// Remove tile visibility for objects killed this tick, each against its own world's map
	//
	// This is done here (rather than in the object destructor) so that the correct map is used
	// even for the inactive (offworld / home-base) world
	flushPendingVisRemoval(gameWorld);
	flushPendingVisRemoval(mission.gameWorld);

	/* Go through the destroyed objects list looking for objects that
	   were destroyed before this turn */

	/* First remove the objects from the start of the list */
	DestroyedObjectsList expired;
	DestroyedObjectsList::iterator it = psDestroyedObj.begin();
	while (it != psDestroyedObj.end())
	{
		if ((*it)->died <= gameTime - deltaGameTime)
		{
			expired.splice(expired.end(), psDestroyedObj, it++);
		}
		else
		{
			// do the object died callback
			triggerEventDestroyed(*it++);
		}
	}
	objmemDestroyObjects(expired);
}

uint32_t deathTimeNow()
{
	return gameTime;
}

uint32_t deathTimeInTick()
{
	return gameTime - deltaGameTime + 1;
}

void objmemFreeAllDestroyed()
{
	flushPendingVisRemoval(gameWorld);
	flushPendingVisRemoval(mission.gameWorld);
	objmemDestroyObjects(psDestroyedObj);
	psDestroyedObj.clear();
}

uint32_t generateNewObjectId()
{
	// Generate even ID for unsynchronized objects. This is needed for debug objects, templates and other border lines cases that should preferably be removed one day.
	return unsynchObjID++*MAX_PLAYERS * 2 + selectedPlayer * 2; // Was taken from createObject, where 'player' was used instead of 'selectedPlayer'. Hope there are no stupid hacks that try to recover 'player' from the last 3 bits.
}

uint32_t generateSynchronisedObjectId()
{
	// Generate odd ID for synchronized objects
	uint32_t ret = synchObjID++ * 2 + 1;
	syncDebug("New objectId = %u", ret);
	return ret;
}

/* Add the object to its list
 * \param list is a pointer to the object list
 */
template <typename OBJECT, size_t PlayerCount = MAX_PLAYERS>
static inline void addObjectToList(PerPlayerObjectLists<OBJECT, PlayerCount>& list, OBJECT* object, int player)
{
	ASSERT_OR_RETURN(, object != nullptr, "Invalid pointer");
	ASSERT_OR_RETURN(, player < PlayerCount, "Invalid player index: %d", player);

	// Prepend the object to the top of the list
	list[player].emplace_front(object);
}

/* Add the object to its list
 * \param list is a pointer to the object list
 */
template <typename FunctionList, typename OBJECT>
static inline void addObjectToFuncList(FunctionList& list, OBJECT *object, int player)
{
	ASSERT_OR_RETURN(, object != nullptr, "Invalid pointer");
	ASSERT_OR_RETURN(, !object->hasExtraFunction, "%s(%p) is already in a function list!", objInfo(object), static_cast<void *>(object));

	// Prepend the object to the top of the list
	list[player].emplace_front(object);
	object->hasExtraFunction = true;
}

/* Move an object from the active list to the destroyed list.
 * \param objState is the world object state that owns the list (and the pending-vis-removal queue)
 * \param list is a pointer to the object list
 * \param object is a pointer to the object to remove
 *
 * Note: Tile visibility is NOT removed here. Instead the object is queued on
 * objState.pendingVisRemoval and processed (against this world's own map) by
 * flushPendingVisRemoval() at the end of the tick, so that the rest of this tick still sees
 * the object's visibility and removal always targets the correct map
 */
template <typename OBJECT, size_t PlayerCount = MAX_PLAYERS>
static inline void destroyObject(WorldObjectState& objState, PerPlayerObjectLists<OBJECT, PlayerCount>& list, OBJECT* object)
{
	ASSERT_OR_RETURN(, object != nullptr, "Invalid pointer");
	ASSERT_OR_RETURN(, object->player < PlayerCount, "Invalid player index: %d", object->player);
	ASSERT(gameTime - deltaGameTime <= gameTime || gameTime == 2, "Expected %u <= %u, bad time", gameTime - deltaGameTime, gameTime);

	auto it = std::find(list[object->player].begin(), list[object->player].end(), object);
	ASSERT(it != list[object->player].end(), "Object %s(%d) not found in list", objInfo(object), object->id);

	if (it != list[object->player].end())
	{
		list[object->player].erase(it);

		// Prepend the object to the destruction list
		psDestroyedObj.emplace_front((BASE_OBJECT*)object);

		// Queue tile-visibility removal against this world's map (done at end of tick)
		objState.pendingVisRemoval.emplace_back((BASE_OBJECT*)object);

		// Set destruction time
		object->died = deathTimeNow();
	}
	scriptRemoveObject(object);
}

/* Remove tile visibility for objects killed this tick in the given world, against that world's own map */
void flushPendingVisRemoval(GameWorld& world)
{
	for (BASE_OBJECT* psObj : world.objects.pendingVisRemoval)
	{
		visRemoveVisibility(psObj, world.map);
	}
	world.objects.pendingVisRemoval.clear();
}

/* Remove an object from the active list
 * \param list is a pointer to the object list
 * \param remove is a pointer to the object to remove
 * \param type is the type of the object
 */
template <typename OBJECT>
static inline void removeObjectFromList(PerPlayerObjectLists<OBJECT, MAX_PLAYERS>& list, OBJECT* object, int player)
{
	ASSERT_OR_RETURN(, object != nullptr, "Invalid pointer");

	auto it = std::find(list[player].begin(), list[player].end(), object);
	ASSERT_OR_RETURN(, it != list[player].end(), "Object %p not found in list", static_cast<void*>(object));
	list[player].erase(it);
}

/* Remove an object from the relevant function list. An object can only be in one function list at a time!
 * \param list is a pointer to the object list
 * \param remove is a pointer to the object to remove
 * \param type is the type of the object
 */
template <typename FunctionList, typename OBJECT>
static inline void removeObjectFromFuncList(FunctionList& list, OBJECT *object, int player)
{
	ASSERT_OR_RETURN(, object != nullptr, "Invalid pointer");

	// Iterate through the list and find the item before the object to delete
	auto it = std::find(list[player].begin(), list[player].end(), object);
	ASSERT_OR_RETURN(, it != list[player].end(), "Object %p not found in list", static_cast<void*>(object));
	list[player].erase(it);
	object->hasExtraFunction = false;
}

template <typename OBJECT>
static inline void releaseAllObjectsInList(PerPlayerObjectLists<OBJECT, MAX_PLAYERS>& lists)
{
	// Iterate through all players' object lists
	for (auto& list: lists)
	{
		// Iterate through all objects in list
		for (OBJECT* psCurr : list)
		{
			// FIXME: the next call is disabled for now, yes, it will leak memory again.
			// issue is with campaign games, and the swapping pointers 'trick' Pumpkin uses.
			//	visRemoveVisibility(psCurr);
			// Release object's memory
			delete psCurr;
		}
		list.clear();
	}
}

/***************************************************************************************
 *
 * The actual object memory management functions for the different object types
 */

/***************************  DROID  *********************************/

/* add the droid to the Droid Lists */
void addDroid(DROID *psDroidToAdd, PerPlayerDroidLists& pList)
{
	DROID_GROUP	*psGroup;

	addObjectToList(pList, psDroidToAdd, psDroidToAdd->player);

	/* Whenever a droid gets added to a list other than the current list
	 * its died flag is set to NOT_CURRENT_LIST so that anything targetting
	 * it will cancel itself - HACK?! */
	if (&pList[psDroidToAdd->player] == &gameWorld.objects.droids[psDroidToAdd->player])
	{
		psDroidToAdd->died = false;
		if (psDroidToAdd->droidType == DROID_SENSOR)
		{
			addObjectToFuncList(gameWorld.objects.sensors, (BASE_OBJECT *)psDroidToAdd, 0);
		}

		// commanders have to get their group back if not already loaded
		if (psDroidToAdd->droidType == DROID_COMMAND && !psDroidToAdd->psGroup)
		{
			psGroup = grpCreate();
			psGroup->add(psDroidToAdd);
		}
	}
	else if (&pList[psDroidToAdd->player] == &mission.gameWorld.objects.droids[psDroidToAdd->player])
	{
		if (psDroidToAdd->droidType == DROID_SENSOR)
		{
			addObjectToFuncList(mission.gameWorld.objects.sensors, (BASE_OBJECT *)psDroidToAdd, 0);
		}
	}
}

/* Destroy a droid */
void killDroid(DROID *psDel, WorldObjectState& objState)
{
	int i;

	ASSERT(psDel->type == OBJ_DROID,
	       "killUnit: pointer is not a unit");
	ASSERT(psDel->player < MAX_PLAYERS,
	       "killUnit: invalid player for unit");

	setDroidTarget(psDel, nullptr);
	for (i = 0; i < MAX_WEAPONS; i++)
	{
		setDroidActionTarget(psDel, nullptr, i);
	}
	setDroidBase(psDel, nullptr);
	if (psDel->droidType == DROID_SENSOR)
	{
		removeObjectFromFuncList(objState.sensors, (BASE_OBJECT *)psDel, 0);
	}

	destroyObject(objState, objState.droids, psDel);
}

template <typename EntityType>
struct GlobalEntityContainerTraits;

template <>
struct GlobalEntityContainerTraits<DROID>
{
	using StorageType = DroidContainer;

	static DroidContainer& getContainer()
	{
		return GlobalDroidContainer();
	}

	static const char* entityName()
	{
		return "Droid";
	}
};

template <>
struct GlobalEntityContainerTraits<STRUCTURE>
{
	using StorageType = StructContainer;

	static StructContainer& getContainer()
	{
		return GlobalStructContainer();
	}

	static const char* entityName()
	{
		return "Structure";
	}
};

template <>
struct GlobalEntityContainerTraits<FEATURE>
{
	using StorageType = FeatureContainer;

	static FeatureContainer& getContainer()
	{
		return GlobalFeatureContainer();
	}

	static const char* entityName()
	{
		return "Feature";
	}
};

// Frees every object in entityLists directly (bypassing the kill*()/destroyObject() path)
//
// These objects are deleted immediately, so their tile visibility must be removed first or
// the BASE_OBJECT destructor's "watchedTiles empty" assert would trip
//
// When map is non-null the removal updates that map's counters,
// when map is null (e.g. limbo droids, with no associated map) visibility is just cleared
template <typename Entity, unsigned PlayerCount>
static void freeAllEntitiesImpl(PerPlayerObjectLists<Entity, PlayerCount>& entityLists, WorldMapState* map)
{
	using Traits = GlobalEntityContainerTraits<Entity>;
	auto& entityContainer = Traits::getContainer();
	gridMarkDirty();  // The grid may still point to them
	for (auto& list : entityLists)
	{
		for (auto* ent : list)
		{
			// Make sure to get rid of some final references in the sound code to this object first
			// (e.g. a droid's looping dynamic track), so a queued audio callback cannot later fire on
			// the freed object - matching objmemDestroy's single-object teardown.
			audio_RemoveObj((BASE_OBJECT*)ent);
			wzapi::scriptForgetQueuedObjectRemoval((BASE_OBJECT*)ent);
			if (map != nullptr)
			{
				visRemoveVisibility((BASE_OBJECT*)ent, *map);
			}
			else
			{
				visRemoveVisibilityOffWorld((BASE_OBJECT*)ent);
			}
			auto it = entityContainer.find(*ent);
			if (it == entityContainer.end()) {
				ASSERT(false, "%s not found in the global container!", Traits::entityName());
				continue;
			}
			entityContainer.erase(it);
		}
		list.clear();
	}
}

/* Remove all droids */
void freeAllDroids(GameWorld& world)
{
	// objects killed but not yet vis-removed would be stranded by the world teardown - flush first
	flushPendingVisRemoval(world);
	freeAllEntitiesImpl<DROID, MAX_PLAYERS>(world.objects.droids, &world.map);
}

/*Remove a single Droid from a list*/
void removeDroid(DROID* psDroidToRemove, PerPlayerDroidLists& pList)
{
	ASSERT_OR_RETURN(, psDroidToRemove->type == OBJ_DROID, "Pointer is not a unit");
	ASSERT_OR_RETURN(, psDroidToRemove->player < MAX_PLAYERS, "Invalid player for unit");
	removeObjectFromList(pList, psDroidToRemove, psDroidToRemove->player);

	/* Whenever a droid is removed from the current list its died
	 * flag is set to NOT_CURRENT_LIST so that anything targetting
	 * it will cancel itself, and we know it is not really on the map. */
	if (&pList[psDroidToRemove->player] == &gameWorld.objects.droids[psDroidToRemove->player])
	{
		if (psDroidToRemove->droidType == DROID_SENSOR)
		{
			removeObjectFromFuncList(gameWorld.objects.sensors, (BASE_OBJECT*)psDroidToRemove, 0);
		}
		psDroidToRemove->died = NOT_CURRENT_LIST;
	}
	else if (&pList[psDroidToRemove->player] == &mission.gameWorld.objects.droids[psDroidToRemove->player])
	{
		if (psDroidToRemove->droidType == DROID_SENSOR)
		{
			removeObjectFromFuncList(mission.gameWorld.objects.sensors, (BASE_OBJECT*)psDroidToRemove, 0);
		}
	}
}

/*Removes all droids that may be stored in the limbo lists*/
void freeAllLimboDroids()
{
	// limbo droids have no associated map; their tile visibility was already removed off-world
	freeAllEntitiesImpl<DROID, MAX_PLAYERS>(apsLimboDroids, nullptr);
}

/**************************  STRUCTURE  *******************************/

/* add the structure to the Structure Lists */
void addStructure(STRUCTURE *psStructToAdd, WorldObjectState& objState)
{
	addObjectToList(objState.structures, psStructToAdd, psStructToAdd->player);
	if (psStructToAdd->pStructureType->pSensor
	    && psStructToAdd->pStructureType->pSensor->location == LOC_TURRET)
	{
		addObjectToFuncList(objState.sensors, (BASE_OBJECT *)psStructToAdd, 0);
	}
	else if (psStructToAdd->pStructureType->type == REF_RESOURCE_EXTRACTOR)
	{
		addObjectToFuncList(objState.extractors, psStructToAdd, psStructToAdd->player);
	}
}

/* Destroy a structure */
void killStruct(STRUCTURE *psBuilding, WorldObjectState& objState)
{
	int i;

	ASSERT(psBuilding->type == OBJ_STRUCTURE,
	       "killStruct: pointer is not a droid");
	ASSERT(psBuilding->player < MAX_PLAYERS,
	       "killStruct: invalid player for structure");

	if (psBuilding->pStructureType->pSensor
	    && psBuilding->pStructureType->pSensor->location == LOC_TURRET)
	{
		removeObjectFromFuncList(objState.sensors, (BASE_OBJECT *)psBuilding, 0);
	}
	else if (psBuilding->pStructureType->type == REF_RESOURCE_EXTRACTOR)
	{
		removeObjectFromFuncList(objState.extractors, psBuilding, psBuilding->player);
	}

	for (i = 0; i < MAX_WEAPONS; i++)
	{
		setStructureTarget(psBuilding, nullptr, i, ORIGIN_UNKNOWN);
	}

	if (psBuilding->pFunctionality != nullptr)
	{
		if (psBuilding->isFactory())
		{
			FACTORY *psFactory = &psBuilding->pFunctionality->factory;

			// remove any commander from the factory
			if (psFactory->psCommander != nullptr)
			{
				assignFactoryCommandDroid(psBuilding, nullptr);
			}

			// remove any assembly points
			if (psFactory->psAssemblyPoint != nullptr)
			{
				removeFlagPosition(psFactory->psAssemblyPoint);
				psFactory->psAssemblyPoint = nullptr;
			}
		}
		else if (psBuilding->pStructureType->type == REF_REPAIR_FACILITY)
		{
			REPAIR_FACILITY *psRepair = &psBuilding->pFunctionality->repairFacility;

			if (psRepair->psDeliveryPoint)
			{
				// free up repair fac stuff
				removeFlagPosition(psRepair->psDeliveryPoint);
				psRepair->psDeliveryPoint = nullptr;
			}
		}
	}

	destroyObject(objState, objState.structures, psBuilding);
}

/* Remove heapall structures */
void freeAllStructs(GameWorld& world)
{
	// objects killed but not yet vis-removed would be stranded by the world teardown - flush first
	flushPendingVisRemoval(world);
	freeAllEntitiesImpl<STRUCTURE, MAX_PLAYERS>(world.objects.structures, &world.map);
}

/*Remove a single Structure from a list*/
void removeStructureFromList(STRUCTURE *psStructToRemove, WorldObjectState& objState)
{
	ASSERT(psStructToRemove->type == OBJ_STRUCTURE,
	       "removeStructureFromList: pointer is not a structure");
	ASSERT(psStructToRemove->player < MAX_PLAYERS,
	       "removeStructureFromList: invalid player for structure");
	removeObjectFromList(objState.structures, psStructToRemove, psStructToRemove->player);
	if (psStructToRemove->pStructureType->pSensor
	    && psStructToRemove->pStructureType->pSensor->location == LOC_TURRET)
	{
		removeObjectFromFuncList(objState.sensors, (BASE_OBJECT *)psStructToRemove, 0);
	}
	else if (psStructToRemove->pStructureType->type == REF_RESOURCE_EXTRACTOR)
	{
		removeObjectFromFuncList(objState.extractors, psStructToRemove, psStructToRemove->player);
	}
}

/**************************  FEATURE  *********************************/

/* add the feature to the Feature Lists */
void addFeature(FEATURE *psFeatureToAdd, WorldObjectState& objState)
{
	addObjectToList(objState.features, psFeatureToAdd, 0);
	if (psFeatureToAdd->psStats->subType == FEAT_OIL_RESOURCE)
	{
		addObjectToFuncList(objState.oils, psFeatureToAdd, 0);
	}
}

/*Remove a single Feature from its lists (the reverse of addFeature)*/
void removeFeatureFromList(FEATURE *psFeatureToRemove, WorldObjectState& objState)
{
	ASSERT(psFeatureToRemove->type == OBJ_FEATURE, "removeFeatureFromList: pointer is not a feature");
	auto &list = objState.features[0];
	auto it = std::find(list.begin(), list.end(), psFeatureToRemove);
	ASSERT_OR_RETURN(, it != list.end(), "Feature %p not found in list", static_cast<void *>(psFeatureToRemove));
	list.erase(it);
	if (psFeatureToRemove->psStats->subType == FEAT_OIL_RESOURCE)
	{
		removeObjectFromFuncList(objState.oils, psFeatureToRemove, 0);
	}
}

/* Destroy a feature */
// set the player to 0 since features have player = maxplayers+1. This screws up destroyObject
// it's a bit of a hack, but hey, it works
void killFeature(FEATURE *psDel, WorldObjectState& objState)
{
	ASSERT(psDel->type == OBJ_FEATURE,
	       "killFeature: pointer is not a feature");
	psDel->player = 0;
	destroyObject(objState, objState.features, psDel);

	if (psDel->psStats->subType == FEAT_OIL_RESOURCE)
	{
		removeObjectFromFuncList(objState.oils, psDel, 0);
	}
}

/* Remove all features */
void freeAllFeatures(GameWorld& world)
{
	// objects killed but not yet vis-removed would be stranded by the world teardown - flush first
	flushPendingVisRemoval(world);
	freeAllEntitiesImpl<FEATURE, 1>(world.objects.features, &world.map);
}

/**************************  FLAG_POSITION ********************************/

/* Create a new Flag Position */
bool createFlagPosition(FLAG_POSITION **ppsNew, UDWORD player)
{
	ASSERT(player < MAX_PLAYERS, "createFlagPosition: invalid player number");

	*ppsNew = (FLAG_POSITION *)calloc(1, sizeof(FLAG_POSITION));
	if (*ppsNew == nullptr)
	{
		debug(LOG_ERROR, "Out of memory");
		return false;
	}
	(*ppsNew)->type = POS_DELIVERY;
	(*ppsNew)->player = player;
	(*ppsNew)->frameNumber = 0;
	(*ppsNew)->selected = false;
	(*ppsNew)->coords.x = ~0;
	(*ppsNew)->coords.y = ~0;
	(*ppsNew)->coords.z = ~0;
	return true;
}

static bool isFlagPositionInList(FLAG_POSITION *psFlagPosToAdd, const PerPlayerFlagPositionLists& list)
{
	ASSERT_OR_RETURN(false, psFlagPosToAdd != nullptr, "Invalid FlagPosition pointer");
	ASSERT_OR_RETURN(false, psFlagPosToAdd->player < MAX_PLAYERS, "Invalid FlagPosition player: %u", psFlagPosToAdd->player);
	const auto& flagPosList = list[psFlagPosToAdd->player];
	return flagPosList.end() != std::find(flagPosList.begin(), flagPosList.end(), psFlagPosToAdd);
}

/* add the Flag Position to the Flag Position Lists */
void addFlagPosition(FLAG_POSITION *psFlagPosToAdd, WorldObjectState& objState)
{
	ASSERT_OR_RETURN(, psFlagPosToAdd != nullptr, "Invalid FlagPosition pointer");
	ASSERT_OR_RETURN(, psFlagPosToAdd->coords.x != ~0, "flag has invalid position");
	ASSERT_OR_RETURN(, psFlagPosToAdd->player < MAX_PLAYERS, "Invalid FlagPosition player: %u", psFlagPosToAdd->player);
	if (isFlagPositionInList(psFlagPosToAdd, objState.flags))
	{
		debug(LOG_INFO, "FlagPosition is already in the list - ignoring");
		return;
	}
	objState.flags[psFlagPosToAdd->player].emplace_front(psFlagPosToAdd);
}

// Remove it from the list, but don't delete it!
static bool removeFlagPositionFromList(WorldObjectState& objState, FLAG_POSITION *psRemove)
{
	ASSERT_OR_RETURN(false, psRemove != nullptr, "Invalid Flag Position pointer");
	ASSERT_OR_RETURN(false, psRemove->player < MAX_PLAYERS, "Invalid Flag Position player: %" PRIu32, psRemove->player);

	auto& flagPosList = objState.flags[psRemove->player];
	auto it = std::find(flagPosList.begin(), flagPosList.end(), psRemove);
	if (it != flagPosList.end())
	{
		flagPosList.erase(it);
		return true;
	}

	return false;
}

/* Remove a Flag Position from the Lists */
void removeFlagPosition(FLAG_POSITION *psDel)
{
	ASSERT_OR_RETURN(, psDel != nullptr, "Invalid Flag Position pointer");

	if (removeFlagPositionFromList(gameWorld.objects, psDel))
	{
		free(psDel);
	}
	else
	{
		ASSERT(false, "Did not find flag position in expected list?");
	}
}

/* Transfer a Flag Position to a new player */
void transferFlagPositionToPlayer(WorldObjectState& objState, FLAG_POSITION *psFlagPos, UDWORD originalPlayer, UDWORD newPlayer)
{
	ASSERT_OR_RETURN(, psFlagPos != nullptr, "Invalid Flag Position pointer");
	ASSERT(originalPlayer == psFlagPos->player, "Unexpected originalPlayer (%" PRIu32 ") does not match current flagPos->player (%" PRIu32 ")", originalPlayer, psFlagPos->player);
	ASSERT(removeFlagPositionFromList(objState, psFlagPos), "Did not find flag position in expected list?");
	psFlagPos->player = newPlayer;
	addFlagPosition(psFlagPos, objState);
}

// free all flag positions
void freeAllFlagPositions(WorldObjectState& objState)
{
	for (uint32_t player = 0; player < MAX_PLAYERS; player++)
	{
		for (const auto& flagPos : objState.flags[player])
		{
			ASSERT(player == flagPos->player, "Player mismatch? (flagPos->player == %" PRIu32 ", expecting: %d", flagPos->player, player);
			free(flagPos);
		}
		objState.flags[player].clear();
	}
}


#ifdef DEBUG
// check all flag positions for duplicate delivery points
void checkFactoryFlags()
{
	static std::vector<unsigned> factoryDeliveryPointCheck[NUM_FLAG_TYPES];  // Static to save allocations.

	//check the flags
	for (unsigned player = 0; player < MAX_PLAYERS; ++player)
	{
		//clear the check array
		for (int type = 0; type < NUM_FLAG_TYPES; ++type)
		{
			factoryDeliveryPointCheck[type].clear();
		}

		for (const auto& flagPos : gameWorld.objects.flags[player])
		{
			if ((flagPos->type == POS_DELIVERY) &&//check this is attached to a unique factory
				(flagPos->factoryType != REPAIR_FLAG))
			{
				unsigned type = flagPos->factoryType;
				unsigned factory = flagPos->factoryInc;
				factoryDeliveryPointCheck[type].push_back(factory);
			}
		}
		for (int type = 0; type < NUM_FLAG_TYPES; ++type)
		{
			std::sort(factoryDeliveryPointCheck[type].begin(), factoryDeliveryPointCheck[type].end());
			ASSERT(std::unique(factoryDeliveryPointCheck[type].begin(), factoryDeliveryPointCheck[type].end()) == factoryDeliveryPointCheck[type].end(), "DUPLICATE FACTORY DELIVERY POINT FOUND");
		}
	}
}
#endif


/**************************  OBJECT ACCESS FUNCTIONALITY ********************************/

static BASE_OBJECT* getBaseObjFromDroidId(const DroidList& list, unsigned id)
{
	for (DROID* psObj : list)
	{
		if (psObj->id == id)
		{
			return psObj;
		}
		// if transporter check any droids in the grp
		if ((psObj->type == OBJ_DROID) && psObj->isTransporter())
		{
			ASSERT_OR_RETURN(nullptr, psObj->psGroup != nullptr, "Transporter has null group?");
			for (DROID* psTrans : psObj->psGroup->psList)
			{
				if (psTrans->id == id)
				{
					return (BASE_OBJECT*)psTrans;
				}
			}
		}
	}
	return nullptr;
}

// Find a base object from its id
BASE_OBJECT *getBaseObjFromData(unsigned id, unsigned player, OBJECT_TYPE type)
{
	ASSERT_OR_RETURN(nullptr, player < MAX_PLAYERS || type == OBJ_FEATURE, "Invalid player: %u", player);

	switch (type)
	{
	case OBJ_DROID:
		{
			auto pDroid = getBaseObjFromDroidId(gameWorld.objects.droids[player], id);
			if (pDroid)
			{
				return pDroid;
			}
			pDroid = getBaseObjFromDroidId(mission.gameWorld.objects.droids[player], id);
			if (pDroid)
			{
				return pDroid;
			}
			if (player == 0)
			{
				pDroid = getBaseObjFromDroidId(apsLimboDroids[0], id);
				if (pDroid)
				{
					return pDroid;
				}
			}
			break;
		}
	case OBJ_STRUCTURE:
		{
			auto pStruct = getBaseObjFromId(gameWorld.objects.structures[player], id);
			if (pStruct)
			{
				return pStruct;
			}
			pStruct = getBaseObjFromId(mission.gameWorld.objects.structures[player], id);
			if (pStruct)
			{
				return pStruct;
			}
			break;
		}
	case OBJ_FEATURE:
		{
			auto pFeat = getBaseObjFromId(gameWorld.objects.features[0], id);
			if (pFeat)
			{
				return pFeat;
			}
			pFeat = getBaseObjFromId(mission.gameWorld.objects.features[0], id);
			if (pFeat)
			{
				return pFeat;
			}
			break;
		}
	default:
		break;
	}
	return nullptr;
}

// Find a base object from it's id
BASE_OBJECT *getBaseObjFromId(UDWORD id)
{
	// Only cover OBJ_DROID, OBJ_STRUCTURE and OBJ_FEATURE types
	for (size_t type = OBJ_DROID; type != OBJ_PROJECTILE; ++type)
	{
		for (size_t player = 0; player != MAX_PLAYERS; ++player)
		{
			auto psObj = getBaseObjFromData(id, player, static_cast<OBJECT_TYPE>(type));
			if (psObj)
			{
				return psObj;
			}
		}
	}
	ASSERT(!"couldn't find a BASE_OBJ with ID", "getBaseObjFromId() failed for id %d", id);

	return nullptr;
}

static UDWORD getRepairIdFromFlagSingleList(const FLAG_POSITION* psFlag, uint32_t player, const StructureList& list)
{
	for (STRUCTURE* psObj : list)
	{
		if (psObj->pFunctionality)
		{
			if (psObj->pStructureType->type == REF_REPAIR_FACILITY)
			{
				//check for matching delivery point
				REPAIR_FACILITY* psRepair = ((REPAIR_FACILITY*)psObj->pFunctionality);
				if (psRepair->psDeliveryPoint == psFlag)
				{
					return psObj->id;
				}
			}
		}
	}
	return UDWORD_MAX;
}

UDWORD getRepairIdFromFlag(const FLAG_POSITION *psFlag)
{
	unsigned int i;
	UDWORD			player;


	player = psFlag->player;

	//probably don't need to check mission list
	for (i = 0; i < 2; ++i)
	{
		switch (i)
		{
		case 0:
		{
			auto id = getRepairIdFromFlagSingleList(psFlag, player, gameWorld.objects.structures[player]);
			if (id != UDWORD_MAX)
			{
				return id;
			}
			break;
		}
		case 1:
		{
			auto id = getRepairIdFromFlagSingleList(psFlag, player, mission.gameWorld.objects.structures[player]);
			if (id != UDWORD_MAX)
			{
				return id;
			}
			break;
		}
		default:
			break;
		}
	}
	ASSERT(!"unable to find repair id for FLAG_POSITION", "getRepairIdFromFlag() failed");

	return UDWORD_MAX;
}

// integrity check the lists
#ifdef DEBUG
static void objListIntegCheck()
{
	SDWORD			player;

	for (player = 0; player < MAX_PLAYERS; player += 1)
	{
		for (const DROID* psCurr : gameWorld.objects.droids[player])
		{
			ASSERT(psCurr->type == OBJ_DROID &&
			       (SDWORD)psCurr->player == player,
			       "objListIntegCheck: misplaced object in the droid list for player %d",
			       player);
		}
	}
	for (player = 0; player < MAX_PLAYERS; player += 1)
	{
		for (const STRUCTURE* psStruct : gameWorld.objects.structures[player])
		{
			ASSERT(psStruct->type == OBJ_STRUCTURE &&
			       (SDWORD)psStruct->player == player,
			       "objListIntegCheck: misplaced %s(%p) in the structure list for player %d, is owned by %d",
			       objInfo(psStruct), (void*)psStruct, player, (int)psStruct->player);
		}
	}
	for (const BASE_OBJECT* obj : gameWorld.objects.features[0])
	{
		ASSERT(obj->type == OBJ_FEATURE,
		       "objListIntegCheck: misplaced object in the feature list");
	}
	for (const auto& obj : psDestroyedObj)
	{
		ASSERT(obj->died > 0, "objListIntegCheck: Object in destroyed list but not dead!");
	}
}
#endif

void objCount(int *droids, int *structures, int *features)
{
	*droids = 0;
	*structures = 0;
	*features = 0;

	for (int i = 0; i < MAX_PLAYERS; i++)
	{
		for (const DROID *psDroid : gameWorld.objects.droids[i])
		{
			(*droids)++;
			if (psDroid->isTransporter() && psDroid->psGroup && !psDroid->psGroup->psList.empty())
			{
				*droids += psDroid->psGroup->psList.size();
			}
		}

		*structures += gameWorld.objects.structures[i].size();
	}

	*features += gameWorld.objects.features[0].size();
}
