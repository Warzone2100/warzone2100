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

#include <nlohmann/json.hpp> // Must come before WZ includes

#include "gamestate_serialize.h"
#include "corridor_gate.h"

#include "lib/framework/frame.h"
#include "lib/framework/math_ext.h" // clip (clamp restored droid positions onto the map)
#include "lib/framework/crc.h" // base64Encode / base64Decode (binary section fields)
#include "lib/framework/json_ext.h"
#include "lib/gamelib/gtime.h"
#include "lib/netplay/sync_debug.h" // syncDebugGetCrc / setResumeSyncDebugCrc (resume sync-CRC continuity)
#include "lib/netplay/netplay.h"   // NetPlay.scriptSetPlayerDataStrings (scriptPlayerData section)

#include "random.h"
#include "objmem.h"
#include "mechanics.h"       // mechanicsPurgeDestroyedObjects (restore teardown)
#include "ai.h"
#include "power.h"
#include "research.h"
#include "researchdef.h"
#include "stats.h"
#include <set>
#include <tuple>
#include "structure.h"
#include "structuredef.h"
#include "template.h"
#include "droiddef.h"
#include "game_world.h"
#include "feature.h"
#include "featuredef.h"
#include "mapgrid.h"
#include "map.h"
#include "gateway.h"
#include "loop.h"
#include "console.h"
#include "weapondef.h"
#include "droid.h"
#include "order.h"
#include "orderdef.h"
#include "move.h"
#include "transporter.h"    // transporterGet/SetLaunchTime (simMisc section)
#include "action.h"
#include "group.h"
#include "cmddroid.h"
#include "formation.h"
#include "fpath.h"
#include "pathfinding_backend.h" // fpathActiveBackend().hardReset (restore teardown)
#include "visibility.h"
#include "projectile.h"
#include "projectiledef.h"
#include "mission.h"
#include "missiondef.h"
#include "qtscript.h"
#include "hci.h"             // resolveReticuleCallbacks
#include "message.h"
#include "objectives.h"
#include "messagedef.h"
#include "multiplay.h" // CreateBeaconViewData
#include "multistat.h" // PLAYERSTATS, get/setMultiStats
#include "scores.h"    // missionData
#include "wrappers.h"  // testPlayerHasWon/Lost
#include "lighting.h"  // getTheSun/setTheSun (presentation section)
#include "atmos.h"     // atmosGet/SetWeatherType (presentation section)
#include "lib/ivis_opengl/tex.h" // get/restoreReplacedTextures (presentation section)
#include "display3d.h" // setSkyBox / getCurrentSkybox* / radarPermitted (presentation section)
#include "advvis.h"    // get/setRevealStatus (presentation section)
#include "component.h" // get/setPlayerColour (presentation section)
#include "difficulty.h"   // resetDamageModifiers (campaign section)
#include "campaigninfo.h" // get/setCampaignNumber + get/setCamTweakOptions (campaign section)
#include "lib/framework/physfs_ext.h" // PHYSFS_exists (skybox page existence guard)
#include "lib/ivis_opengl/pietypes.h"  // LIGHTING_TYPE / PIELIGHT
#include "lib/ivis_opengl/piedef.h"    // pie_GetLighting0 / pie_Lighting0
#include "lib/ivis_opengl/piestate.h"  // pie_Get/SetFogColour

#include <vector>
#include <algorithm>
#include <functional>
#include <limits>
#include <map>
#include <type_traits>
#include <array>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <cstdlib>
#include <queue>
#include <concepts>

static void to_json(nlohmann::ordered_json &j, const CorridorGateCarry &carry)
{
	j = nlohmann::ordered_json::object();
	j["mapChecksum"] = carry.mapChecksum;
	j["flow"] = carry.flow;
}

static void from_json(const nlohmann::ordered_json &j, CorridorGateCarry &carry)
{
	carry.mapChecksum = j.at("mapChecksum").get<uint32_t>();
	const nlohmann::ordered_json &flow = j.at("flow");
	if (!flow.is_array())
	{
		throw gamestate::StateError("corridorGate flow is not an array");
	}
	carry.flow = flow.get<std::vector<uint8_t>>();
}

namespace gamestate
{

// MARK: - Compatibility with older section versions
//
// Readers still accept these older section versions, and fall back as follows:
//
// - world v1: no expected-damage fields (rebuilt by re-adding each projectile's expectedDamageCaused), no
//   corridorMapAnnounced (the first update announces the corridor map again), no sensors list order, no
//   structure sensorTarget, no repair delivery point number, no transporter "selected", factory templates
//   resolved against any player (readTemplateRef).
// - production v1: production-run templates resolved against any player (readTemplateRef).
// - projectiles v1: no idCounter (the projectile id counter is left as it is).
// - no upgrades section: the upgrade tables are rebuilt by replaying researchResult for completed research
//   (readResearch, replayUpgrades).
// - pendingRoutes v1: no queuedTime / queuedInDroidUpdate.

// MARK: - Parsed-input validation helpers
//
// Readers validate structural assumptions (array shape, index range, resolved object type) before
// indexing or casting, turning any violation into a StateError. nlohmann's const operator[](size_t)
// does NOT bounds-check the underlying array, so positional j[i] access must be size-guarded first.

static const nlohmann::ordered_json &reqArray(const nlohmann::ordered_json &j, size_t minSize)
{
	if (!j.is_array() || j.size() < minSize)
	{
		throw StateError("expected a JSON array of at least " + std::to_string(minSize) + " element(s)");
	}
	return j;
}

// Read a player index and confirm it is within [0, MAX_PLAYERS).
static unsigned reqPlayer(const nlohmann::ordered_json &j)
{
	const unsigned p = j.get<unsigned>();
	if (p >= MAX_PLAYERS)
	{
		throw StateError("player index out of range");
	}
	return p;
}

// Confirm v is within the inclusive [lo, hi] range (used to bound enum casts). Returns v.
static int reqRange(int v, int lo, int hi)
{
	if (v < lo || v > hi)
	{
		throw StateError("value out of range");
	}
	return v;
}

// Little-endian byte packing for the base64-encoded binary fields (RNG state, map terrain, danger
// overlays). Bulk fixed-width arrays are stored as base64 blobs rather than JSON number arrays. That is
// far smaller uncompressed and faster to parse. Raw bytes have no inherent byte order, so pin
// little-endian here for cross-platform determinism.
static void appendU16le(std::vector<uint8_t> &v, uint16_t x)
{
	v.push_back(static_cast<uint8_t>(x));
	v.push_back(static_cast<uint8_t>(x >> 8));
}
static void appendU32le(std::vector<uint8_t> &v, uint32_t x)
{
	v.push_back(static_cast<uint8_t>(x));
	v.push_back(static_cast<uint8_t>(x >> 8));
	v.push_back(static_cast<uint8_t>(x >> 16));
	v.push_back(static_cast<uint8_t>(x >> 24));
}
static uint16_t readU16le(const uint8_t *p)
{
	return static_cast<uint16_t>(static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8));
}
static uint32_t readU32le(const uint8_t *p)
{
	return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8)
	     | (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

// Decode a base64 field to raw bytes, requiring exactly expectedBytes. The field must be a string, and
// its encoded length is checked against the canonical base64 length for expectedBytes BEFORE decoding.
// That rejects a malformed or oversized field up front and bounds the decode allocation to the expected
// size.
static std::vector<uint8_t> decodeBase64Field(const nlohmann::ordered_json &j, size_t expectedBytes, const char *what)
{
	if (!j.is_string())
	{
		throw StateError(std::string(what) + " must be a base64 string");
	}
	const nlohmann::ordered_json::string_t &s = j.get_ref<const nlohmann::ordered_json::string_t &>();
	if (s.size() != (expectedBytes + 2) / 3 * 4)
	{
		throw StateError(std::string(what) + " base64 length mismatch");
	}
	std::vector<uint8_t> bytes = base64Decode(s);
	if (bytes.size() != expectedBytes)
	{
		throw StateError(std::string(what) + " base64 decoded length mismatch");
	}
	return bytes;
}

// MARK: - Section: determinism core

constexpr uint32_t DETERMINISM_CORE_VERSION = 1;

nlohmann::ordered_json writeDeterminismCore()
{
	nlohmann::ordered_json j = nlohmann::ordered_json::object();
	j["version"] = DETERMINISM_CORE_VERSION;

	j["gameTime"] = static_cast<uint32_t>(gameTime);

	// Sync-CRC accumulator at the save boundary (= this tick's object syncDebug, which is attributed to
	// the NEXT sync boundary's CRC). A restored client resets its sync log, so without this its first
	// post-resume boundary CRC - and the GAME_GAME_TIME checkCrc that echoes it - diverges from the
	// serializing instance. Re-seeded after resetSyncDebug() on restore (see applyResumeSyncDebugCrc).
	j["syncDebugCrc"] = syncDebugGetCrc();

	const ObjectIdState ids = getObjectIdState();
	j["synchObjID"] = ids.synchObjID;
	j["unsynchObjID"] = ids.unsynchObjID;

	// SKIRMISH danger-map (AI threat) recompute schedule - file-statics in map.cpp that gate the 2s
	// round-robin in mapUpdate(). Not advanced by reconstruction, so applied with the clock (early).
	j["lastDangerUpdate"] = static_cast<uint32_t>(getLastDangerUpdate());
	j["lastDangerPlayer"] = getLastDangerPlayer();

	// Lockstep network-timing state (latency negotiation + per-queue command scheduling), so a resumed
	// client keeps the same latency instead of renegotiating from defaults (see GameTimeNetState).
	const GameTimeNetState net = getGameTimeNetState();
	nlohmann::ordered_json jnet = nlohmann::ordered_json::object();
	jnet["chosenLatency"] = net.chosenLatency;
	jnet["discreteChosenLatency"] = net.discreteChosenLatency;
	jnet["wantedLatency"] = net.wantedLatency;
	jnet["wantedLatencies"] = net.wantedLatencies;
	jnet["gameQueueTime"] = net.gameQueueTime;
	jnet["gameQueueCheckTime"] = net.gameQueueCheckTime;
	jnet["gameQueueCheckCrc"] = net.gameQueueCheckCrc;
	j["netTiming"] = std::move(jnet);

	const GameRandomState rng = getGameRandomState();
	nlohmann::ordered_json jrng = nlohmann::ordered_json::object();
	jrng["lastSeed"] = rng.lastSeed;
	jrng["offset"] = rng.offset;
	std::vector<uint8_t> rngBytes;
	rngBytes.reserve(RNG_STATE_WORDS * 4);
	for (uint32_t word : rng.state)
	{
		appendU32le(rngBytes, word);
	}
	jrng["state"] = base64Encode(rngBytes);
	j["rng"] = std::move(jrng);

	return j;
}

// The determinism core is applied in two stages during a full restore:
//  - the clock (gameTime) BEFORE object reconstruction, so reconstruction sees the right time
//  - the object-ID counters and RNG state AFTER reconstruction, because reconstruction itself
//    advances synchObjID (e.g. building structure modules) and may consume gameRand. Applying
//    them last makes the restored counters/RNG exactly the authoritative post-snapshot values.

static void applyDeterminismClock(const nlohmann::ordered_json &j, uint32_t version)
{
	if (version != DETERMINISM_CORE_VERSION)
	{
		throw StateError("unsupported determinismCore section version");
	}
	setGameTime(j.at("gameTime").get<uint32_t>());
	// Stash the saved sync-CRC accumulator - the restore path re-seeds it after resetSyncDebug() so the
	// first post-resume sync boundary reproduces a synced CRC (see setResumeSyncDebugCrc).
	setResumeSyncDebugCrc(j.at("syncDebugCrc").get<uint32_t>());

	// Danger-map recompute schedule (see writeDeterminismCore).
	setLastDangerUpdate(j.at("lastDangerUpdate").get<uint32_t>());
	setLastDangerPlayer(reqRange(j.at("lastDangerPlayer").get<int>(), -1, MAX_PLAYERS - 1));

	// Lockstep network-timing state.
	// Restored so the resumed client continues the same latency negotiation / command scheduling.
	if (j.contains("netTiming"))
	{
		const nlohmann::ordered_json &jnet = j.at("netTiming");
		GameTimeNetState net;
		net.chosenLatency = jnet.value("chosenLatency", static_cast<uint16_t>(0));
		net.discreteChosenLatency = jnet.value("discreteChosenLatency", static_cast<uint16_t>(0));
		net.wantedLatency = jnet.value("wantedLatency", static_cast<uint16_t>(0));
		net.wantedLatencies = jnet.value("wantedLatencies", std::vector<uint16_t>{});
		net.gameQueueTime = jnet.value("gameQueueTime", std::vector<uint32_t>{});
		net.gameQueueCheckTime = jnet.value("gameQueueCheckTime", std::vector<uint32_t>{});
		net.gameQueueCheckCrc = jnet.value("gameQueueCheckCrc", std::vector<uint32_t>{});
		setGameTimeNetState(net);
	}
}

static void applyDeterminismCounters(const nlohmann::ordered_json &j, uint32_t version)
{
	if (version != DETERMINISM_CORE_VERSION)
	{
		throw StateError("unsupported determinismCore section version");
	}
	ObjectIdState ids;
	ids.synchObjID = j.at("synchObjID").get<uint32_t>();
	ids.unsynchObjID = j.at("unsynchObjID").get<uint32_t>();

	const nlohmann::ordered_json &jrng = j.at("rng");
	GameRandomState rng;
	rng.lastSeed = jrng.at("lastSeed").get<uint32_t>();
	rng.offset = jrng.at("offset").get<int32_t>();
	if (rng.offset < 0 || rng.offset > static_cast<int32_t>(RNG_STATE_WORDS))
	{
		throw StateError("determinismCore: rng.offset out of range");
	}
	const std::vector<uint8_t> stateBytes = decodeBase64Field(jrng.at("state"), RNG_STATE_WORDS * 4, "determinismCore: rng.state");
	for (size_t i = 0; i < RNG_STATE_WORDS; ++i)
	{
		rng.state[i] = readU32le(&stateBytes[i * 4]);
	}

	setObjectIdState(ids);
	setGameRandomState(rng);
}

void readDeterminismCore(const nlohmann::ordered_json &j, uint32_t version)
{
	applyDeterminismClock(j, version);
	applyDeterminismCounters(j, version);
}

// MARK: - Section: diplomacy

constexpr uint32_t DIPLOMACY_SECTION_VERSION = 1;

static nlohmann::ordered_json writeDiplomacy()
{
	nlohmann::ordered_json j = nlohmann::ordered_json::object();
	j["version"] = DIPLOMACY_SECTION_VERSION;

	nlohmann::ordered_json jall = nlohmann::ordered_json::array();
	for (unsigned a = 0; a < MAX_PLAYER_SLOTS; ++a)
	{
		nlohmann::ordered_json row = nlohmann::ordered_json::array();
		for (unsigned b = 0; b < MAX_PLAYER_SLOTS; ++b)
		{
			row.push_back(alliances[a][b]);
		}
		jall.push_back(std::move(row));
	}
	j["alliances"] = std::move(jall);

	nlohmann::ordered_json jbits = nlohmann::ordered_json::array();
	for (unsigned a = 0; a < MAX_PLAYER_SLOTS; ++a)
	{
		jbits.push_back(alliancebits[a]);
	}
	j["allianceBits"] = std::move(jbits);

	j["satUplinkBits"] = satuplinkbits;
	return j;
}

static void readDiplomacy(const nlohmann::ordered_json &j, uint32_t version)
{
	if (version != DIPLOMACY_SECTION_VERSION)
	{
		throw StateError("unsupported diplomacy section version");
	}

	const nlohmann::ordered_json &jall = j.at("alliances");
	if (!jall.is_array() || jall.size() != MAX_PLAYER_SLOTS)
	{
		throw StateError("diplomacy.alliances size mismatch");
	}
	for (unsigned a = 0; a < MAX_PLAYER_SLOTS; ++a)
	{
		const nlohmann::ordered_json &row = jall[a];
		if (!row.is_array() || row.size() != MAX_PLAYER_SLOTS)
		{
			throw StateError("diplomacy.alliances row size mismatch");
		}
		for (unsigned b = 0; b < MAX_PLAYER_SLOTS; ++b)
		{
			alliances[a][b] = row[b].get<uint8_t>();
		}
	}

	const nlohmann::ordered_json &jbits = j.at("allianceBits");
	if (!jbits.is_array() || jbits.size() != MAX_PLAYER_SLOTS)
	{
		throw StateError("diplomacy.allianceBits size mismatch");
	}
	for (unsigned a = 0; a < MAX_PLAYER_SLOTS; ++a)
	{
		alliancebits[a] = static_cast<PlayerMask>(jbits[a].get<uint32_t>());
	}

	satuplinkbits = static_cast<PlayerMask>(j.at("satUplinkBits").get<uint32_t>());
}

// MARK: - Section: per-player power

constexpr uint32_t POWER_SECTION_VERSION = 1;

static nlohmann::ordered_json writePower()
{
	nlohmann::ordered_json j = nlohmann::ordered_json::object();
	j["version"] = POWER_SECTION_VERSION;

	nlohmann::ordered_json jplayers = nlohmann::ordered_json::array();
	for (unsigned p = 0; p < MAX_PLAYERS; ++p)
	{
		const PlayerPowerState s = getPlayerPowerState(p);
		nlohmann::ordered_json jp = nlohmann::ordered_json::object();
		jp["currentPower"] = s.currentPower;
		jp["maxStorage"] = s.maxStorage;
		jp["extractedPower"] = s.extractedPower;
		jp["wastedPower"] = s.wastedPower;
		jp["powerGeneratedLastUpdate"] = s.powerGeneratedLastUpdate;
		jp["powerModifier"] = s.powerModifier;
		nlohmann::ordered_json queue = nlohmann::ordered_json::array();
		for (const PowerRequestSave &r : getPlayerPowerQueue(p))
		{
			queue.push_back(nlohmann::ordered_json::array({ r.structId, r.amount }));
		}
		jp["queue"] = std::move(queue);
		jplayers.push_back(std::move(jp));
	}
	j["players"] = std::move(jplayers);
	return j;
}

static void readPower(const nlohmann::ordered_json &j, uint32_t version)
{
	if (version != POWER_SECTION_VERSION)
	{
		throw StateError("unsupported power section version");
	}

	const nlohmann::ordered_json &jplayers = j.at("players");
	if (!jplayers.is_array() || jplayers.size() != MAX_PLAYERS)
	{
		throw StateError("power.players must have MAX_PLAYERS entries");
	}
	for (unsigned p = 0; p < MAX_PLAYERS; ++p)
	{
		const nlohmann::ordered_json &jp = jplayers[p];
		PlayerPowerState s;
		s.currentPower = jp.at("currentPower").get<int64_t>();
		s.maxStorage = jp.at("maxStorage").get<int64_t>();
		s.extractedPower = jp.at("extractedPower").get<int64_t>();
		s.wastedPower = jp.at("wastedPower").get<int64_t>();
		s.powerGeneratedLastUpdate = jp.at("powerGeneratedLastUpdate").get<int64_t>();
		s.powerModifier = jp.at("powerModifier").get<int>();
		setPlayerPowerState(p, s);

		// The per-player power request queue is restored separately (reapplyPowerQueue), AFTER world
		// reconstruction: the queue is keyed by structure id and structure (re)building mutates it
		// (delPowerRequest/requestPowerFor), so restoring it here - before objects exist - would be
		// clobbered.
	}
}

// Re-apply the authoritative per-player power request queue. Called after the world objects are
// reconstructed (see readPower): structure (re)building runs delPowerRequest/requestPowerFor, which
// would otherwise perturb a queue restored earlier. The queue entries are pure {structId, amount}
// snapshot data and do not require the structures to exist to be stored.
static void reapplyPowerQueue(const nlohmann::ordered_json &j)
{
	const nlohmann::ordered_json &jplayers = j.at("players");
	if (!jplayers.is_array() || jplayers.size() != MAX_PLAYERS)
	{
		throw StateError("power.players must have MAX_PLAYERS entries");
	}
	for (unsigned p = 0; p < MAX_PLAYERS; ++p)
	{
		const nlohmann::ordered_json &jp = jplayers[p];
		std::vector<PowerRequestSave> queue;
		if (jp.contains("queue"))
		{
			for (const nlohmann::ordered_json &jr : jp.at("queue"))
			{
				reqArray(jr, 2);
				queue.push_back(PowerRequestSave{ jr[0].get<uint32_t>(), jr[1].get<int64_t>() });
			}
		}
		setPlayerPowerQueue(p, queue);
	}
}

// MARK: - Section: research + default component availability
// Stored by ID, so a savegame still loads after research topics or components were added or removed.
// Entries added start as in a new game, and those removed are dropped.
// Version 1 (by position) is still read, and must match the data loaded exactly.

constexpr uint32_t RESEARCH_SECTION_VERSION = 2;

// The index of each stat by ID
template<typename Stats>
static std::unordered_map<std::string, size_t> indexStatsById(const Stats &stats, size_t count)
{
	std::unordered_map<std::string, size_t> index;
	index.reserve(count);
	for (size_t i = 0; i < count; ++i)
	{
		index.emplace(stats[i].id.toUtf8(), i);
	}
	return index;
}

// Logs the entries a restore by ID dropped (no longer in the data) and those it had none for (added since)
static void logRestoredById(const char *what, size_t dropped, size_t added)
{
	if (dropped > 0 || added > 0)
	{
		debug(LOG_INFO, "Savegame %s matched by ID: %zu no longer exist and were dropped, %zu added since start as in a new game",
			what, dropped, added);
	}
}

// entry[key], which must have MAX_PLAYERS entries
static const nlohmann::ordered_json &perPlayerArray(const nlohmann::ordered_json &entry, const char *key, const char *section)
{
	const nlohmann::ordered_json &arr = entry.at(key);
	if (!arr.is_array() || arr.size() != MAX_PLAYERS)
	{
		throw StateError(std::string(section) + ": " + key + " must have MAX_PLAYERS entries");
	}
	return arr;
}

// A default component (aDefaultSensor, ...) as its stat ID
// (or as its index when no stats of the type are loaded, as in the headless self-test, where it's never used)
template<typename Stats>
static nlohmann::ordered_json writeDefaultComponent(const Stats &stats, UDWORD index)
{
	if (index < stats.size())
	{
		return stats[index].id.toUtf8();
	}
	return index;
}

static nlohmann::ordered_json writeResearch()
{
	nlohmann::ordered_json j = nlohmann::ordered_json::object();
	j["version"] = RESEARCH_SECTION_VERSION;

	nlohmann::ordered_json jtopics = nlohmann::ordered_json::array();
	for (size_t t = 0; t < asResearch.size(); ++t)
	{
		nlohmann::ordered_json jpoints = nlohmann::ordered_json::array();
		nlohmann::ordered_json jstatus = nlohmann::ordered_json::array();
		nlohmann::ordered_json jpossible = nlohmann::ordered_json::array();
		for (unsigned p = 0; p < MAX_PLAYERS; ++p)
		{
			const PLAYER_RESEARCH &r = asPlayerResList[p][t];
			jpoints.push_back(r.currentPoints);
			jstatus.push_back(r.ResearchStatus);
			jpossible.push_back(r.possible);
		}
		nlohmann::ordered_json jt = nlohmann::ordered_json::object();
		jt["id"] = asResearch[t].id.toUtf8();
		jt["points"] = std::move(jpoints);
		jt["status"] = std::move(jstatus);
		jt["possible"] = std::move(jpossible);
		jtopics.push_back(std::move(jt));
	}
	j["topics"] = std::move(jtopics);

	nlohmann::ordered_json jsensor = nlohmann::ordered_json::array();
	nlohmann::ordered_json jecm = nlohmann::ordered_json::array();
	nlohmann::ordered_json jrepair = nlohmann::ordered_json::array();
	for (unsigned p = 0; p < MAX_PLAYERS; ++p)
	{
		jsensor.push_back(writeDefaultComponent(asSensorStats, aDefaultSensor[p]));
		jecm.push_back(writeDefaultComponent(asECMStats, aDefaultECM[p]));
		jrepair.push_back(writeDefaultComponent(asRepairStats, aDefaultRepair[p]));
	}
	nlohmann::ordered_json jdef = nlohmann::ordered_json::object();
	jdef["sensor"] = std::move(jsensor);
	jdef["ecm"] = std::move(jecm);
	jdef["repair"] = std::move(jrepair);
	j["defaults"] = std::move(jdef);

	return j;
}

// Sets a player's state of research topic t.
// replayUpgrades re-applies the upgrade effects of completed research, for documents without an upgrades section.
static void readResearchTopic(size_t t, unsigned p, uint32_t points, uint8_t status, uint8_t possible, bool replayUpgrades)
{
	PLAYER_RESEARCH &r = asPlayerResList[p][t];
	const bool resAlreadyCompleted = IsResearchCompleted(&r);
	r.currentPoints = points;
	r.ResearchStatus = status;
	r.possible = possible;
	// Documents without an upgrades section: re-apply the UPGRADE EFFECTS of completed research.
	// The derived upgrade values (structure/component power, research, production, body, ...) live
	// in the global stat tables and, on a cold load, start at their un-researched defaults. Without
	// this a loaded game runs with wrong rates - i.e. getBuildingPowerPoints (upgrade.power +
	// upgrade.modulePower*capacity) is too low, so power generation, economy and research progress
	// all diverge. Mirrors loadSaveResearch. The !resAlreadyCompleted guard avoids double-applying
	// when the research is already applied in the live globals (the in-process round-trip).
	// This replay is approximate: it misses upgrades set directly by scripts, and does not take back
	// research completed after the snapshot (in-process restore). It raises no eventResearched and
	// does not count the topics in the player stats again: the saving game already did both.
	if (replayUpgrades && IsResearchCompleted(&r) && !resAlreadyCompleted)
	{
		researchResultRestore(static_cast<UDWORD>(t), static_cast<UBYTE>(p));
	}
}

// replayUpgrades: as for readResearchTopic
static void readResearch(const nlohmann::ordered_json &j, uint32_t version, bool replayUpgrades)
{
	if (version != 1 && version != RESEARCH_SECTION_VERSION)
	{
		throw StateError("unsupported research section version");
	}

	if (version == 1)
	{
		const nlohmann::ordered_json &jplayers = j.at("players");
		if (!jplayers.is_array() || jplayers.size() != MAX_PLAYERS)
		{
			throw StateError("research.players must have MAX_PLAYERS entries");
		}
		for (unsigned p = 0; p < MAX_PLAYERS; ++p)
		{
			const nlohmann::ordered_json &jtopics = jplayers[p];
			if (!jtopics.is_array())
			{
				throw StateError("research.players entry must be an array");
			}
			// The topic count must match the loaded research definitions (same research data/mods).
			if (jtopics.size() != asPlayerResList[p].size())
			{
				throw StateError("research topic count mismatch (different research data/mods?)");
			}
			for (size_t t = 0; t < jtopics.size(); ++t)
			{
				readResearchTopic(t, p, jtopics[t].at("points").get<uint32_t>(), jtopics[t].at("status").get<uint8_t>(),
					jtopics[t].at("possible").get<uint8_t>(), replayUpgrades);
			}
		}
	}
	else
	{
		const nlohmann::ordered_json &jtopics = j.at("topics");
		if (!jtopics.is_array())
		{
			throw StateError("research.topics must be an array");
		}
		const auto indexById = indexStatsById(asResearch, asResearch.size());
		size_t restored = 0;
		size_t dropped = 0;
		for (const nlohmann::ordered_json &jt : jtopics)
		{
			const auto found = indexById.find(jt.at("id").get<std::string>());
			if (found == indexById.end())
			{
				++dropped;
				continue;
			}
			++restored;
			const nlohmann::ordered_json &jpoints = perPlayerArray(jt, "points", "research.topics");
			const nlohmann::ordered_json &jstatus = perPlayerArray(jt, "status", "research.topics");
			const nlohmann::ordered_json &jpossible = perPlayerArray(jt, "possible", "research.topics");
			for (unsigned p = 0; p < MAX_PLAYERS; ++p)
			{
				readResearchTopic(found->second, p, jpoints[p].get<uint32_t>(), jstatus[p].get<uint8_t>(),
					jpossible[p].get<uint8_t>(), replayUpgrades);
			}
		}
		logRestoredById("research topics", dropped, asResearch.size() - restored);
	}

	const nlohmann::ordered_json &jdef = j.at("defaults");
	const auto readDefaults = [&jdef](const char *key, UDWORD (&dst)[MAX_PLAYERS], const auto &stats)
	{
		const nlohmann::ordered_json &arr = jdef.at(key);
		if (!arr.is_array() || arr.size() != MAX_PLAYERS)
		{
			throw StateError("research.defaults size mismatch");
		}
		for (unsigned p = 0; p < MAX_PLAYERS; ++p)
		{
			if (arr[p].is_string())
			{
				const WzString id = WzString::fromUtf8(arr[p].get<std::string>());
				const auto found = std::find_if(stats.begin(), stats.end(), [&id](const auto &s) { return s.id == id; });
				if (found == stats.end())
				{
					debug(LOG_INFO, "research.defaults: %s %s no longer exists, keeping the default of a new game", key, id.toUtf8().c_str());
					continue;
				}
				dst[p] = static_cast<UDWORD>(found - stats.begin());
				continue;
			}
			const UDWORD idx = arr[p].get<UDWORD>();
			// The index is used to index the stat table later. Validate only when stats of this type are
			// loaded (an empty table is the degenerate no-data case, i.e. the headless self-test, where
			// the default is inert and never dereferenced).
			if (!stats.empty() && idx >= stats.size())
			{
				throw StateError("research.defaults component index out of range");
			}
			dst[p] = idx;
		}
	};
	readDefaults("sensor", aDefaultSensor, asSensorStats);
	readDefaults("ecm", aDefaultECM, asECMStats);
	readDefaults("repair", aDefaultRepair, asRepairStats);
}

// MARK: - Section: stat upgrades
// The per-player upgrade tables of every component and structure stat (what research results and scripts
// change through Upgrades[player]), and the research bookkeeping kept next to them.
// Saved as the fields that differ from the stat's base values.
// The structure build limit is part of the same table, but has its own section (limits).
//
// An in-process restore (rewind, replay seek) applies the saved tables and bookkeeping as they are.
// A cold load instead replays the completed research with the stats and research data loaded then
// (replayResearchUpgradeTables), so research results or base stats changed since the save take effect.
// It then adds the remainder that disk saves hold (remainder), what the tables and bookkeeping held beyond that
// replay when the game was saved (upgrades set by scripts, research completed more than once, rounding).
// With the same data, that gives back the saved tables exactly.
// The saved tables then only tell whether the result differs.
// Disk saves also hold the base values they were saved with (base),
// which with the saved tables give the absolute values even where a base value has changed since.
// When the result differs, it's logged and existing droids and structures are adjusted (adjustObjectsToRecomputedUpgrades).
// The self-repair flags are restored either way.

constexpr uint32_t UPGRADES_SECTION_VERSION = 1;

template<typename U, typename F>
static void visitComponentUpgrade(U &u, F &&f)
{
	f("hitpoints", u.hitpoints);
	f("hitpointPct", u.hitpointPct);
}

template<typename U, typename F>
static void visitBodyUpgrade(U &u, F &&f)
{
	visitComponentUpgrade(u, f);
	f("power", u.power);
	f("armour", u.armour);
	f("thermal", u.thermal);
	f("resistance", u.resistance);
}

template<typename U, typename F>
static void visitBrainUpgrade(U &u, F &&f)
{
	visitComponentUpgrade(u, f);
	f("rankThresholds", u.rankThresholds);
	f("maxDroids", u.maxDroids);
	f("maxDroidsMult", u.maxDroidsMult);
}

template<typename U, typename F>
static void visitPropulsionUpgrade(U &u, F &&f)
{
	visitComponentUpgrade(u, f);
	f("hitpointPctOfBody", u.hitpointPctOfBody);
}

template<typename U, typename F>
static void visitRangeUpgrade(U &u, F &&f) // sensor, ECM
{
	visitComponentUpgrade(u, f);
	f("range", u.range);
}

template<typename U, typename F>
static void visitRepairUpgrade(U &u, F &&f)
{
	visitComponentUpgrade(u, f);
	f("repairPoints", u.repairPoints);
}

template<typename U, typename F>
static void visitWeaponUpgrade(U &u, F &&f)
{
	visitComponentUpgrade(u, f);
	f("shortRange", u.shortRange);
	f("maxRange", u.maxRange);
	f("minRange", u.minRange);
	f("hitChance", u.hitChance);
	f("shortHitChance", u.shortHitChance);
	f("firePause", u.firePause);
	f("numRounds", u.numRounds);
	f("reloadTime", u.reloadTime);
	f("damage", u.damage);
	f("empRadius", u.empRadius);
	f("radius", u.radius);
	f("radiusDamage", u.radiusDamage);
	f("periodicalDamage", u.periodicalDamage);
	f("periodicalDamageRadius", u.periodicalDamageRadius);
	f("periodicalDamageTime", u.periodicalDamageTime);
	f("minimumDamage", u.minimumDamage);
	f("fireOnMove", u.fireOnMove);
	f("moveHitPct", u.moveHitPct);
	f("moveFirePausePct", u.moveFirePausePct);
}

template<typename U, typename F>
static void visitConstructUpgrade(U &u, F &&f)
{
	visitComponentUpgrade(u, f);
	f("constructPoints", u.constructPoints);
}

template<typename U, typename F>
static void visitStructureUpgrade(U &u, F &&f) // all but the limit
{
	f("research", u.research);
	f("moduleResearch", u.moduleResearch);
	f("repair", u.repair);
	f("power", u.power);
	f("modulePower", u.modulePower);
	f("production", u.production);
	f("moduleProduction", u.moduleProduction);
	f("rearm", u.rearm);
	f("armour", u.armour);
	f("thermal", u.thermal);
	f("hitpoints", u.hitpoints);
	f("resistance", u.resistance);
}

// An entry per (stat, player) whose upgrades differ from the stat's base: the id, the player and those fields.
template<typename Stats, typename Visit>
static nlohmann::ordered_json writeUpgradeTable(const Stats *stats, size_t count, Visit visit)
{
	std::vector<nlohmann::ordered_json> baseValues;
	nlohmann::ordered_json arr = nlohmann::ordered_json::array();
	for (size_t i = 0; i < count; ++i)
	{
		baseValues.clear();
		visit(stats[i].base, [&baseValues](const char *, const auto &value) { baseValues.emplace_back(value); });
		for (unsigned p = 0; p < MAX_PLAYERS; ++p)
		{
			nlohmann::ordered_json entry;
			size_t field = 0;
			visit(stats[i].upgrade[p], [&](const char *name, const auto &value)
			{
				nlohmann::ordered_json current(value);
				if (current != baseValues[field++])
				{
					if (entry.is_null())
					{
						entry = nlohmann::ordered_json::object();
						entry["id"] = stats[i].id.toUtf8();
						entry["player"] = p;
					}
					entry[name] = std::move(current);
				}
			});
			if (!entry.is_null())
			{
				arr.push_back(std::move(entry));
			}
		}
	}
	return arr;
}

template<typename Stats, typename Visit, typename Reset>
static void readUpgradeTable(const nlohmann::ordered_json &arr, const char *table, Stats *stats, size_t count, Visit visit, Reset resetUpgrade)
{
	if (!arr.is_array())
	{
		throw StateError(std::string("upgrades.") + table + " must be an array");
	}
	for (size_t i = 0; i < count; ++i)
	{
		for (unsigned p = 0; p < MAX_PLAYERS; ++p)
		{
			resetUpgrade(stats[i], p);
		}
	}
	std::unordered_map<std::string, size_t> indexById;
	for (size_t i = 0; i < count; ++i)
	{
		indexById.emplace(stats[i].id.toUtf8(), i);
	}
	for (const nlohmann::ordered_json &entry : arr)
	{
		const std::string id = entry.at("id").get<std::string>();
		const auto found = indexById.find(id);
		if (found == indexById.end())
		{
			continue; // a stat that no longer exists (the availability section logs it)
		}
		const unsigned player = entry.at("player").get<unsigned>();
		if (player >= MAX_PLAYERS)
		{
			throw StateError(std::string("upgrades.") + table + ": player out of range");
		}
		size_t applied = 0;
		visit(stats[found->second].upgrade[player], [&entry, &applied](const char *name, auto &field)
		{
			const auto value = entry.find(name);
			if (value != entry.end())
			{
				field = value->template get<std::remove_reference_t<decltype(field)>>();
				++applied;
			}
		});
		if (applied + 2 != entry.size()) // id, player and known fields only
		{
			throw StateError(std::string("upgrades.") + table + ": unknown upgrade field for " + id);
		}
	}
}

// Calls f(name, stats, count, visit, assign, table) for each upgrade table, in the saved order.
// assign(stat, player, u) sets the player's upgrades of the stat to u
// (for structures all but the limit, which the limits section restores).
// table(tables) is the table's entries in a wzapi::UpgradeTables.
template<typename F>
static void forEachUpgradeTable(F &&f)
{
	const auto assign = [](auto &stats, unsigned p, const auto &u) { stats.upgrade[p] = u; };
	f("Body", asBodyStats.data(), asBodyStats.size(), [](auto &u, auto &&v) { visitBodyUpgrade(u, v); }, assign, [](auto &t) -> auto & { return t.body; });
	f("Brain", asBrainStats.data(), asBrainStats.size(), [](auto &u, auto &&v) { visitBrainUpgrade(u, v); }, assign, [](auto &t) -> auto & { return t.brain; });
	f("Propulsion", asPropulsionStats.data(), asPropulsionStats.size(), [](auto &u, auto &&v) { visitPropulsionUpgrade(u, v); }, assign, [](auto &t) -> auto & { return t.propulsion; });
	f("Sensor", asSensorStats.data(), asSensorStats.size(), [](auto &u, auto &&v) { visitRangeUpgrade(u, v); }, assign, [](auto &t) -> auto & { return t.sensor; });
	f("ECM", asECMStats.data(), asECMStats.size(), [](auto &u, auto &&v) { visitRangeUpgrade(u, v); }, assign, [](auto &t) -> auto & { return t.ecm; });
	f("Repair", asRepairStats.data(), asRepairStats.size(), [](auto &u, auto &&v) { visitRepairUpgrade(u, v); }, assign, [](auto &t) -> auto & { return t.repair; });
	f("Weapon", asWeaponStats.data(), asWeaponStats.size(), [](auto &u, auto &&v) { visitWeaponUpgrade(u, v); }, assign, [](auto &t) -> auto & { return t.weapon; });
	f("Construct", asConstructStats.data(), asConstructStats.size(), [](auto &u, auto &&v) { visitConstructUpgrade(u, v); }, assign, [](auto &t) -> auto & { return t.construct; });
	f("Building", asStructureStats, numStructureStats, [](auto &u, auto &&v) { visitStructureUpgrade(u, v); },
		[](STRUCTURE_STATS &stats, unsigned p, const auto &u)
		{
			const unsigned limit = stats.upgrade[p].limit;
			stats.upgrade[p] = u;
			stats.upgrade[p].limit = limit;
		},
		[](auto &t) -> auto & { return t.structure; });
}

// live minus replayed, for a value of an upgrade field in saved form (an integer or an array of integers).
// Null if they're equal.
static nlohmann::ordered_json upgradeDelta(const nlohmann::ordered_json &live, const nlohmann::ordered_json &replayed)
{
	if (live.is_array())
	{
		nlohmann::ordered_json d = nlohmann::ordered_json::array();
		bool any = false;
		for (size_t x = 0; x < live.size(); ++x)
		{
			const int64_t v = live[x].get<int64_t>() - (x < replayed.size() ? replayed[x].get<int64_t>() : 0);
			any = any || v != 0;
			d.push_back(v);
		}
		return any ? d : nlohmann::ordered_json();
	}
	const int64_t v = live.get<int64_t>() - replayed.get<int64_t>();
	return v != 0 ? nlohmann::ordered_json(v) : nlohmann::ordered_json();
}

template<std::integral T>
static void addUpgradeDelta(T &field, const nlohmann::ordered_json &delta)
{
	static_assert(sizeof(T) < sizeof(int64_t), "upgrade fields are expected to fit in an int64_t with room to add");
	const int64_t v = static_cast<int64_t>(field) + delta.get<int64_t>();
	field = static_cast<T>(std::clamp<int64_t>(v, std::numeric_limits<T>::min(), std::numeric_limits<T>::max()));
}

static void addUpgradeDelta(std::vector<int> &field, const nlohmann::ordered_json &delta)
{
	if (!delta.is_array())
	{
		throw StateError("upgrades.remainder: an array field's difference must be an array");
	}
	for (size_t x = 0; x < field.size() && x < delta.size(); ++x)
	{
		addUpgradeDelta(field[x], delta[x]);
	}
}

// The remainder of a table: an entry per (stat, player) whose live upgrades differ from replayed
// (entry index * MAX_PLAYERS + player), holding the differences of those fields.
template<typename Stats, typename Upgrade, typename Visit>
static nlohmann::ordered_json writeUpgradeRemainderTable(const Stats *stats, size_t count, const std::vector<Upgrade> &replayed, Visit visit)
{
	std::vector<nlohmann::ordered_json> replayedValues;
	nlohmann::ordered_json arr = nlohmann::ordered_json::array();
	for (size_t i = 0; i < count; ++i)
	{
		for (unsigned p = 0; p < MAX_PLAYERS; ++p)
		{
			replayedValues.clear();
			visit(replayed[i * MAX_PLAYERS + p], [&replayedValues](const char *, const auto &value) { replayedValues.emplace_back(value); });
			nlohmann::ordered_json entry;
			size_t field = 0;
			visit(stats[i].upgrade[p], [&](const char *name, const auto &value)
			{
				nlohmann::ordered_json d = upgradeDelta(nlohmann::ordered_json(value), replayedValues[field++]);
				if (!d.is_null())
				{
					if (entry.is_null())
					{
						entry = nlohmann::ordered_json::object();
						entry["id"] = stats[i].id.toUtf8();
						entry["player"] = p;
					}
					entry[name] = std::move(d);
				}
			});
			if (!entry.is_null())
			{
				arr.push_back(std::move(entry));
			}
		}
	}
	return arr;
}

// Adds a table's remainder to replayed (entry index * MAX_PLAYERS + player), skipping stats that no longer exist.
template<typename Stats, typename Upgrade, typename Visit>
static void addUpgradeRemainderTable(const nlohmann::ordered_json &arr, const char *table, const Stats *stats, size_t count, std::vector<Upgrade> &replayed, Visit visit)
{
	if (!arr.is_array())
	{
		throw StateError(std::string("upgrades.remainder.") + table + " must be an array");
	}
	std::unordered_map<std::string, size_t> indexById;
	for (size_t i = 0; i < count; ++i)
	{
		indexById.emplace(stats[i].id.toUtf8(), i);
	}
	for (const nlohmann::ordered_json &entry : arr)
	{
		const std::string id = entry.at("id").get<std::string>();
		const auto found = indexById.find(id);
		if (found == indexById.end())
		{
			continue;
		}
		const unsigned player = entry.at("player").get<unsigned>();
		if (player >= MAX_PLAYERS)
		{
			throw StateError(std::string("upgrades.remainder.") + table + ": player out of range");
		}
		size_t applied = 0;
		visit(replayed[found->second * MAX_PLAYERS + player], [&entry, &applied](const char *name, auto &field)
		{
			const auto delta = entry.find(name);
			if (delta != entry.end())
			{
				addUpgradeDelta(field, *delta);
				++applied;
			}
		});
		if (applied + 2 != entry.size()) // id, player and known fields only
		{
			throw StateError(std::string("upgrades.remainder.") + table + ": unknown upgrade field for " + id);
		}
	}
}

// live minus replayed per key of a bookkeeping map (key -> integer), null for a key only replayed has.
// Adding them to replayed gives back live exactly.
template<typename Map>
static nlohmann::ordered_json bookkeepingDelta(const Map &live, const Map &replayed)
{
	nlohmann::ordered_json d = nlohmann::ordered_json::object();
	for (const auto &kv : live)
	{
		const auto found = replayed.find(kv.first);
		if (found == replayed.end() || found->second != kv.second)
		{
			d[kv.first] = static_cast<int64_t>(kv.second) - (found == replayed.end() ? 0 : static_cast<int64_t>(found->second));
		}
	}
	for (const auto &kv : replayed)
	{
		if (live.find(kv.first) == live.end())
		{
			d[kv.first] = nullptr;
		}
	}
	return d;
}

template<typename Map>
static void addBookkeepingDelta(Map &map, const nlohmann::ordered_json &delta)
{
	using Value = typename Map::mapped_type;
	if (!delta.is_object())
	{
		throw StateError("upgrades.remainder: a bookkeeping difference must be an object");
	}
	for (auto it = delta.begin(); it != delta.end(); ++it)
	{
		if (it.value().is_null())
		{
			map.erase(it.key());
			continue;
		}
		Value &value = map[it.key()];
		const int64_t v = static_cast<int64_t>(value) + it.value().get<int64_t>();
		value = static_cast<Value>(std::clamp<int64_t>(v, std::numeric_limits<Value>::min(), std::numeric_limits<Value>::max()));
	}
}

// The remainder of one player's bookkeeping (empty if none)
static nlohmann::ordered_json writeBookkeepingRemainder(const ResearchUpgradeBookkeeping &live, const ResearchUpgradeBookkeeping &replayed)
{
	nlohmann::ordered_json j = nlohmann::ordered_json::object();
	const auto add = [&j](const char *name, nlohmann::ordered_json d) { if (!d.empty()) { j[name] = std::move(d); } };
	add("armourUpgrades", bookkeepingDelta(live.numBodyClassArmourUpgrades, replayed.numBodyClassArmourUpgrades));
	add("thermalUpgrades", bookkeepingDelta(live.numBodyClassThermalUpgrades, replayed.numBodyClassThermalUpgrades));
	add("weaponImpactUpgrades", bookkeepingDelta(live.numWeaponImpactClassUpgrades, replayed.numWeaponImpactClassUpgrades));
	nlohmann::ordered_json raw = nlohmann::ordered_json::object();
	static const std::map<std::string, int64_t> none;
	for (const auto &comp : live.rawUpgradeChange)
	{
		const auto found = replayed.rawUpgradeChange.find(comp.first);
		nlohmann::ordered_json d = bookkeepingDelta(comp.second, found == replayed.rawUpgradeChange.end() ? none : found->second);
		if (!d.empty() || found == replayed.rawUpgradeChange.end())
		{
			raw[comp.first] = std::move(d);
		}
	}
	for (const auto &comp : replayed.rawUpgradeChange)
	{
		if (live.rawUpgradeChange.find(comp.first) == live.rawUpgradeChange.end())
		{
			raw[comp.first] = nullptr;
		}
	}
	add("rawUpgradeChange", std::move(raw));
	return j;
}

static void addBookkeepingRemainder(ResearchUpgradeBookkeeping &b, const nlohmann::ordered_json &j)
{
	if (j.contains("armourUpgrades")) { addBookkeepingDelta(b.numBodyClassArmourUpgrades, j.at("armourUpgrades")); }
	if (j.contains("thermalUpgrades")) { addBookkeepingDelta(b.numBodyClassThermalUpgrades, j.at("thermalUpgrades")); }
	if (j.contains("weaponImpactUpgrades")) { addBookkeepingDelta(b.numWeaponImpactClassUpgrades, j.at("weaponImpactUpgrades")); }
	if (j.contains("rawUpgradeChange"))
	{
		const nlohmann::ordered_json &raw = j.at("rawUpgradeChange");
		if (!raw.is_object())
		{
			throw StateError("upgrades.remainder: rawUpgradeChange must be an object");
		}
		for (auto it = raw.begin(); it != raw.end(); ++it)
		{
			if (it.value().is_null())
			{
				b.rawUpgradeChange.erase(it.key());
			}
			else
			{
				addBookkeepingDelta(b.rawUpgradeChange[it.key()], it.value());
			}
		}
	}
}

// Disk saves: the remainder (the completed research is replayed into separate tables, not the game's)
static nlohmann::ordered_json writeUpgradeRemainder()
{
	wzapi::UpgradeTables replayed = wzapi::UpgradeTables::fromBase();
	std::vector<ResearchUpgradeBookkeeping> replayedBookkeeping;
	replayResearchUpgradeTables(replayed, replayedBookkeeping);

	nlohmann::ordered_json j = nlohmann::ordered_json::object();
	nlohmann::ordered_json tables = nlohmann::ordered_json::object();
	forEachUpgradeTable([&tables, &replayed](const char *name, const auto *stats, size_t count, auto visit, auto, auto table)
	{
		nlohmann::ordered_json arr = writeUpgradeRemainderTable(stats, count, table(replayed), visit);
		if (!arr.empty())
		{
			tables[name] = std::move(arr);
		}
	});
	j["tables"] = std::move(tables);
	nlohmann::ordered_json players = nlohmann::ordered_json::array();
	for (unsigned p = 0; p < MAX_PLAYERS; ++p)
	{
		nlohmann::ordered_json jp = writeBookkeepingRemainder(getResearchUpgradeBookkeeping(p), replayedBookkeeping[p]);
		if (!jp.empty())
		{
			nlohmann::ordered_json entry = nlohmann::ordered_json::object();
			entry["player"] = p;
			entry.update(jp);
			players.push_back(std::move(entry));
		}
	}
	j["players"] = std::move(players);
	return j;
}

// Disk saves: the base values of every stat, an entry per stat with its id and all the fields
template<typename Stats, typename Visit>
static nlohmann::ordered_json writeUpgradeBaseTable(const Stats *stats, size_t count, Visit visit)
{
	nlohmann::ordered_json arr = nlohmann::ordered_json::array();
	for (size_t i = 0; i < count; ++i)
	{
		nlohmann::ordered_json entry = nlohmann::ordered_json::object();
		entry["id"] = stats[i].id.toUtf8();
		visit(stats[i].base, [&entry](const char *name, const auto &value) { entry[name] = value; });
		arr.push_back(std::move(entry));
	}
	return arr;
}

// Reads the absolute upgrade tables a savegame held into saved (from wzapi::UpgradeTables::fromBase()):
// its base values (arrBase), with the saved fields that differ from them (arr) on top.
// arrBase is an array of writeUpgradeBaseTable entries, or null for a savegame without them
// (the base values of the data loaded now then stand in).
// Stats that no longer exist are skipped, and stats added since keep the base values loaded now.
template<typename Stats, typename Visit, typename Table>
static void readSavedUpgradeTable(const nlohmann::ordered_json &arr, const nlohmann::ordered_json *arrBase, const char *table,
	const Stats *stats, size_t count, Table &saved, Visit visit)
{
	std::unordered_map<std::string, size_t> indexById;
	for (size_t i = 0; i < count; ++i)
	{
		indexById.emplace(stats[i].id.toUtf8(), i);
	}
	const auto indexOf = [&indexById](const nlohmann::ordered_json &entry)
	{
		const auto found = indexById.find(entry.at("id").get<std::string>());
		return found != indexById.end() ? found->second : SIZE_MAX;
	};
	const auto apply = [&visit](auto &u, const nlohmann::ordered_json &entry)
	{
		visit(u, [&entry](const char *name, auto &field)
		{
			const auto value = entry.find(name);
			if (value != entry.end())
			{
				field = value->template get<std::remove_reference_t<decltype(field)>>();
			}
		});
	};
	if (arrBase != nullptr)
	{
		if (!arrBase->is_array())
		{
			throw StateError(std::string("upgrades.base.") + table + " must be an array");
		}
		for (const nlohmann::ordered_json &entry : *arrBase)
		{
			const size_t i = indexOf(entry);
			if (i == SIZE_MAX)
			{
				continue;
			}
			for (unsigned p = 0; p < MAX_PLAYERS; ++p)
			{
				apply(saved[i * MAX_PLAYERS + p], entry);
			}
		}
	}
	if (!arr.is_array())
	{
		throw StateError(std::string("upgrades.") + table + " must be an array");
	}
	for (const nlohmann::ordered_json &entry : arr)
	{
		const unsigned p = entry.at("player").get<unsigned>();
		if (p >= MAX_PLAYERS)
		{
			throw StateError(std::string("upgrades.") + table + ": player out of range");
		}
		const size_t i = indexOf(entry);
		if (i != SIZE_MAX)
		{
			apply(saved[i * MAX_PLAYERS + p], entry);
		}
	}
}

// The number of upgrade values (stat, player, field) that differ between two tables of a wzapi::UpgradeTables
template<typename Table, typename Visit>
static size_t countUpgradeTableDifferences(const Table &a, const Table &b, Visit visit)
{
	size_t differences = 0;
	std::vector<nlohmann::ordered_json> values;
	for (size_t k = 0; k < a.size(); ++k)
	{
		values.clear();
		visit(a[k], [&values](const char *, const auto &value) { values.emplace_back(value); });
		size_t field = 0;
		visit(b[k], [&](const char *, const auto &value)
		{
			if (nlohmann::ordered_json(value) != values[field++])
			{
				++differences;
			}
		});
	}
	return differences;
}

static nlohmann::ordered_json writeUpgrades(bool forSavegame)
{
	nlohmann::ordered_json j = nlohmann::ordered_json::object();
	j["version"] = UPGRADES_SECTION_VERSION;

	nlohmann::ordered_json jtables = nlohmann::ordered_json::object();
	forEachUpgradeTable([&jtables](const char *name, const auto *stats, size_t count, auto visit, auto, auto)
	{
		jtables[name] = writeUpgradeTable(stats, count, visit);
	});
	j["tables"] = std::move(jtables);

	nlohmann::ordered_json jplayers = nlohmann::ordered_json::array();
	for (unsigned p = 0; p < MAX_PLAYERS; ++p)
	{
		const ResearchUpgradeBookkeeping b = getResearchUpgradeBookkeeping(p);
		nlohmann::ordered_json jp = nlohmann::ordered_json::object();
		jp["selfRepair"] = selfRepairEnabled(static_cast<UBYTE>(p));
		jp["armourUpgrades"] = b.numBodyClassArmourUpgrades;
		jp["thermalUpgrades"] = b.numBodyClassThermalUpgrades;
		jp["weaponImpactUpgrades"] = b.numWeaponImpactClassUpgrades;
		jp["rawUpgradeChange"] = b.rawUpgradeChange;
		jplayers.push_back(std::move(jp));
	}
	j["players"] = std::move(jplayers);
	if (forSavegame)
	{
		j["remainder"] = writeUpgradeRemainder();
		nlohmann::ordered_json jbase = nlohmann::ordered_json::object();
		forEachUpgradeTable([&jbase](const char *name, const auto *stats, size_t count, auto visit, auto, auto)
		{
			jbase[name] = writeUpgradeBaseTable(stats, count, visit);
		});
		j["base"] = std::move(jbase);
	}
	return j;
}

// What a cold load's recompute changed, for adjustObjectsToRecomputedUpgrades once the objects are restored
struct RecomputedUpgrades
{
	bool changed = false;     // the recomputed tables differ from the saved ones
	bool withoutBase = false; // the savegame has no base values (a change of only base values can't be seen)
	std::vector<uint32_t> oldStructureHitpoints;  // saved maxima, index * MAX_PLAYERS + player (if changed)
	std::vector<uint32_t> oldStructureResistance; // saved maxima, index * MAX_PLAYERS + player (if changed)
};

// recompute: a cold load (see the section comment)
static RecomputedUpgrades readUpgrades(const nlohmann::ordered_json &j, uint32_t version, bool recompute)
{
	if (version != UPGRADES_SECTION_VERSION)
	{
		throw StateError("unsupported upgrades section version");
	}

	const nlohmann::ordered_json &jtables = j.at("tables");
	const nlohmann::ordered_json &jplayers = j.at("players");
	if (!jplayers.is_array() || jplayers.size() != MAX_PLAYERS)
	{
		throw StateError("upgrades.players must have MAX_PLAYERS entries");
	}
	for (unsigned p = 0; p < MAX_PLAYERS; ++p)
	{
		setSelfRepairEnabled(static_cast<UBYTE>(p), jplayers[p].at("selfRepair").get<bool>());
	}

	if (!recompute)
	{
		forEachUpgradeTable([&jtables](const char *name, auto *stats, size_t count, auto visit, auto assign, auto)
		{
			readUpgradeTable(jtables.at(name), name, stats, count, visit, [&assign](auto &stat, unsigned p) { assign(stat, p, stat.base); });
		});
		for (unsigned p = 0; p < MAX_PLAYERS; ++p)
		{
			const nlohmann::ordered_json &jp = jplayers[p];
			ResearchUpgradeBookkeeping b;
			b.numBodyClassArmourUpgrades = jp.at("armourUpgrades").get<std::map<std::string, uint32_t>>();
			b.numBodyClassThermalUpgrades = jp.at("thermalUpgrades").get<std::map<std::string, uint32_t>>();
			b.numWeaponImpactClassUpgrades = jp.at("weaponImpactUpgrades").get<std::map<std::string, uint32_t>>();
			b.rawUpgradeChange = jp.at("rawUpgradeChange").get<std::map<std::string, std::map<std::string, int64_t>>>();
			setResearchUpgradeBookkeeping(p, b);
		}
		return RecomputedUpgrades();
	}

	// Replay the completed research with the data loaded now, from the base values
	wzapi::UpgradeTables tables = wzapi::UpgradeTables::fromBase();
	std::vector<ResearchUpgradeBookkeeping> bookkeeping;
	replayResearchUpgradeTables(tables, bookkeeping);

	// Add what the saving game held beyond that replay
	const bool hasRemainder = j.contains("remainder");
	if (hasRemainder)
	{
		const nlohmann::ordered_json &rem = j.at("remainder");
		const nlohmann::ordered_json &remTables = rem.at("tables");
		if (!remTables.is_object())
		{
			throw StateError("upgrades.remainder.tables must be an object");
		}
		forEachUpgradeTable([&remTables, &tables](const char *name, const auto *stats, size_t count, auto visit, auto, auto table)
		{
			if (remTables.contains(name))
			{
				addUpgradeRemainderTable(remTables.at(name), name, stats, count, table(tables), visit);
			}
		});
		for (const nlohmann::ordered_json &entry : rem.at("players"))
		{
			const unsigned p = entry.at("player").get<unsigned>();
			if (p >= MAX_PLAYERS)
			{
				throw StateError("upgrades.remainder.players: player out of range");
			}
			addBookkeepingRemainder(bookkeeping[p], entry);
		}
	}

	// Into the game
	forEachUpgradeTable([&tables](const char *, auto *stats, size_t count, auto, auto assign, auto table)
	{
		const auto &t = table(tables);
		for (size_t i = 0; i < count; ++i)
		{
			for (unsigned p = 0; p < MAX_PLAYERS; ++p)
			{
				assign(stats[i], p, t[i * MAX_PLAYERS + p]);
			}
		}
	});
	for (unsigned p = 0; p < MAX_PLAYERS; ++p)
	{
		setResearchUpgradeBookkeeping(p, bookkeeping[p]);
	}

	// The saved tables, only to tell whether the result differs from them (the stats or research data changed)
	const nlohmann::ordered_json *jbase = j.contains("base") ? &j.at("base") : nullptr;
	if (jbase != nullptr && !jbase->is_object())
	{
		throw StateError("upgrades.base must be an object");
	}
	wzapi::UpgradeTables saved = wzapi::UpgradeTables::fromBase();
	size_t differences = 0;
	forEachUpgradeTable([&](const char *name, const auto *stats, size_t count, auto visit, auto, auto table)
	{
		const nlohmann::ordered_json *arrBase = jbase != nullptr ? &jbase->at(name) : nullptr;
		readSavedUpgradeTable(jtables.at(name), arrBase, name, stats, count, table(saved), visit);
		differences += countUpgradeTableDifferences(table(saved), table(tables), visit);
	});
	RecomputedUpgrades result;
	result.withoutBase = jbase == nullptr;
	if (differences > 0)
	{
		debug(LOG_INFO, "Research upgrades recomputed with the current stats and research data: %zu upgrade value(s) differ from this savegame"
			" (the data changed since it was saved%s)", differences,
			hasRemainder ? "" : ", or scripts had set upgrades, which this savegame doesn't record");
		result.changed = true;
		result.oldStructureHitpoints.reserve(saved.structure.size());
		result.oldStructureResistance.reserve(saved.structure.size());
		for (const auto &u : saved.structure)
		{
			result.oldStructureHitpoints.push_back(u.hitpoints);
			result.oldStructureResistance.push_back(u.resistance);
		}
	}
	return result;
}

// After a cold load whose recomputed upgrades differ from the saved ones,
// the restored droids and structures have maxima the recomputed tables no longer match.
// Brings them in line as if the data had always been so:
// - the new maximum hitpoints, keeping the same fraction of hitpoints (droidRescaleBodyToUpgrades)
// - the new maximum resistance where it went up (as research does), and no more than it where it went down
// For a savegame without the base values, only caps structures at their maximum hitpoints and resistance.
static void adjustObjectsToRecomputedUpgrades(const RecomputedUpgrades &r)
{
	unsigned droids = 0;
	unsigned structures = 0;
	unsigned resistance = 0;
	for (unsigned p = 0; p < MAX_PLAYERS; ++p)
	{
		if (r.changed)
		{
			for (auto *list : {&gameWorld.objects.droids[p], &mission.gameWorld.objects.droids[p], &apsLimboDroids[p]})
			{
				for (DROID *psDroid : *list)
				{
					droids += droidRescaleBodyToUpgrades(psDroid);
				}
			}
		}
		for (auto *list : {&gameWorld.objects.structures[p], &mission.gameWorld.objects.structures[p]})
		{
			for (STRUCTURE *psStruct : *list)
			{
				const size_t k = static_cast<size_t>(psStruct->pStructureType - asStructureStats) * MAX_PLAYERS + psStruct->player;
				const uint32_t newMax = psStruct->structureBody();
				const uint32_t oldMax = r.changed ? r.oldStructureHitpoints[k] : newMax;
				uint32_t body = psStruct->body;
				if (oldMax != newMax && oldMax > 0)
				{
					body = static_cast<uint32_t>(std::clamp<uint64_t>(static_cast<uint64_t>(body) * newMax / oldMax, body > 0 ? 1 : 0, newMax));
				}
				else if (r.withoutBase)
				{
					body = std::min(body, newMax);
				}
				if (body != psStruct->body)
				{
					psStruct->body = body;
					++structures;
				}
				const int newResistance = static_cast<int>(structureResistance(psStruct->pStructureType, psStruct->player));
				const int oldResistance = r.changed ? static_cast<int>(r.oldStructureResistance[k]) : newResistance;
				int res = psStruct->resistance;
				if (newResistance > oldResistance)
				{
					res = newResistance;
				}
				else if (newResistance < oldResistance || r.withoutBase)
				{
					res = std::min(res, newResistance);
				}
				if (res != psStruct->resistance)
				{
					psStruct->resistance = res;
					++resistance;
				}
			}
		}
	}
	if (droids > 0 || structures > 0 || resistance > 0)
	{
		debug(LOG_INFO, "Adjusted existing objects to the recomputed research upgrades: %u droid(s) and %u structure(s) to their new"
			" maximum hitpoints, %u structure(s) to their new maximum resistance",
			droids, structures, resistance);
	}
}

// MARK: - Section: component / structure-type availability
// Stored by ID, like the research section (version 1, by position, is still read).

constexpr uint32_t AVAILABILITY_SECTION_VERSION = 2;

// Stat i of component type c
static const COMPONENT_STATS &compStatsAt(unsigned c, size_t i)
{
	switch (c)
	{
	case COMP_BODY:       return asBodyStats[i];
	case COMP_BRAIN:      return asBrainStats[i];
	case COMP_PROPULSION: return asPropulsionStats[i];
	case COMP_REPAIRUNIT: return asRepairStats[i];
	case COMP_ECM:        return asECMStats[i];
	case COMP_SENSOR:     return asSensorStats[i];
	case COMP_CONSTRUCT:  return asConstructStats[i];
	case COMP_WEAPON:     return asWeaponStats[i];
	default:              throw StateError("unknown component type");
	}
}

// An entry per stat: its ID and a per-player array of value(stat, player)
template<typename Id, typename Value>
static nlohmann::ordered_json writePerPlayerById(size_t count, Id id, Value value)
{
	nlohmann::ordered_json arr = nlohmann::ordered_json::array();
	for (size_t i = 0; i < count; ++i)
	{
		nlohmann::ordered_json jplayers = nlohmann::ordered_json::array();
		for (unsigned p = 0; p < MAX_PLAYERS; ++p)
		{
			jplayers.push_back(value(i, p));
		}
		nlohmann::ordered_json entry = nlohmann::ordered_json::object();
		entry["id"] = id(i);
		entry["players"] = std::move(jplayers);
		arr.push_back(std::move(entry));
	}
	return arr;
}

// Reads writePerPlayerById entries: assign(stat, player, value) for each stat the data loaded has.
// Returns the number of entries dropped and of stats not in the savegame.
template<typename Id, typename Assign>
static std::pair<size_t, size_t> readPerPlayerById(const nlohmann::ordered_json &arr, const char *section, size_t count, Id id, Assign assign)
{
	if (!arr.is_array())
	{
		throw StateError(std::string(section) + " must be an array");
	}
	std::unordered_map<std::string, size_t> indexById;
	indexById.reserve(count);
	for (size_t i = 0; i < count; ++i)
	{
		indexById.emplace(id(i), i);
	}
	size_t restored = 0;
	size_t dropped = 0;
	for (const nlohmann::ordered_json &entry : arr)
	{
		const auto found = indexById.find(entry.at("id").get<std::string>());
		if (found == indexById.end())
		{
			++dropped;
			continue;
		}
		++restored;
		const nlohmann::ordered_json &jplayers = perPlayerArray(entry, "players", section);
		for (unsigned p = 0; p < MAX_PLAYERS; ++p)
		{
			assign(found->second, p, jplayers[p]);
		}
	}
	return {dropped, count - restored};
}

static nlohmann::ordered_json writeAvailability()
{
	nlohmann::ordered_json j = nlohmann::ordered_json::object();
	j["version"] = AVAILABILITY_SECTION_VERSION;

	nlohmann::ordered_json jcomp = nlohmann::ordered_json::array();
	for (unsigned c = 0; c < COMP_NUMCOMPONENTS; ++c)
	{
		jcomp.push_back(writePerPlayerById(compStatCount(c), [c](size_t i) { return compStatsAt(c, i).id.toUtf8(); },
			[c](size_t i, unsigned p) { return apCompLists[p][c][i]; }));
	}
	j["comp"] = std::move(jcomp);
	j["structType"] = writePerPlayerById(numStructureStats, [](size_t i) { return asStructureStats[i].id.toUtf8(); },
		[](size_t i, unsigned p) { return apStructTypeLists[p][i]; });

	return j;
}

static void readAvailability(const nlohmann::ordered_json &j, uint32_t version)
{
	if (version != 1 && version != AVAILABILITY_SECTION_VERSION)
	{
		throw StateError("unsupported availability section version");
	}

	if (version == 1)
	{
		const nlohmann::ordered_json &jcomp = j.at("comp");
		if (!jcomp.is_array() || jcomp.size() != MAX_PLAYERS)
		{
			throw StateError("availability.comp must have MAX_PLAYERS entries");
		}
		for (unsigned p = 0; p < MAX_PLAYERS; ++p)
		{
			const nlohmann::ordered_json &jplayer = jcomp[p];
			if (!jplayer.is_array() || jplayer.size() != COMP_NUMCOMPONENTS)
			{
				throw StateError("availability.comp player entry size mismatch");
			}
			for (unsigned c = 0; c < COMP_NUMCOMPONENTS; ++c)
			{
				const nlohmann::ordered_json &jlist = jplayer[c];
				const size_t count = compStatCount(c);
				if (!jlist.is_array() || jlist.size() != count)
				{
					throw StateError("availability.comp list size mismatch (different stats/mods?)");
				}
				for (size_t i = 0; i < count; ++i)
				{
					apCompLists[p][c][i] = jlist[i].get<uint8_t>();
				}
			}
		}

		const nlohmann::ordered_json &jstruct = j.at("structType");
		if (!jstruct.is_array() || jstruct.size() != MAX_PLAYERS)
		{
			throw StateError("availability.structType must have MAX_PLAYERS entries");
		}
		for (unsigned p = 0; p < MAX_PLAYERS; ++p)
		{
			const nlohmann::ordered_json &jlist = jstruct[p];
			if (!jlist.is_array() || jlist.size() != numStructureStats)
			{
				throw StateError("availability.structType list size mismatch (different stats/mods?)");
			}
			for (unsigned i = 0; i < numStructureStats; ++i)
			{
				apStructTypeLists[p][i] = jlist[i].get<uint8_t>();
			}
		}
		return;
	}

	const nlohmann::ordered_json &jcomp = j.at("comp");
	if (!jcomp.is_array() || jcomp.size() != COMP_NUMCOMPONENTS)
	{
		throw StateError("availability.comp must have COMP_NUMCOMPONENTS entries");
	}
	size_t compDropped = 0;
	size_t compAdded = 0;
	for (unsigned c = 0; c < COMP_NUMCOMPONENTS; ++c)
	{
		const auto changed = readPerPlayerById(jcomp[c], "availability.comp", compStatCount(c),
			[c](size_t i) { return compStatsAt(c, i).id.toUtf8(); },
			[c](size_t i, unsigned p, const nlohmann::ordered_json &v) { apCompLists[p][c][i] = v.get<uint8_t>(); });
		compDropped += changed.first;
		compAdded += changed.second;
	}
	logRestoredById("components", compDropped, compAdded);
	const auto structChanged = readPerPlayerById(j.at("structType"), "availability.structType", numStructureStats,
		[](size_t i) { return asStructureStats[i].id.toUtf8(); },
		[](size_t i, unsigned p, const nlohmann::ordered_json &v) { apStructTypeLists[p][i] = v.get<uint8_t>(); });
	logRestoredById("structures", structChanged.first, structChanged.second);
}

// MARK: - Section: limits
// Authoritative caps only. Per-structure curCount is derivable from the object lists and
// is rebuilt in a later phase, so it is not serialized here.
// The structure limits are stored by ID, like the research section (version 1, by position, is still read).

constexpr uint32_t LIMITS_SECTION_VERSION = 2;

static nlohmann::ordered_json writeLimits()
{
	nlohmann::ordered_json j = nlohmann::ordered_json::object();
	j["version"] = LIMITS_SECTION_VERSION;

	nlohmann::ordered_json jdroid = nlohmann::ordered_json::array();
	nlohmann::ordered_json jcmd = nlohmann::ordered_json::array();
	nlohmann::ordered_json jconstr = nlohmann::ordered_json::array();
	for (unsigned p = 0; p < MAX_PLAYERS; ++p)
	{
		jdroid.push_back(getMaxDroids(p));
		jcmd.push_back(getMaxCommanders(p));
		jconstr.push_back(getMaxConstructors(p));
	}
	j["maxDroids"] = std::move(jdroid);
	j["maxCommanders"] = std::move(jcmd);
	j["maxConstructors"] = std::move(jconstr);

	// Per-structure-type, per-player build limit (the live, possibly-upgraded value).
	j["structLimits"] = writePerPlayerById(numStructureStats, [](size_t i) { return asStructureStats[i].id.toUtf8(); },
		[](size_t i, unsigned p) { return asStructureStats[i].upgrade[p].limit; });

	return j;
}

static void readLimits(const nlohmann::ordered_json &j, uint32_t version)
{
	if (version != 1 && version != LIMITS_SECTION_VERSION)
	{
		throw StateError("unsupported limits section version");
	}

	const auto readPerPlayer = [&j](const char *key, void (*setter)(UDWORD, int))
	{
		const nlohmann::ordered_json &arr = j.at(key);
		if (!arr.is_array() || arr.size() != MAX_PLAYERS)
		{
			throw StateError("limits per-player array size mismatch");
		}
		for (unsigned p = 0; p < MAX_PLAYERS; ++p)
		{
			setter(p, arr[p].get<int>());
		}
	};
	readPerPlayer("maxDroids", setMaxDroids);
	readPerPlayer("maxCommanders", setMaxCommanders);
	readPerPlayer("maxConstructors", setMaxConstructors);

	const nlohmann::ordered_json &jstructLimits = j.at("structLimits");
	if (version == 1)
	{
		if (!jstructLimits.is_array() || jstructLimits.size() != numStructureStats)
		{
			throw StateError("limits.structLimits size mismatch (different stats/mods?)");
		}
		for (unsigned i = 0; i < numStructureStats; ++i)
		{
			const nlohmann::ordered_json &row = jstructLimits[i];
			if (!row.is_array() || row.size() != MAX_PLAYERS)
			{
				throw StateError("limits.structLimits row size mismatch");
			}
			for (unsigned p = 0; p < MAX_PLAYERS; ++p)
			{
				asStructureStats[i].upgrade[p].limit = row[p].get<uint32_t>();
			}
		}
		return;
	}
	// (the availability section logs structures added or removed)
	readPerPlayerById(jstructLimits, "limits.structLimits", numStructureStats,
		[](size_t i) { return asStructureStats[i].id.toUtf8(); },
		[](size_t i, unsigned p, const nlohmann::ordered_json &v) { asStructureStats[i].upgrade[p].limit = v.get<uint32_t>(); });
}

// MARK: - Section: droid templates
// Reuses the engine's own per-template JSON (saveTemplateWithDefaultParts/loadTemplateCommon),
// which lowers components to stat ids, plus the per-template bookkeeping fields.

constexpr uint32_t TEMPLATES_SECTION_VERSION = 1;

// One template, as stored in the templates section and (inline) by factories / production runs that build a
// template the player has since replaced.
static nlohmann::ordered_json writeTemplateRecord(const DROID_TEMPLATE *psTempl)
{
	// saveTemplateWithDefaultParts' keys (in its std::map order, as converting it would give), then ours.
	nlohmann::json common = saveTemplateWithDefaultParts(psTempl);
	nlohmann::ordered_json jt = nlohmann::ordered_json::object();
	auto &entries = jt.get_ref<nlohmann::ordered_json::object_t &>();
	entries.reserve(common.size() + 6);
	for (auto &item : common.get_ref<nlohmann::json::object_t &>())
	{
		entries.emplace_back(item.first, nlohmann::ordered_json(std::move(item.second)));
	}
	// The stats id is what map-placed droids resolve against
	jt["id"] = psTempl->id.toUtf8();
	jt["multiPlayerID"] = psTempl->multiPlayerID;
	jt["enabled"] = psTempl->enabled;
	jt["stored"] = psTempl->stored;
	jt["prefab"] = psTempl->prefab;
	jt["hidden"] = psTempl->hidden;
	return jt;
}

static std::unique_ptr<DROID_TEMPLATE> readTemplateRecord(const nlohmann::ordered_json &jt)
{
	auto psTempl = std::make_unique<DROID_TEMPLATE>();
	if (!loadTemplateCommon(jt, *psTempl))
	{
		throw StateError("template contains an unknown component (different stats/mods?)");
	}
	truncateTemplateName(psTempl->name);
	psTempl->id = WzString::fromUtf8(jt.value("id", std::string()));
	psTempl->multiPlayerID = jt.at("multiPlayerID").get<uint32_t>();
	psTempl->enabled = jt.at("enabled").get<bool>();
	psTempl->stored = jt.at("stored").get<bool>();
	psTempl->prefab = jt.at("prefab").get<bool>();
	psTempl->hidden = jt.value("hidden", false);
	return psTempl;
}

// A reference from something `player` owns (a factory, or the production run) to a template, stored by id.
// A template that is not the player's current one with that id (replaced while queued or being built, kept in
// replacedDroidTemplates) is stored inline, so the restored reference builds the same droid.
static void writeTemplateRef(nlohmann::ordered_json &j, unsigned player, const DROID_TEMPLATE *psTempl)
{
	j["templateId"] = psTempl->multiPlayerID;
	if (player >= MAX_PLAYERS || findPlayerTemplateById(static_cast<int>(player), psTempl->multiPlayerID) != psTempl)
	{
		j["template"] = writeTemplateRecord(psTempl);
	}
}

// Resolve a reference written by writeTemplateRef, against the templates of the player that holds it. Saves
// written before templates were looked up by owner resolve against any player's template with the id.
static DROID_TEMPLATE *readTemplateRef(const nlohmann::ordered_json &j, unsigned player)
{
	if (j.contains("template"))
	{
		if (player >= MAX_PLAYERS)
		{
			throw StateError("inline template for an invalid player");
		}
		return addReplacedTemplate(static_cast<int>(player), readTemplateRecord(j.at("template")));
	}
	const uint32_t tid = j.at("templateId").get<uint32_t>();
	DROID_TEMPLATE *psTempl = (player < MAX_PLAYERS) ? findPlayerTemplateById(static_cast<int>(player), tid) : nullptr;
	return (psTempl != nullptr) ? psTempl : getTemplateFromMultiPlayerID(tid);
}

static nlohmann::ordered_json writeTemplates()
{
	nlohmann::ordered_json j = nlohmann::ordered_json::object();
	j["version"] = TEMPLATES_SECTION_VERSION;

	nlohmann::ordered_json jplayers = nlohmann::ordered_json::array();
	for (unsigned p = 0; p < MAX_PLAYERS; ++p)
	{
		nlohmann::ordered_json jlist = nlohmann::ordered_json::array();
		// enumerateTemplates iterates droidTemplates[p] (a std::map keyed by multiPlayerID),
		// so iteration order is deterministic.
		enumerateTemplates(p, [&jlist](DROID_TEMPLATE *psTempl)
		{
			jlist.push_back(writeTemplateRecord(psTempl));
			return true;
		});
		jplayers.push_back(std::move(jlist));
	}
	j["players"] = std::move(jplayers);
	return j;
}

static void readTemplates(const nlohmann::ordered_json &j, uint32_t version)
{
	if (version != TEMPLATES_SECTION_VERSION)
	{
		throw StateError("unsupported templates section version");
	}

	const nlohmann::ordered_json &jplayers = j.at("players");
	if (!jplayers.is_array() || jplayers.size() != MAX_PLAYERS)
	{
		throw StateError("templates.players must have MAX_PLAYERS entries");
	}
	for (unsigned p = 0; p < MAX_PLAYERS; ++p)
	{
		const nlohmann::ordered_json &jlist = jplayers[p];
		if (!jlist.is_array())
		{
			throw StateError("templates.players entry must be an array");
		}
		clearTemplates(p);
		for (const nlohmann::ordered_json &jt : jlist)
		{
			addTemplate(p, readTemplateRecord(jt));
		}
	}
	// droidTemplates is the source of truth, localTemplates is derived from it
	rebuildLocalTemplates(selectedPlayer);
}

// MARK: - Section: production runs
// asProductionRun[factoryType][factoryInc] is a queue of {quantity, built, template}.
// Templates are referenced by multiPlayerID and resolved after templates are restored.

// Version 2: templates resolved against the production player, + inline "template" for a replaced one.
// Version 1 is still read.
constexpr uint32_t PRODUCTION_SECTION_VERSION = 2;
constexpr uint32_t PRODUCTION_SECTION_VERSION_MIN = 1;

static nlohmann::ordered_json writeProduction()
{
	nlohmann::ordered_json j = nlohmann::ordered_json::object();
	j["version"] = PRODUCTION_SECTION_VERSION;

	nlohmann::ordered_json jtypes = nlohmann::ordered_json::array();
	for (unsigned ft = 0; ft < NUM_FACTORY_TYPES; ++ft)
	{
		nlohmann::ordered_json jfactories = nlohmann::ordered_json::array();
		for (const ProductionRun &run : asProductionRun[ft])
		{
			nlohmann::ordered_json jentries = nlohmann::ordered_json::array();
			for (const ProductionRunEntry &e : run)
			{
				nlohmann::ordered_json je = nlohmann::ordered_json::object();
				je["quantity"] = e.quantity;
				je["built"] = e.built;
				// The production run is the production player's (the local player's)
				if (e.psTemplate != nullptr)
				{
					writeTemplateRef(je, static_cast<unsigned>(productionPlayer), e.psTemplate);
				}
				else
				{
					je["templateId"] = 0u;
				}
				jentries.push_back(std::move(je));
			}
			jfactories.push_back(std::move(jentries));
		}
		jtypes.push_back(std::move(jfactories));
	}
	j["runs"] = std::move(jtypes);
	return j;
}

static void readProduction(const nlohmann::ordered_json &j, uint32_t version)
{
	if (version < PRODUCTION_SECTION_VERSION_MIN || version > PRODUCTION_SECTION_VERSION)
	{
		throw StateError("unsupported production section version");
	}

	const nlohmann::ordered_json &jtypes = j.at("runs");
	if (!jtypes.is_array() || jtypes.size() != NUM_FACTORY_TYPES)
	{
		throw StateError("production.runs must have NUM_FACTORY_TYPES entries");
	}
	for (unsigned ft = 0; ft < NUM_FACTORY_TYPES; ++ft)
	{
		const nlohmann::ordered_json &jfactories = jtypes[ft];
		if (!jfactories.is_array())
		{
			throw StateError("production.runs entry must be an array");
		}
		asProductionRun[ft].clear();
		asProductionRun[ft].resize(jfactories.size());
		for (size_t fi = 0; fi < jfactories.size(); ++fi)
		{
			const nlohmann::ordered_json &jentries = jfactories[fi];
			if (!jentries.is_array())
			{
				throw StateError("production factory entry must be an array");
			}
			ProductionRun &run = asProductionRun[ft][fi];
			for (const nlohmann::ordered_json &je : jentries)
			{
				ProductionRunEntry e;
				e.quantity = je.at("quantity").get<int>();
				e.built = je.at("built").get<int>();
				const uint32_t tid = je.at("templateId").get<uint32_t>();
				e.psTemplate = (tid != 0 || je.contains("template")) ? readTemplateRef(je, static_cast<unsigned>(productionPlayer)) : nullptr;
				if (e.psTemplate == nullptr)
				{
					continue;
				}
				run.push_back(e);
			}
		}
	}
}

// MARK: - Section: world objects
//
// Serializes the live gameWorld's simulation objects.
//
// Employs the construction-with-preserved-id + reverse-rebuild pattern for all
// object types (addObjectToList prepends, so rebuilding in reverse reproduces
// the exact list order, which matters for deterministic iteration).

// Version 2: + corridorMapAnnounced, structure sensorTarget, droid / structure expected damage, sensors,
// factory templates resolved against the factory's owner (+ inline "template" for a replaced one).
// Version 1 sections are still read, with each field added since defaulting to the version 1 behavior.
constexpr uint32_t WORLD_SECTION_VERSION = 2;
constexpr uint32_t WORLD_SECTION_VERSION_MIN = 1;

static nlohmann::ordered_json writeVector3i(const Vector3i &v)
{
	return nlohmann::ordered_json::array({ v.x, v.y, v.z });
}

static Vector3i readVector3i(const nlohmann::ordered_json &j)
{
	reqArray(j, 3);
	return Vector3i(j[0].get<int32_t>(), j[1].get<int32_t>(), j[2].get<int32_t>());
}

static nlohmann::ordered_json writeBaseObjectCommon(const BASE_OBJECT *psObj)
{
	nlohmann::ordered_json j = nlohmann::ordered_json::object();
	j["id"] = psObj->id;
	j["player"] = psObj->player;
	j["pos"] = writeVector3i(psObj->pos);
	j["rot"] = nlohmann::ordered_json::array({ psObj->rot.direction, psObj->rot.pitch, psObj->rot.roll });
	j["body"] = psObj->body;
	j["born"] = psObj->born;
	j["died"] = psObj->died;
	j["time"] = psObj->time;
	j["periodicalDamage"] = psObj->periodicalDamage;
	j["periodicalDamageStart"] = psObj->periodicalDamageStart;
	j["timeLastHit"] = psObj->timeLastHit;
	// The weapon subclass that last hit this object - partners timeLastHit. EMP-disable and several
	// combat/AI paths gate on the (lastHitWeapon == WSC_EMP && ...) pair, so restoring timeLastHit
	// without this would let an EMP-frozen unit resume acting.
	j["lastHitWeapon"] = static_cast<uint8_t>(psObj->lastHitWeapon);
	// OBJECT_FLAG bitset. OBJECT_FLAG_DIRTY is a deferred body/speed-upgrade trigger consumed on the
	// object's next update; off-world/limbo units never update, so a pending flag must survive restore.
	j["flags"] = static_cast<uint32_t>(psObj->flags.to_ulong());
	nlohmann::ordered_json vis = nlohmann::ordered_json::array();
	for (unsigned p = 0; p < MAX_PLAYERS; ++p)
	{
		vis.push_back(psObj->visible[p]);
	}
	j["visible"] = std::move(vis);
	return j;
}

/// Applies the common BASE_OBJECT fields from JSON onto an already-constructed object.
static void readBaseObjectCommon(const nlohmann::ordered_json &j, BASE_OBJECT *psObj)
{
	// Restore the saved position. x/y already match the construction placement, but z (the foundation
	// height for structures/features, or the current height for droids) is otherwise recomputed by the
	// build path and does not reproduce the saved value exactly (ex: structure foundation flattening),
	// so restore it explicitly for an exact round-trip / deterministic resume.
	psObj->pos = readVector3i(j.at("pos"));
	const nlohmann::ordered_json &jrot = reqArray(j.at("rot"), 3);
	psObj->rot.direction = jrot[0].get<uint16_t>();
	psObj->rot.pitch = jrot[1].get<uint16_t>();
	psObj->rot.roll = jrot[2].get<uint16_t>();
	// Objects may sit in [0, MAX_PLAYER_SLOTS): players are < MAX_PLAYERS, features use PLAYER_FEATURE
	// (MAX_PLAYERS + 1), anything beyond that would be out of range.
	const unsigned objPlayer = j.at("player").get<uint8_t>();
	if (objPlayer >= MAX_PLAYER_SLOTS)
	{
		throw StateError("object player index out of range");
	}
	psObj->player = static_cast<uint8_t>(objPlayer);
	psObj->body = j.at("body").get<uint32_t>();
	psObj->born = j.at("born").get<uint32_t>();
	psObj->died = j.at("died").get<uint32_t>();
	psObj->time = j.at("time").get<uint32_t>();
	psObj->periodicalDamage = j.at("periodicalDamage").get<uint32_t>();
	psObj->periodicalDamageStart = j.at("periodicalDamageStart").get<uint32_t>();
	psObj->timeLastHit = j.at("timeLastHit").get<uint32_t>();
	const unsigned lastHitWeapon = j.at("lastHitWeapon").get<uint8_t>();
	if (lastHitWeapon > WSC_NUM_WEAPON_SUBCLASSES)  // sentinel WSC_NUM_WEAPON_SUBCLASSES = "no weapon"
	{
		throw StateError("object lastHitWeapon out of range");
	}
	psObj->lastHitWeapon = static_cast<WEAPON_SUBCLASS>(lastHitWeapon);
	psObj->flags = std::bitset<OBJECT_FLAG_COUNT>(j.at("flags").get<uint32_t>());
	const nlohmann::ordered_json &jvis = j.at("visible");
	if (!jvis.is_array() || jvis.size() != MAX_PLAYERS)
	{
		throw StateError("object.visible size mismatch");
	}
	for (unsigned p = 0; p < MAX_PLAYERS; ++p)
	{
		psObj->visible[p] = jvis[p].get<uint8_t>();
	}
}

// Object reference token: an intra-sim pointer lowered to (type, id, player).
// Resolved back to a live pointer via getBaseObjFromData() once all objects exist.
static nlohmann::ordered_json writeObjRef(const BASE_OBJECT *psObj)
{
	if (psObj == nullptr)
	{
		return nlohmann::ordered_json(nullptr);
	}
	nlohmann::ordered_json j = nlohmann::ordered_json::object();
	j["id"] = psObj->id;
	j["player"] = psObj->player;
	j["type"] = static_cast<int>(psObj->type);
	return j;
}

// Non-null references in the document that resolved to no object in the current restore (restored as nullptr).
// An honest snapshot has none.
static uint32_t g_unresolvedObjRefs = 0;
static uint32_t g_mistypedObjRefs = 0;      // references that resolved to an object of another class
static uint32_t g_formationRepairs = 0;     // restored formations whose members didn't all re-attach

// The objects that died in the save tick and wait to be freed (the dying section), by type and id.
// Only readObjRef finds them. getBaseObjFromData never does, as in the live game,
// where no lookup returns an object on psDestroyedObj.
static std::unordered_map<uint64_t, BASE_OBJECT *> g_ghosts;

static uint64_t ghostKey(OBJECT_TYPE type, uint32_t id)
{
	return (static_cast<uint64_t>(type) << 32) | id;
}

static BASE_OBJECT *readObjRef(const nlohmann::ordered_json &j)
{
	if (j.is_null())
	{
		return nullptr;
	}
	const uint32_t id = j.at("id").get<uint32_t>();
	const unsigned player = j.at("player").get<unsigned>();
	const OBJECT_TYPE type = static_cast<OBJECT_TYPE>(j.at("type").get<int>());
	BASE_OBJECT *psObj = getBaseObjFromData(id, player, type);
	if (psObj == nullptr)
	{
		auto ghost = g_ghosts.find(ghostKey(type, id));
		if (ghost != g_ghosts.end() && ghost->second->player == player)
		{
			return ghost->second;
		}
		++g_unresolvedObjRefs;
		debug(LOG_GAMESTATE_SERIAL, "unresolved object reference: type %d, id %u, player %u", static_cast<int>(type), id, player);
	}
	return psObj;
}

// Resolve an object ref and confirm the resolved object is of the expected class before casting.
// readObjRef trusts the ref's own "type" field, so callers that need a specific class must verify it.
// Returns nullptr on a null ref, an unresolved id, or a class mismatch.
template <typename T>
static T *readObjRefTyped(const nlohmann::ordered_json &j, OBJECT_TYPE want)
{
	BASE_OBJECT *obj = readObjRef(j);
	if (obj != nullptr && obj->type != want)
	{
		++g_mistypedObjRefs;
	}
	if (obj == nullptr || obj->type != want)
	{
		return nullptr;
	}
	return static_cast<T *>(obj);
}

/// Look up a research topic index by its stat id string.
static int findResearchIndexById(const WzString &id)
{
	for (size_t i = 0; i < asResearch.size(); ++i)
	{
		if (asResearch[i].id == id)
		{
			return static_cast<int>(i);
		}
	}
	return -1;
}

/// Remove every object from a world and reset map tile object pointers (the freeAll*
/// functions do not clear MAPTILE::psObject, which would otherwise dangle after a restore).
static void clearWorldObjects(GameWorld &world)
{
	// Decrement structure build counts for the structures about to be bulk-freed. freeAllStructs does
	// not go through the normal removal path that maintains asStructureStats[].curCount, so otherwise
	// the counts stay inflated and buildStructureDir would refuse to rebuild during restore ("could
	// not be built due to building limits"). Mirrors the per-structure decrement in removeStruct.
	for (unsigned p = 0; p < MAX_PLAYERS; ++p)
	{
		for (const STRUCTURE *psStruct : world.objects.structures[p])
		{
			const unsigned inc = static_cast<unsigned>(psStruct->pStructureType - asStructureStats);
			if (inc < numStructureStats && asStructureStats[inc].curCount[p] > 0)
			{
				asStructureStats[inc].curCount[p]--;
			}
		}
	}

	// freeAllDroids/freeAllStructs remove each object's tile visibility against THIS world's map before
	// erasing it (flushing the pending-removal queue first), so we do not need to do that here.
	// (Sensor/watcher tile counts are rebuilt from objects on reconstruction and are not serialized, so
	// this does not affect the round-trip.)
	freeAllDroids(world);
	freeAllStructs(world);
	freeAllFeatures(world);
	freeAllFlagPositions(world.objects);
	// Clear the non-owning functional index lists too. They point into the structures/features just
	// freed above, but freeAllStructs/freeAllFeatures bulk-free the lists without going through
	// removeStructureFromList/removeFeatureFromList, so these indices would otherwise be left holding
	// dangling pointers (i.e. checkForResExtractors would then walk freed extractors and crash).
	// Mirrors the legacy load reset (game.cpp): extractors per-player, sensors[0], oils[0].
	for (unsigned p = 0; p < MAX_PLAYERS; ++p)
	{
		world.objects.extractors[p].clear();
	}
	world.objects.sensors[0].clear();
	world.objects.oils[0].clear();
	if (world.map.tiles)
	{
		const size_t n = static_cast<size_t>(world.map.width) * static_cast<size_t>(world.map.height);
		for (size_t i = 0; i < n; ++i)
		{
			MAPTILE &t = world.map.tiles[i];
			t.psObject = nullptr;
			// Defense-in-depth: force the per-tile, object-derived visibility counts to a clean 0 baseline
			// before objects are rebuilt (visTilesUpdate adds onto these). freeAllDroids/freeAllStructs
			// above already decrement them per object, but that relies on the existing objects' watched
			// tiles being consistent with the current map - if the map was reallocated underneath them
			// (dimension change with stale objects) the decrement could underflow. Zeroing here makes the
			// rebuilt coverage exact regardless. tileExploredBits (fog) is NOT object-derived - it is
			// authoritatively reapplied by readMapDynamic - so it is left untouched.
			t.sensorBits = 0;
			t.jammerBits = 0;
			for (unsigned p = 0; p < MAX_PLAYERS; ++p)
			{
				t.sensors[p] = 0;
				t.watchers[p] = 0;
				t.jammers[p] = 0;
			}
		}
	}
}

/// Recompute a restored world's tile coverage from its restored state (visRecomputeCoverage).
///
/// This also marks the covered tiles explored for every player the object shares vision with,
/// on top of the saved exploration. The live game keeps those tiles explored already (see hqReward),
/// so this only adds the tiles of a coverage change still pending at the save (a range upgrade between ticks).
static void recomputeRestoredCoverage(GameWorld &world)
{
	if (!world.map.tiles)
	{
		return;
	}
	visRecomputeCoverage(world);
}

/// Rebuild transient/derived state that is recomputed rather than serialized.
static void rebuildDerivedState()
{
	if (!gameWorld.map.tiles)
	{
		return; // no map loaded (i.e. the early-CLI self-test) - nothing to rebuild
	}
	gridReset(gameWorld);
	countUpdate(true);
}

static nlohmann::ordered_json writeFeature(const FEATURE *psFeature)
{
	nlohmann::ordered_json j = writeBaseObjectCommon(psFeature);
	j["statId"] = psFeature->psStats->id.toUtf8();
	// What the sync log last recorded for the feature (see featureUpdate).
	j["syncLogged"] = psFeature->syncLogged;
	j["syncLoggedBody"] = psFeature->syncLoggedBody;
	j["syncLoggedPos"] = writeVector3i(psFeature->syncLoggedPos);
	return j;
}

static void requireUniqueObjectId(std::unordered_set<uint32_t> &seenIds, uint32_t id, const char *objectKind)
{
	if (!seenIds.insert(id).second)
	{
		throw StateError(std::string("duplicate ") + objectKind + " id " + std::to_string(id));
	}
}

static FEATURE *readFeature(GameWorld &world, const nlohmann::ordered_json &j, std::unordered_set<uint32_t> &seenIds)
{
	const WzString statId = WzString::fromUtf8(j.at("statId").get<std::string>());
	const SDWORD statIndex = getFeatureStatFromName(statId);
	if (statIndex < 0)
	{
		throw StateError("unknown feature stat id: " + statId.toStdString());
	}
	FEATURE_STATS *psStats = &asFeatureStats[statIndex];

	const uint32_t id = j.at("id").get<uint32_t>();
	requireUniqueObjectId(seenIds, id, "feature");
	const nlohmann::ordered_json &jpos = reqArray(j.at("pos"), 2);
	const UDWORD x = static_cast<UDWORD>(jpos[0].get<int32_t>());
	const UDWORD y = static_cast<UDWORD>(jpos[1].get<int32_t>());

	FEATURE *psFeature = buildFeature(world, psStats, x, y, true, id);
	if (psFeature == nullptr)
	{
		throw StateError("failed to reconstruct feature id " + std::to_string(id));
	}
	readBaseObjectCommon(j, psFeature);
	// The sync log's record of the feature (see featureUpdate). pos was restored exactly above, z included, so
	// the saved logged position compares equal to it on the first update after the load, as it did before the save.
	if (j.contains("syncLogged"))
	{
		psFeature->syncLogged = j.at("syncLogged").get<bool>();
		psFeature->syncLoggedBody = j.at("syncLoggedBody").get<uint32_t>();
		psFeature->syncLoggedPos = readVector3i(j.at("syncLoggedPos"));
	}
	else
	{
		// A document from before the logged state was saved: treat the feature as logged as it is now. (A classic save
		// has no record either, and the feature's constructor makes it log once on its first update, like a new game.)
		psFeature->syncLogged = true;
		psFeature->syncLoggedBody = psFeature->body;
		psFeature->syncLoggedPos = psFeature->pos;
	}
	return psFeature;
}

// MARK: - Structures

static bool isFactoryType(STRUCTURE_TYPE t)
{
	return t == REF_FACTORY || t == REF_VTOL_FACTORY || t == REF_CYBORG_FACTORY;
}

static nlohmann::ordered_json writeAssemblyPoint(const FLAG_POSITION *psFlag)
{
	nlohmann::ordered_json j = nlohmann::ordered_json::object();
	j["pos"] = writeVector3i(psFlag->coords);
	j["selected"] = psFlag->selected;
	j["number"] = psFlag->factoryInc;
	return j;
}

static nlohmann::ordered_json writeStructure(const STRUCTURE *psStruct, const WorldMapState *mapState)
{
	nlohmann::ordered_json j = writeBaseObjectCommon(psStruct);
	j["statId"] = psStruct->pStructureType->id.toUtf8();
	j["status"] = static_cast<int>(psStruct->status);
	j["resistance"] = psStruct->resistance;
	j["lastResistance"] = psStruct->lastResistance; // regen-timer anchor - without it the post-restore regen schedule diverges
	// Incoming-damage accumulator read by target selection (aiObjectIsProbablyDoomed). Saved verbatim: the live
	// value is not always the sum of the in-flight projectiles (see readProjectile).
	j["expectedDamage"] = psStruct->expectedDamage;
	j["capacity"] = psStruct->capacity;
	j["currentBuildPts"] = psStruct->currentBuildPts;
	j["productToGroup"] = psStruct->productToGroup;
	// buildRate is reset to 0 each structureUpdate and re-accumulated by building trucks
	// at a tick boundary a not-currently-built structure holds 0. buildStructure forces it to 1,
	// which for a restored SS_BEING_BUILT structure would wrongly delay the give-up /
	// slow-deconstruct branch (structure.cpp) by a tick, so restore the real value verbatim.
	j["buildRate"] = psStruct->buildRate;
	// Gate animation state drives tile blocking (REF_GATE): SAS_OPEN clears AUXBITS_BLOCKING, every other
	// state blocks. Currently always SAS_NORMAL for non-gates, but serialized uniformly.
	j["gateState"] = static_cast<int>(psStruct->state);
	j["lastStateTime"] = psStruct->lastStateTime;

	nlohmann::ordered_json weapons = nlohmann::ordered_json::array();
	for (unsigned w = 0; w < psStruct->numWeaps; ++w)
	{
		nlohmann::ordered_json jw = nlohmann::ordered_json::object();
		jw["ammo"] = psStruct->asWeaps[w].ammo;
		jw["lastFired"] = psStruct->asWeaps[w].lastFired;
		jw["shotsFired"] = psStruct->asWeaps[w].shotsFired;
		jw["rot"] = nlohmann::ordered_json::array({ psStruct->asWeaps[w].rot.direction, psStruct->asWeaps[w].rot.pitch, psStruct->asWeaps[w].rot.roll });
		jw["target"] = writeObjRef(psStruct->psTarget[w]);
		weapons.push_back(std::move(jw));
	}
	j["weapons"] = std::move(weapons);
	// A structure without weapons can still hold a target in slot 0: sensor, CB and VTOL-CB towers. CB towers
	// never pick their own target (only incoming artillery fire sets it), so it must be restored.
	if (psStruct->numWeaps == 0 && psStruct->psTarget[0] != nullptr)
	{
		j["sensorTarget"] = writeObjRef(psStruct->psTarget[0]);
	}

	const STRUCTURE_TYPE type = psStruct->pStructureType->type;
	if (isFactoryType(type))
	{
		const FACTORY *f = &psStruct->pFunctionality->factory;
		nlohmann::ordered_json jf = nlohmann::ordered_json::object();
		jf["productionLoops"] = f->productionLoops;
		jf["timeStarted"] = f->timeStarted;
		jf["buildPointsRemaining"] = f->buildPointsRemaining;
		jf["timeStartHold"] = f->timeStartHold;
		jf["loopsPerformed"] = f->loopsPerformed;
		jf["secondaryOrder"] = f->secondaryOrder;
		if (f->psSubject != nullptr)
		{
			writeTemplateRef(jf, psStruct->player, f->psSubject);
		}
		if (f->psAssemblyPoint != nullptr)
		{
			jf["assembly"] = writeAssemblyPoint(f->psAssemblyPoint);
		}
		jf["commander"] = writeObjRef(f->psCommander); // resolved in pass 2
		j["factory"] = std::move(jf);
	}
	else if (type == REF_RESEARCH)
	{
		const RESEARCH_FACILITY *r = &psStruct->pFunctionality->researchFacility;
		nlohmann::ordered_json jr = nlohmann::ordered_json::object();
		if (r->psSubject != nullptr)
		{
			jr["target"] = r->psSubject->id.toUtf8();
			jr["timeStartHold"] = r->timeStartHold;
		}
		// The best (highest-point) topic researched so far. Accumulated over the game and consumed by
		// researchReward() when this player is defeated, so it must persist to reproduce the reward.
		if (r->psBestTopic != nullptr)
		{
			jr["bestTopic"] = r->psBestTopic->id.toUtf8();
		}
		j["research"] = std::move(jr);
	}
	else if (type == REF_REPAIR_FACILITY)
	{
		const REPAIR_FACILITY *rp = &psStruct->pFunctionality->repairFacility;
		nlohmann::ordered_json jrp = nlohmann::ordered_json::object();
		jrp["target"] = writeObjRef(rp->psObj); // resolved in pass 2
		// The Idle/Repairing state machine must be restored alongside psObj: only the Repairing state
		// runs the clear transitions (droid healed / moved away / died -> psObj = nullptr). Without it a
		// restored mid-repair pad loads as Idle and never clears its (stale) psObj (see aiUpdateRepair).
		jrp["state"] = static_cast<int>(rp->state);
		if (rp->psDeliveryPoint != nullptr)
		{
			jrp["delivery"] = writeAssemblyPoint(rp->psDeliveryPoint);
		}
		j["repair"] = std::move(jrp);
	}
	else if (type == REF_REARM_PAD)
	{
		const REARM_PAD *ra = &psStruct->pFunctionality->rearmPad;
		nlohmann::ordered_json jra = nlohmann::ordered_json::object();
		jra["timeStarted"] = ra->timeStarted;
		jra["timeLastUpdated"] = ra->timeLastUpdated;
		jra["target"] = writeObjRef(ra->psObj); // resolved in pass 2
		jra["blocking"] = mapState != nullptr && structureRearmPadBlocking(psStruct, *mapState);
		j["rearm"] = std::move(jra);
	}
	else if (type == REF_WALL || type == REF_GATE)
	{
		nlohmann::ordered_json jw = nlohmann::ordered_json::object();
		jw["type"] = psStruct->pFunctionality->wall.type;
		j["wall"] = std::move(jw);
	}
	else if (type == REF_POWER_GEN)
	{
		// Authoritative derrick<->power-gen slotting. On restore, buildingComplete()'s greedy
		// checkForResExtractors rebuild is order-sensitive (depends on structure-list/build order)
		// and produces a valid-but-different distribution that diverges from the original and breaks
		// lockstep CRC. We serialize the exact slot->extractor map and re-apply it (restorePowerLinkage).
		const POWER_GEN *pg = &psStruct->pFunctionality->powerGenerator;
		nlohmann::ordered_json slots = nlohmann::ordered_json::array();
		for (int i = 0; i < NUM_POWER_MODULES; ++i)
		{
			slots.push_back(writeObjRef(pg->apResExtractors[i]));
		}
		j["resExtractors"] = std::move(slots);
	}
	return j;
}

/// Pass 1: construct the structure and restore its scalar + functionality state.
/// Object cross-references (targets, commander, repair/rearm target) are resolved in pass 2.
static STRUCTURE *readStructurePass1(GameWorld &world, const nlohmann::ordered_json &j, std::unordered_set<uint32_t> &seenIds)
{
	const WzString name = WzString::fromUtf8(j.at("statId").get<std::string>());
	STRUCTURE_STATS *psStats = std::find_if(asStructureStats, asStructureStats + numStructureStats,
		[&name](STRUCTURE_STATS &s) { return s.id == name; });
	if (psStats == asStructureStats + numStructureStats)
	{
		throw StateError("unknown structure stat id: " + name.toStdString());
	}

	const uint32_t id = j.at("id").get<uint32_t>();
	requireUniqueObjectId(seenIds, id, "structure");
	const nlohmann::ordered_json &jpos = reqArray(j.at("pos"), 2);
	const UDWORD x = static_cast<UDWORD>(jpos[0].get<int32_t>());
	const UDWORD y = static_cast<UDWORD>(jpos[1].get<int32_t>());
	const uint16_t direction = reqArray(j.at("rot"), 1)[0].get<uint16_t>();
	const unsigned player = j.at("player").get<unsigned>();

	// ignoreLimits: the saved game can legitimately be over a structure limit (structures taken over by
	// electronic warfare or gifted skip the limit check), and the restored set must match it exactly.
	STRUCTURE *psStruct = buildStructureDir(world, psStats, x, y, direction, player, true, id, false, false, /*ignoreLimits=*/true);
	if (psStruct == nullptr)
	{
		throw StateError("failed to reconstruct structure id " + std::to_string(id));
	}
	readBaseObjectCommon(j, psStruct);
	psStruct->resistance = j.at("resistance").get<int>();
	psStruct->lastResistance = j.at("lastResistance").get<uint32_t>();
	psStruct->expectedDamage = j.value("expectedDamage", 0u); // world v1: rebuilt from the projectiles instead
	psStruct->productToGroup = validControlGroupOrNone(j.at("productToGroup").get<uint8_t>());
	const int capacity = std::min<int>(j.at("capacity").get<int>(), SIZE_SUPER_HEAVY);
	psStruct->capacity = 0; // incremented as modules are (re)built

	const STRUCTURE_TYPE type = psStruct->pStructureType->type;
	const auto buildModules = [&]()
	{
		if (capacity > 0)
		{
			STRUCTURE_STATS *psModule = getModuleStat(psStruct);
			for (int m = 0; m < capacity; ++m)
			{
				buildStructure(world, psModule, psStruct->pos.x, psStruct->pos.y, psStruct->player, true);
			}
		}
	};

	if (isFactoryType(type))
	{
		FACTORY *f = &psStruct->pFunctionality->factory;
		const nlohmann::ordered_json &jf = j.at("factory");
		f->productionLoops = jf.at("productionLoops").get<uint8_t>();
		f->timeStarted = jf.at("timeStarted").get<uint32_t>();
		f->buildPointsRemaining = jf.at("buildPointsRemaining").get<int>();
		f->timeStartHold = jf.at("timeStartHold").get<uint32_t>();
		f->loopsPerformed = jf.at("loopsPerformed").get<uint8_t>();
		f->secondaryOrder = jf.at("secondaryOrder").get<uint32_t>();
		buildModules();
		if (jf.contains("templateId"))
		{
			f->psSubject = readTemplateRef(jf, player);
		}
		if (jf.contains("assembly"))
		{
			const nlohmann::ordered_json &ja = jf.at("assembly");
			const nlohmann::ordered_json &jap = reqArray(ja.at("pos"), 3);
			setAssemblyPoint(world, f->psAssemblyPoint, jap[0].get<int32_t>(), jap[1].get<int32_t>(), player, false);
			// setAssemblyPoint recomputes coords.z from map_Height(). During reconstruct the terrain is
			// still mid-restore (object builds re-flatten foundations, see restampTerrainHeights), so it
			// can sample a +-1-perturbed height. The saved z is authoritative, so restore it explicitly.
			f->psAssemblyPoint->coords.z = jap[2].get<int32_t>();
			f->psAssemblyPoint->selected = ja.at("selected").get<bool>();
			const int factoryInc = ja.at("number").get<int>();
			if (factoryInc < 0 || factoryInc >= MAX_FACTORY_NUMBER)
			{
				throw StateError("factory number out of range");
			}
			f->psAssemblyPoint->factoryInc = factoryInc;
		}
		// Production runs are restored by the dedicated "production" section, not here.
	}
	else if (type == REF_RESEARCH)
	{
		RESEARCH_FACILITY *r = &psStruct->pFunctionality->researchFacility;
		buildModules();
		r->psSubject = nullptr;
		r->psBestTopic = nullptr;
		r->timeStartHold = 0;
		const nlohmann::ordered_json &jr = j.at("research");
		if (jr.contains("target"))
		{
			const WzString resId = WzString::fromUtf8(jr.at("target").get<std::string>());
			const int researchIdx = findResearchIndexById(resId);
			if (researchIdx >= 0)
			{
				r->psSubject = &asResearch[researchIdx];
				r->timeStartHold = jr.at("timeStartHold").get<uint32_t>();
			}
			else
			{
				debug(LOG_INFO, "Research topic %s no longer exists, so the research facility researching it goes idle", resId.toUtf8().c_str());
			}
		}
		if (jr.contains("bestTopic"))
		{
			const WzString bestId = WzString::fromUtf8(jr.at("bestTopic").get<std::string>());
			const int bestIdx = findResearchIndexById(bestId);
			if (bestIdx >= 0) // unless the topic no longer exists
			{
				r->psBestTopic = &asResearch[bestIdx];
			}
		}
	}
	else if (type == REF_POWER_GEN)
	{
		buildModules();
	}
	else if (type == REF_REPAIR_FACILITY)
	{
		REPAIR_FACILITY *rp = &psStruct->pFunctionality->repairFacility;
		const nlohmann::ordered_json &jrp = j.at("repair");
		// Restore the repair state machine (psObj itself is resolved in pass 2).
		const int state = jrp.value("state", static_cast<int>(RepairState::Idle));
		rp->state = (state == static_cast<int>(RepairState::Repairing)) ? RepairState::Repairing : RepairState::Idle;
		if (jrp.contains("delivery"))
		{
			const nlohmann::ordered_json &jd = jrp.at("delivery");
			const nlohmann::ordered_json &jdp = reqArray(jd.at("pos"), 3);
			setAssemblyPoint(world, rp->psDeliveryPoint, jdp[0].get<int32_t>(), jdp[1].get<int32_t>(), player, false);
			rp->psDeliveryPoint->coords.z = jdp[2].get<int32_t>(); // authoritative z (see factory assembly above)
			rp->psDeliveryPoint->selected = jd.at("selected").get<bool>();
			// The delivery point's number, as for a factory's assembly point.
			const int deliveryInc = jd.value("number", static_cast<int>(rp->psDeliveryPoint->factoryInc));
			if (deliveryInc < 0 || deliveryInc >= MAX_FACTORY_NUMBER)
			{
				throw StateError("repair facility delivery point number out of range");
			}
			rp->psDeliveryPoint->factoryInc = deliveryInc;
		}
	}
	else if (type == REF_REARM_PAD)
	{
		REARM_PAD *ra = &psStruct->pFunctionality->rearmPad;
		const nlohmann::ordered_json &jra = j.at("rearm");
		ra->timeStarted = jra.at("timeStarted").get<uint32_t>();
		ra->timeLastUpdated = jra.at("timeLastUpdated").get<uint32_t>();
	}
	else if (type == REF_WALL || type == REF_GATE)
	{
		psStruct->pFunctionality->wall.type = j.at("wall").at("type").get<unsigned>();
		psStruct->sDisplay.imd = psStruct->pStructureType->pIMD[std::min<unsigned>(psStruct->pFunctionality->wall.type, psStruct->pStructureType->pIMD.size() - 1)];
	}

	// Re-apply the saved (absolute) body + time after modules are built: building a module calls
	// buildStructure, which resets the parent's body and its time (time = gameTime - deltaGameTime - 1)
	// at construction, clobbering the values readBaseObjectCommon restored (matches loadSaveStructure2
	// ordering). buildingComplete() below does not touch time, so restoring it here is sufficient.
	psStruct->body = j.at("body").get<uint32_t>();
	psStruct->currentBuildPts = j.at("currentBuildPts").get<uint32_t>();
	psStruct->time = j.at("time").get<uint32_t>();
	// Restore the real per-tick build rate, overriding the protective buildStructure default of 1.
	psStruct->buildRate = j.value("buildRate", psStruct->buildRate);

	// Weapons:
	const nlohmann::ordered_json &weapons = j.at("weapons");
	for (unsigned w = 0; w < psStruct->numWeaps && w < weapons.size(); ++w)
	{
		if (psStruct->asWeaps[w].nStat > 0)
		{
			psStruct->asWeaps[w].ammo = weapons[w].at("ammo").get<uint32_t>();
			psStruct->asWeaps[w].lastFired = weapons[w].at("lastFired").get<uint32_t>();
			psStruct->asWeaps[w].shotsFired = weapons[w].at("shotsFired").get<uint32_t>();
			const nlohmann::ordered_json &jr = reqArray(weapons[w].at("rot"), 3);
			psStruct->asWeaps[w].rot.direction = jr[0].get<uint16_t>();
			psStruct->asWeaps[w].rot.pitch = jr[1].get<uint16_t>();
			psStruct->asWeaps[w].rot.roll = jr[2].get<uint16_t>();
		}
	}

	psStruct->status = static_cast<STRUCT_STATES>(j.at("status").get<int>());
	if (psStruct->status == SS_BUILT)
	{
		// buildingComplete() rebuilds the derrick<->power-gen linkage via the order-dependent
		// checkForResExtractors/checkForPowerGen (so explicit calls here would be redundant).
		// restorePowerLinkage() (after pass 2) overrides that with the exact saved slotting,
		// which is what lockstep determinism requires.
		buildingComplete(psStruct, world);
		// buildingComplete() -> releaseProduction/releaseResearch clears a restored production/research
		// HOLD (zeroes timeStartHold, advances timeStarted). Re-apply the saved timing so a facility
		// saved on hold stays held after restore (aiUpdateStructure gates on timeStartHold).
		if (type == REF_FACTORY || type == REF_CYBORG_FACTORY || type == REF_VTOL_FACTORY)
		{
			const nlohmann::ordered_json &jf = j.at("factory");
			FACTORY *f = &psStruct->pFunctionality->factory;
			f->timeStarted = jf.at("timeStarted").get<uint32_t>();
			f->timeStartHold = jf.at("timeStartHold").get<uint32_t>();
		}
		else if (type == REF_RESEARCH)
		{
			const nlohmann::ordered_json &jr = j.at("research");
			RESEARCH_FACILITY *r = &psStruct->pFunctionality->researchFacility;
			if (r->psSubject != nullptr && jr.contains("timeStartHold"))
			{
				r->timeStartHold = jr.at("timeStartHold").get<uint32_t>();
			}
		}
	}
	// Restore gate animation state and reapply matching tile blocking. buildingComplete() forced every
	// gate closed+blocking; a gate saved SAS_OPEN must clear the block (no-op for non-gate structures).
	psStruct->state = static_cast<STRUCT_ANIM_STATES>(j.at("gateState").get<int>());
	psStruct->lastStateTime = j.at("lastStateTime").get<uint32_t>();
	structureApplyGateStateBlocking(psStruct, world.map);
	// A rearm pad is placed not blocking. Set its tiles blocking if they were saved so.
	if (type == REF_REARM_PAD && j.at("rearm").value("blocking", false))
	{
		structureApplyRearmPadBlocking(psStruct, world.map);
	}
	// body is the absolute value already restored by readBaseObjectCommon
	return psStruct;
}

// Restore a structure's target. A target can be an object that died in the save tick (a ghost, see the dying
// section): the live game kept the pointer, while setStructureTarget refuses to set a dead target.
static void restoreStructureTarget(STRUCTURE *psStruct, BASE_OBJECT *psTarget, unsigned slot)
{
	if (psTarget != nullptr && psTarget->died)
	{
		psStruct->psTarget[slot] = psTarget;
		psStruct->asWeaps[slot].origin = ORIGIN_UNKNOWN;
		return;
	}
	setStructureTarget(psStruct, psTarget, slot, ORIGIN_UNKNOWN);
}

/// Pass 2: resolve object cross-references now that every object exists.
static void readStructurePass2(const nlohmann::ordered_json &j, STRUCTURE *psStruct)
{

	// Re-stamp the authoritative saved position. readBaseObjectCommon already restored pos in pass 1,
	// but pulled-to-terrain structures (walls/gates/defenses) have pos.z recomputed by alignStructure
	// from the terrain beneath them, and a non-wall structure built later re-aligns its wall/gate
	// neighbours (alignStructure's neighbour recursion) against the by-then foundation-flattened
	// terrain - clobbering that restored pos.z. Pass 2 runs after all structure building/alignment, so
	// re-applying the saved pos here is stable. (No-op for structures whose pos.z was not re-aligned.)
	psStruct->pos = readVector3i(j.at("pos"));

	const nlohmann::ordered_json &weapons = j.at("weapons");
	for (unsigned w = 0; w < psStruct->numWeaps && w < weapons.size(); ++w)
	{
		BASE_OBJECT *target = readObjRef(weapons[w].at("target"));
		if (target != nullptr)
		{
			restoreStructureTarget(psStruct, target, w);
		}
	}
	if (psStruct->numWeaps == 0 && j.contains("sensorTarget"))
	{
		BASE_OBJECT *target = readObjRef(j.at("sensorTarget"));
		if (target != nullptr)
		{
			restoreStructureTarget(psStruct, target, 0);
		}
	}

	const STRUCTURE_TYPE type = psStruct->pStructureType->type;
	if (isFactoryType(type))
	{
		const nlohmann::ordered_json &jf = j.at("factory");
		if (jf.contains("commander"))
		{
			DROID *psCommander = readObjRefTyped<DROID>(jf.at("commander"), OBJ_DROID);
			if (psCommander != nullptr && psCommander->droidType == DROID_COMMAND && psCommander->player == psStruct->player)
			{
				assignFactoryCommandDroid(psStruct, psCommander);
			}
		}
	}
	else if (type == REF_REPAIR_FACILITY)
	{
		REPAIR_FACILITY *rp = &psStruct->pFunctionality->repairFacility;
		rp->psObj = readObjRefTyped<DROID>(j.at("repair").at("target"), OBJ_DROID);
		if (rp->psObj == nullptr)
		{
			rp->state = RepairState::Idle;
		}
	}
	else if (type == REF_REARM_PAD)
	{
		REARM_PAD *ra = &psStruct->pFunctionality->rearmPad;
		ra->psObj = readObjRefTyped<DROID>(j.at("rearm").at("target"), OBJ_DROID);
		if (ra->psObj != nullptr && !static_cast<DROID *>(ra->psObj)->isVtol())
		{
			throw StateError("rearm pad target is not a VTOL, id " + std::to_string(psStruct->id));
		}
	}
}

/// Override the order-dependent derrick<->power-gen linkage with the exact saved slotting.
/// buildingComplete() (pass 1) rebuilds the linkage greedily via checkForResExtractors/
/// checkForPowerGen, whose result depends on structure-list/build order and so diverges from
/// the original after restore (same total power, different per-gen grouping) - breaking lockstep CRC
/// (i.e. updateCurrentPower's syncDebug). Runs after pass 2, when every object exists, so it can
/// resolve extractor references. Every snapshot emits "resExtractors" for every power gen - a
/// record missing it (corrupt snapshot) simply stays unlinked until the next build event.
static void restorePowerLinkage(GameWorld &world, const nlohmann::ordered_json &jstructures)
{
	// 1) Clear all power linkage established by the greedy rebuild, before re-establishing any,
	//    so a derrick moved between gens is never clobbered by a later gen's clear. Operate on the
	//    world being restored - this runs once per world (main gameWorld AND mission.gameWorld), so
	//    clearing the global gameWorld here would wipe the main world's links during the mission pass.
	for (unsigned p = 0; p < MAX_PLAYERS; ++p)
	{
		for (STRUCTURE *psStruct : world.objects.structures[p])
		{
			const STRUCTURE_TYPE type = psStruct->pStructureType->type;
			if (type == REF_POWER_GEN)
			{
				POWER_GEN *pg = &psStruct->pFunctionality->powerGenerator;
				for (int i = 0; i < NUM_POWER_MODULES; ++i)
				{
					pg->apResExtractors[i] = nullptr;
				}
			}
			else if (type == REF_RESOURCE_EXTRACTOR)
			{
				psStruct->pFunctionality->resourceExtractor.psPowerGen = nullptr;
			}
		}
	}

	// 2) Re-apply the exact saved slot->extractor map (and the extractor's back-pointer).
	std::unordered_set<const STRUCTURE *> linkedExtractors;
	for (const nlohmann::ordered_json &js : jstructures)
	{
		if (!js.contains("resExtractors"))
		{
			continue;
		}
		const uint32_t id = js.at("id").get<uint32_t>();
		const unsigned player = js.at("player").get<unsigned>();
		if (player >= MAX_PLAYERS)
		{
			continue;
		}
		STRUCTURE *gen = static_cast<STRUCTURE *>(getBaseObjFromId(world.objects.structures[player], id));
		if (gen == nullptr || gen->pStructureType->type != REF_POWER_GEN)
		{
			continue;
		}
		POWER_GEN *pg = &gen->pFunctionality->powerGenerator;
		const nlohmann::ordered_json &slots = js.at("resExtractors");
		for (int i = 0; i < NUM_POWER_MODULES && i < static_cast<int>(slots.size()); ++i)
		{
			// Confirm the resolved object is specifically a resource extractor before treating it as one
			STRUCTURE *psExt = readObjRefTyped<STRUCTURE>(slots[i], OBJ_STRUCTURE);
			if (psExt == nullptr || psExt->pStructureType->type != REF_RESOURCE_EXTRACTOR || psExt->pFunctionality == nullptr
			    || psExt->player != gen->player || getBaseObjFromId(world.objects.structures[psExt->player], psExt->id) != psExt
			    || !linkedExtractors.insert(psExt).second)
			{
				continue;
			}
			pg->apResExtractors[i] = psExt;
			psExt->pFunctionality->resourceExtractor.psPowerGen = gen;
		}
	}
}

// MARK: - Droids

static nlohmann::ordered_json writeVector2i(const Vector2i &v)
{
	return nlohmann::ordered_json::array({ v.x, v.y });
}

static Vector2i readVector2i(const nlohmann::ordered_json &j)
{
	reqArray(j, 2);
	return Vector2i(j[0].get<int32_t>(), j[1].get<int32_t>());
}

static nlohmann::ordered_json writeDroidOrder(const DroidOrder &o)
{
	nlohmann::ordered_json j = nlohmann::ordered_json::object();
	j["type"] = static_cast<int>(o.type);
	j["pos"] = writeVector2i(o.pos);
	j["pos2"] = writeVector2i(o.pos2);
	j["direction"] = o.direction;
	j["index"] = o.index;
	j["rtrType"] = static_cast<int>(o.rtrType);
	j["obj"] = writeObjRef(o.psObj);
	if (o.psStats != nullptr)
	{
		j["statId"] = o.psStats->id.toUtf8();
	}
	return j;
}

static void readDroidOrder(const nlohmann::ordered_json &j, DroidOrder &o)
{
	o.type = static_cast<DroidOrderType>(reqRange(j.at("type").get<int>(), DORDER_NONE, DORDER_MAX));
	o.pos = readVector2i(j.at("pos"));
	o.pos2 = readVector2i(j.at("pos2"));
	o.direction = j.at("direction").get<uint16_t>();
	o.index = j.at("index").get<uint32_t>();
	o.rtrType = static_cast<RTR_DATA_TYPE>(reqRange(j.at("rtrType").get<int>(), RTR_TYPE_NO_RESULT, RTR_DATA_TYPE_MAX));
	o.psObj = readObjRef(j.at("obj"));
	o.psStats = nullptr;
	if (j.contains("statId"))
	{
		const int sid = getStructStatFromName(WzString::fromUtf8(j.at("statId").get<std::string>()));
		if (sid >= 0)
		{
			o.psStats = &asStructureStats[sid];
		}
	}
}

// MARK: - Section: formations (movement formations, restored VERBATIM)
//
// A FORMATION's member slots (asMembers[].line/next/dist + the asLines chains + the free list)
// are allocated LAZILY by formationGetPos as each member moves, so they are trajectory-dependent
// hidden state: re-deriving them on restore (formationFind/formationJoin + lazy re-allocation)
// reproduces a valid-but-different slotting than the original instance built up over the
// match -> different formationCalcPos movement targets -> CRC divergence. Same class as the
// derrick<->power-gen linkage: serialize the RESULT verbatim. iSpeed is likewise
// trajectory-dependent (formationLeave recomputes it over slot-holders only).
//
// Restore protocol: formations are rebuilt verbatim BEFORE the world sections (slot droid ids
// stashed here) - the old formations die naturally as clearWorldObjects frees the droids that
// reference them (droid teardown calls formationLeave). Each rebuilt droid then re-ATTACHES to
// its restored formation - pointer + slot resolution only, NO formationJoin (refCount/iSpeed/
// size/rankDist are already verbatim). Every snapshot carries this section (empty when there
// are no formations). A droid referencing a formation the section does not carry is an
// invariant violation handled fail-soft at attach.

constexpr uint32_t FORMATIONS_SECTION_VERSION = 1;

struct RestoredFormationInfo
{
	std::array<uint32_t, F_MAXMEMBERS> slotDroidIds; // serialized asMembers[].psDroid ids (0 = empty)
	int expectedMembers = 0;                         // serialized refCount
	int attachedMembers = 0;                         // droids that re-attached during this restore
};
static std::unordered_map<FORMATION *, RestoredFormationInfo> g_restoredFormations;

static nlohmann::ordered_json writeFormations()
{
	nlohmann::ordered_json j = nlohmann::ordered_json::object();
	j["version"] = FORMATIONS_SECTION_VERSION;
	nlohmann::ordered_json arr = nlohmann::ordered_json::array();
	for (const FORMATION *f : formationEnumerateAll())
	{
		nlohmann::ordered_json o = nlohmann::ordered_json::object();
		o["player"] = f->player;
		o["x"] = f->x;
		o["y"] = f->y;
		o["direction"] = f->direction;
		o["refCount"] = f->refCount;
		o["size"] = f->size;
		o["rankDist"] = f->rankDist;
		o["numLines"] = f->numLines;
		o["maxRank"] = f->maxRank;
		o["free"] = f->free;
		o["iSpeed"] = f->iSpeed;
		nlohmann::ordered_json lines = nlohmann::ordered_json::array();
		for (unsigned i = 0; i < F_MAXLINES; ++i)
		{
			lines.push_back(nlohmann::ordered_json::array({ f->asLines[i].xoffset, f->asLines[i].yoffset,
			                                        f->asLines[i].direction, f->asLines[i].member }));
		}
		o["lines"] = std::move(lines);
		nlohmann::ordered_json members = nlohmann::ordered_json::array();
		for (unsigned i = 0; i < F_MAXMEMBERS; ++i)
		{
			const F_MEMBER &m = f->asMembers[i];
			members.push_back(nlohmann::ordered_json::array({ m.line, m.next, m.dist,
			                                          m.psDroid != nullptr ? m.psDroid->id : 0u }));
		}
		o["members"] = std::move(members);
		arr.push_back(std::move(o));
	}
	j["formations"] = std::move(arr);
	return j;
}

// Validate the slot bookkeeping of a restored formation: every slot index is reachable exactly
// once via the free list + the per-line member chains (no cycles, no orphans, no double-links),
// and a slot is on a line if and only if it carries a droid id.
//
// Throws StateError on violation - a corrupt chain would otherwise loop or null-deref inside
// formationGetPos/formationLeave at sim time.
static void validateFormationChains(const FORMATION *f, const std::array<uint32_t, F_MAXMEMBERS> &slotDroidIds)
{
	std::array<bool, F_MAXMEMBERS> visited;
	visited.fill(false);
	auto walkChain = [&](SBYTE head, int lineIdx) // lineIdx: -1 = the free list
	{
		int steps = 0;
		for (SBYTE cur = head; cur != -1; cur = f->asMembers[cur].next)
		{
			// reqRange already bounded every next/member/free to [-1, F_MAXMEMBERS)
			if (visited[cur] || ++steps > F_MAXMEMBERS)
			{
				throw StateError("formation slot chain is cyclic or double-linked");
			}
			visited[cur] = true;
			if ((slotDroidIds[cur] != 0) != (lineIdx >= 0))
			{
				throw StateError("formation slot occupancy does not match its chain");
			}
			// An occupied slot's recorded line must be the chain it sits on, or formationLeave's
			// chain walk (which trusts asMembers[unit].line) would run off the end of the wrong chain.
			if (lineIdx >= 0 && f->asMembers[cur].line != lineIdx)
			{
				throw StateError("formation slot line does not match its chain");
			}
		}
	};
	walkChain(f->free, -1);
	for (int line = 0; line < f->numLines; ++line)
	{
		walkChain(f->asLines[line].member, line);
	}
	for (unsigned i = 0; i < F_MAXMEMBERS; ++i)
	{
		if (!visited[i])
		{
			throw StateError("formation slot not reachable from free list or any line");
		}
	}
}

static void readFormations(const nlohmann::ordered_json &j, uint32_t version)
{
	if (version != FORMATIONS_SECTION_VERSION)
	{
		throw StateError("unsupported formations section version");
	}
	if (!j.contains("formations"))
	{
		return;
	}
	const nlohmann::ordered_json &arr = reqArray(j.at("formations"), 0);
	// Insert REVERSED: formationRestoreInsert push_fronts (like formationNew), so reverse
	// insertion reproduces the serialized (live) per-player list order.
	for (auto it = arr.rbegin(); it != arr.rend(); ++it)
	{
		const nlohmann::ordered_json &o = *it;
		std::unique_ptr<FORMATION> f(new FORMATION()); // value-init: all fields zeroed
		f->player = reqPlayer(o.at("player"));
		f->x = o.at("x").get<int32_t>();
		f->y = o.at("y").get<int32_t>();
		f->direction = o.at("direction").get<uint16_t>();
		f->refCount = static_cast<SWORD>(reqRange(o.at("refCount").get<int>(), 0, 4096));
		f->size = static_cast<SWORD>(reqRange(o.at("size").get<int>(), 0, INT16_MAX));
		f->rankDist = static_cast<SWORD>(reqRange(o.at("rankDist").get<int>(), 0, INT16_MAX));
		f->numLines = static_cast<SWORD>(reqRange(o.at("numLines").get<int>(), 0, F_MAXLINES));
		f->maxRank = static_cast<UBYTE>(reqRange(o.at("maxRank").get<int>(), 0, UINT8_MAX));
		f->free = static_cast<SBYTE>(reqRange(o.at("free").get<int>(), -1, F_MAXMEMBERS - 1));
		f->iSpeed = o.at("iSpeed").get<uint32_t>();
		const nlohmann::ordered_json &lines = reqArray(o.at("lines"), F_MAXLINES);
		for (unsigned i = 0; i < F_MAXLINES; ++i)
		{
			const nlohmann::ordered_json &l = reqArray(lines[i], 4);
			f->asLines[i].xoffset = static_cast<SWORD>(reqRange(l[0].get<int>(), INT16_MIN, INT16_MAX));
			f->asLines[i].yoffset = static_cast<SWORD>(reqRange(l[1].get<int>(), INT16_MIN, INT16_MAX));
			f->asLines[i].direction = l[2].get<uint16_t>();
			f->asLines[i].member = static_cast<SBYTE>(reqRange(l[3].get<int>(), -1, F_MAXMEMBERS - 1));
		}
		RestoredFormationInfo info;
		const nlohmann::ordered_json &members = reqArray(o.at("members"), F_MAXMEMBERS);
		for (unsigned i = 0; i < F_MAXMEMBERS; ++i)
		{
			const nlohmann::ordered_json &m = reqArray(members[i], 4);
			f->asMembers[i].line = static_cast<SBYTE>(reqRange(m[0].get<int>(), 0, F_MAXLINES - 1));
			f->asMembers[i].next = static_cast<SBYTE>(reqRange(m[1].get<int>(), -1, F_MAXMEMBERS - 1));
			f->asMembers[i].dist = static_cast<SWORD>(reqRange(m[2].get<int>(), INT16_MIN, INT16_MAX));
			f->asMembers[i].psDroid = nullptr; // resolved as each rebuilt droid re-attaches
			info.slotDroidIds[i] = m[3].get<uint32_t>();
		}
		info.expectedMembers = f->refCount;
		validateFormationChains(f.get(), info.slotDroidIds);
		FORMATION *raw = f.release();
		formationRestoreInsert(raw);
		g_restoredFormations.emplace(raw, std::move(info));
	}
}

// Exact-coordinate lookup among the verbatim-restored formations. formationFind() matches within
// FIND_RANGE, which could bind a droid to a nearby-but-wrong formation - live data never holds two
// formations that share exact (player, x, y) (formationNew only runs after formationFind misses).
static FORMATION *findRestoredFormationExact(unsigned player, int x, int y)
{
	for (const auto &kv : g_restoredFormations)
	{
		if (kv.first->player == player && kv.first->x == x && kv.first->y == y)
		{
			return kv.first;
		}
	}
	return nullptr;
}

// Attach a rebuilt droid to its verbatim-restored formation: set the droid's back-pointer and
// resolve its slot's psDroid (if it held one). Deliberately NOT formationJoin - refCount, iSpeed,
// size and rankDist were restored verbatim and must not be re-derived.
static void formationRestoreAttachDroid(FORMATION *psFormation, DROID *psDroid)
{
	psDroid->sMove.psFormation = psFormation;
	auto it = g_restoredFormations.find(psFormation);
	ASSERT_OR_RETURN(, it != g_restoredFormations.end(), "Attach to a non-restored formation in verbatim mode");
	it->second.attachedMembers += 1;
	for (unsigned slot = 0; slot < F_MAXMEMBERS; ++slot)
	{
		if (it->second.slotDroidIds[slot] == psDroid->id)
		{
			psFormation->asMembers[slot].psDroid = psDroid;
			break;
		}
	}
}

// Post-pass after ALL droid restoration (active world + off-world + limbo):
// - verify every serialized slot id was claimed and every member re-attached
// - fail-soft on a violating (corrupt) snapshot by releasing unclaimed slots to the free list
//   and re-basing refCount on the droids actually attached, so no formation leaks or carries a
//   null-droid slot into the sim
static void finalizeRestoredFormations()
{
	for (auto &kv : g_restoredFormations)
	{
		FORMATION *f = kv.first;
		RestoredFormationInfo &info = kv.second;
		for (unsigned slot = 0; slot < F_MAXMEMBERS; ++slot)
		{
			if (info.slotDroidIds[slot] == 0 || f->asMembers[slot].psDroid != nullptr)
			{
				continue;
			}
			++g_formationRepairs;
			debug(LOG_ERROR, "Restored formation (player %u at %d,%d): slot %u droid id %u never re-attached; releasing slot",
			      f->player, f->x, f->y, slot, info.slotDroidIds[slot]);
			// Unlink the orphaned slot from its line chain and push it onto the free list
			// (formationLeave's surgery, keyed by slot index - chains are acyclic)
			const SBYTE line = f->asMembers[slot].line;
			SBYTE prev = -1;
			SBYTE cur = f->asLines[line].member;
			while (cur != -1 && cur != static_cast<SBYTE>(slot))
			{
				prev = cur;
				cur = f->asMembers[cur].next;
			}
			if (cur == static_cast<SBYTE>(slot))
			{
				if (prev == -1)
				{
					f->asLines[line].member = f->asMembers[slot].next;
				}
				else
				{
					f->asMembers[prev].next = f->asMembers[slot].next;
				}
			}
			f->asMembers[slot].next = f->free;
			f->free = static_cast<SBYTE>(slot);
		}
		if (info.attachedMembers != info.expectedMembers)
		{
			++g_formationRepairs;
			debug(LOG_ERROR, "Restored formation (player %u at %d,%d): refCount %d != re-attached members %d; re-basing",
			      f->player, f->x, f->y, info.expectedMembers, info.attachedMembers);
			f->refCount = static_cast<SWORD>(info.attachedMembers);
		}
	}
	g_restoredFormations.clear();
}

static nlohmann::ordered_json writeDroid(const DROID *d, bool onMission)
{
	nlohmann::ordered_json j = writeBaseObjectCommon(d);
	j["name"] = d->aName;
	j["originalBody"] = d->originalBody;
	j["droidType"] = static_cast<int>(d->droidType);
	j["numWeaps"] = d->numWeaps;

	nlohmann::ordered_json parts = nlohmann::ordered_json::object();
	parts["body"] = d->getBodyStats()->id.toUtf8();
	parts["brain"] = d->getBrainStats()->id.toUtf8();
	parts["propulsion"] = d->getPropulsionStats()->id.toUtf8();
	parts["repair"] = d->getRepairStats()->id.toUtf8();
	parts["ecm"] = d->getECMStats()->id.toUtf8();
	parts["sensor"] = d->getSensorStats()->id.toUtf8();
	parts["construct"] = d->getConstructStats()->id.toUtf8();
	nlohmann::ordered_json partWeapons = nlohmann::ordered_json::array();
	for (unsigned w = 0; w < d->numWeaps; ++w)
	{
		partWeapons.push_back(d->getWeaponStats(w)->id.toUtf8());
	}
	parts["weapons"] = std::move(partWeapons);
	j["parts"] = std::move(parts);

	nlohmann::ordered_json weapons = nlohmann::ordered_json::array();
	for (unsigned w = 0; w < d->numWeaps; ++w)
	{
		nlohmann::ordered_json jw = nlohmann::ordered_json::object();
		jw["ammo"] = d->asWeaps[w].ammo;
		jw["lastFired"] = d->asWeaps[w].lastFired;
		jw["shotsFired"] = d->asWeaps[w].shotsFired;
		jw["usedAmmo"] = d->asWeaps[w].usedAmmo;
		jw["rot"] = nlohmann::ordered_json::array({ d->asWeaps[w].rot.direction, d->asWeaps[w].rot.pitch, d->asWeaps[w].rot.roll });
		weapons.push_back(std::move(jw));
	}
	j["weapons"] = std::move(weapons);

	// Per-weapon-slot gameTime of the last failed nearest-target search - an intra-tick throttle.
	// Technically should be harmless across a tick boundary, but serialized so it restores exactly
	// (in the event this assumption changes in the future).
	nlohmann::ordered_json lcntf = nlohmann::ordered_json::array();
	for (unsigned w = 0; w < d->numWeaps; ++w)
	{
		lcntf.push_back(d->lastCheckNearestTargetFailed[w]);
	}
	j["lastCheckNearestTargetFailed"] = std::move(lcntf);

	j["experience"] = d->experience;
	j["kills"] = d->kills;
	// Incoming-damage accumulators (see writeStructure's expectedDamage)
	j["expectedDamageDirect"] = d->expectedDamageDirect;
	j["expectedDamageIndirect"] = d->expectedDamageIndirect;
	j["shieldPoints"] = d->shieldPoints;
	j["shieldRegenTime"] = d->shieldRegenTime;
	j["shieldInterruptRegenTime"] = d->shieldInterruptRegenTime;
	j["lastFrustratedTime"] = d->lastFrustratedTime;
	j["resistance"] = d->resistance;
	j["secondaryOrder"] = d->secondaryOrder;
	j["action"] = static_cast<int>(d->action);
	j["actionPos"] = writeVector2i(d->actionPos);
	j["actionStarted"] = d->actionStarted;
	j["actionPoints"] = d->actionPoints;
	j["group"] = d->group;
	j["repairGroup"] = d->repairGroup;
	if (d->psGroup != nullptr)
	{
		j["aigroup"] = d->psGroup->id;
		j["aigroupType"] = static_cast<int>(d->psGroup->type);
	}
	if (hasCommander(d) && d->psGroup->psCommander->died <= NOT_CURRENT_LIST)
	{
		j["commander"] = d->psGroup->psCommander->id;
	}
	// For a command droid, serialize its group's member ids in psList order. Command-group iteration
	// order is sync-relevant (order.cpp syncDebug + DORDER_RECOVER tie-break), and the members re-attach
	// from the flat per-player list in an order that would not otherwise reproduce psList. The commander
	// itself is psCommander, not a psList entry. Restored via the reverse-add pass in readDroidListPass1.
	if (d->droidType == DROID_COMMAND && d->psGroup != nullptr && d->psGroup->type == GT_COMMAND
	    && d->psGroup->psCommander == d)
	{
		nlohmann::ordered_json members = nlohmann::ordered_json::array();
		for (const DROID *psMember : d->psGroup->psList)
		{
			members.push_back(psMember->id);
		}
		j["cmdGroupMembers"] = std::move(members);
	}

	j["order"] = writeDroidOrder(d->order);
	nlohmann::ordered_json orderList = nlohmann::ordered_json::array();
	for (int i = 0; i < d->listSize; ++i)
	{
		orderList.push_back(writeDroidOrder(d->asOrderList[i]));
	}
	j["orderList"] = std::move(orderList);
	j["listSize"] = d->listSize;

	nlohmann::ordered_json actionTarget = nlohmann::ordered_json::array();
	for (int w = 0; w < MAX_WEAPONS; ++w)
	{
		actionTarget.push_back(writeObjRef(d->psActionTarget[w]));
	}
	j["actionTarget"] = std::move(actionTarget);
	j["baseStruct"] = writeObjRef(d->psBaseStruct);

	nlohmann::ordered_json mv = nlohmann::ordered_json::object();
	mv["status"] = static_cast<int>(d->sMove.Status);
	mv["pathIndex"] = d->sMove.pathIndex;
	nlohmann::ordered_json path = nlohmann::ordered_json::array();
	for (const Vector2i &p : d->sMove.asPath)
	{
		path.push_back(writeVector2i(p));
	}
	mv["path"] = std::move(path);
	mv["destination"] = writeVector2i(d->sMove.destination);
	mv["src"] = writeVector2i(d->sMove.src);
	mv["target"] = writeVector2i(d->sMove.target);
	mv["speed"] = d->sMove.speed;
	mv["moveDir"] = d->sMove.moveDir;
	mv["bumpDir"] = d->sMove.bumpDir;
	mv["vertSpeed"] = d->sMove.iVertSpeed;
	mv["bumpTime"] = d->sMove.bumpTime;
	mv["shuffleStart"] = d->sMove.shuffleStart;
	mv["lastBump"] = d->sMove.lastBump;
	mv["pauseTime"] = d->sMove.pauseTime;
	mv["bumpPos"] = writeVector2i(d->sMove.bumpPos.xy());
	// Waypoint-give-up counter: accumulates over time to loosen the "reached waypoint" threshold so a
	// lingering droid eventually advances (moveReachedWayPoint). If reset to 0 on restore, a droid mid-
	// accumulation would advance a different tick than the original, diverging its path progress.
	mv["tolerance"] = d->sMove.tolerance;
	// The record `tolerance` is grown from at the end of a route.
	// Restoring the counter while its record started over would grow the total again from a different tick.
	mv["settleTime"] = d->sMove.settleTime;
	mv["settleBest"] = d->sMove.settleBest;
	// The backoff stall clock.
	mv["routeRetryUntil"] = d->sMove.routeRetryUntil;
	mv["routeRetryStreak"] = d->sMove.routeRetryStreak;
	mv["backoffPos"] = writeVector2i(d->sMove.backoffPos);
	mv["backoffTime"] = d->sMove.backoffTime;
	mv["backoffUntil"] = d->sMove.backoffUntil;
	mv["stillPos"] = writeVector2i(d->sMove.stillPos);
	mv["stillSince"] = d->sMove.stillSince;
	j["move"] = std::move(mv);

	if (d->sMove.psFormation != nullptr)
	{
		nlohmann::ordered_json f = nlohmann::ordered_json::object();
		f["direction"] = d->sMove.psFormation->direction;
		f["x"] = d->sMove.psFormation->x;
		f["y"] = d->sMove.psFormation->y;
		j["formation"] = std::move(f);
	}

	j["underRepair"] = d->underRepair;
	j["onMission"] = onMission;
	// Selection is UI state, except for a campaign transporter: the mission code selects it (so the camera tracks
	// it), and orderDroidBase refuses non-transport orders to a selected campaign transporter.
	if (d->isTransporter() && d->selected)
	{
		j["selected"] = true;
	}
	return j;
}

// Serialize a per-player droid list (with transporter cargo). onMission marks droids that are
// not live on the active map (off-world / limbo), affecting how they are reconstructed.
static nlohmann::ordered_json writeDroidList(const PerPlayerDroidLists &lists, bool onMission)
{
	nlohmann::ordered_json arr = nlohmann::ordered_json::array();
	for (unsigned p = 0; p < MAX_PLAYERS; ++p)
	{
		for (const DROID *psDroid : lists[p])
		{
			arr.push_back(writeDroid(psDroid, onMission));
			if (psDroid->isTransporter() && psDroid->psGroup != nullptr)
			{
				for (const DROID *psCargo : psDroid->psGroup->psList)
				{
					if (psCargo != psDroid)
					{
						arr.push_back(writeDroid(psCargo, onMission));
					}
				}
			}
		}
	}
	return arr;
}

/// Resolve a component stat index by id string, falling back to the null component (index 0)
template <typename T>
static T compIndexFromId(COMPONENT_TYPE compType, const WzString &name)
{
	const int idx = getCompFromID(compType, name);
	return static_cast<T>(idx >= 0 ? idx : 0);
}

/// Pass 1: construct the droid (from a fake template), restore scalar/movement state and group membership.
/// Records id -> droid for pass 2. Does NOT add to the per-player list (done separately).
static void readDroidPass1(GameWorld &world, const nlohmann::ordered_json &j, std::unordered_map<int, DROID_GROUP *> &groupMap,
                           std::unordered_map<uint32_t, DROID *> &droidById)
{
	DROID_TEMPLATE templ;
	templ.name = WzString::fromUtf8(j.at("name").get<std::string>());
	templ.droidType = static_cast<DROID_TYPE>(j.at("droidType").get<int>());
	// Clamp to [0, MAX_WEAPONS]: numWeaps is copied to the unsigned BASE_OBJECT::numWeaps and bounds the
	// asWeaps[MAX_WEAPONS] restore loop, so a negative or overlarge value must not get through.
	templ.numWeaps = static_cast<int8_t>(std::clamp(j.at("numWeaps").get<int>(), 0, static_cast<int>(MAX_WEAPONS)));
	const nlohmann::ordered_json &parts = j.at("parts");
	const auto part = [&parts](COMPONENT_TYPE compType, const char *key, const char *nullName)
	{
		return compIndexFromId<uint8_t>(compType, WzString::fromUtf8(parts.value(key, nullName)));
	};
	templ.asParts[COMP_BODY] = part(COMP_BODY, "body", "ZNULLBODY");
	templ.asParts[COMP_BRAIN] = part(COMP_BRAIN, "brain", "ZNULLBRAIN");
	templ.asParts[COMP_PROPULSION] = part(COMP_PROPULSION, "propulsion", "ZNULLPROP");
	templ.asParts[COMP_REPAIRUNIT] = part(COMP_REPAIRUNIT, "repair", "ZNULLREPAIR");
	templ.asParts[COMP_ECM] = part(COMP_ECM, "ecm", "ZNULLECM");
	templ.asParts[COMP_SENSOR] = part(COMP_SENSOR, "sensor", "ZNULLSENSOR");
	templ.asParts[COMP_CONSTRUCT] = part(COMP_CONSTRUCT, "construct", "ZNULLCONSTRUCT");
	const nlohmann::ordered_json &partWeapons = parts.at("weapons");
	for (int w = 0; w < MAX_WEAPONS; ++w)
	{
		const std::string wid = (static_cast<size_t>(w) < partWeapons.size()) ? partWeapons[w].get<std::string>() : "ZNULLWEAPON";
		templ.asWeaps[w] = compIndexFromId<uint32_t>(COMP_WEAPON, WzString::fromUtf8(wid));
	}

	const uint32_t id = j.at("id").get<uint32_t>();
	const nlohmann::ordered_json &jpos = reqArray(j.at("pos"), 3);
	Position pos(jpos[0].get<int32_t>(), jpos[1].get<int32_t>(), jpos[2].get<int32_t>());
	const nlohmann::ordered_json &jrot = reqArray(j.at("rot"), 3);
	const Rotation rot(jrot[0].get<uint16_t>(), jrot[1].get<uint16_t>(), jrot[2].get<uint16_t>());
	const unsigned player = j.at("player").get<unsigned>();
	const bool onMission = j.value("onMission", false);
	if (!onMission && world.map.tiles == nullptr)
	{
		throw StateError("droid in a world without a map, id " + std::to_string(j.at("id").get<uint32_t>()));
	}

	// Mirror loadSaveDroid: an off-map coordinate (ex. a flying-in transporter's cargo parked at
	// INVALID_XY) would make reallyBuildDroid's map_Height() query assert. Clamp non-mission positions
	// into the map first - the cargo's real position is driven by its transporter, not this stored value.
	if (!onMission)
	{
		pos.x = clip(pos.x, world_coord(1), world_coord(world.map.width - 1));
		pos.y = clip(pos.y, world_coord(1), world_coord(world.map.height - 1));
	}

	if (droidById.count(id) != 0)
	{
		throw StateError("duplicate droid id " + std::to_string(id));
	}
	DROID *d = reallyBuildDroid(world, &templ, pos, player, onMission, rot, id);
	if (d == nullptr)
	{
		throw StateError("failed to reconstruct droid id " + std::to_string(id));
	}
	droidById[id] = d;

	d->originalBody = j.at("originalBody").get<uint32_t>(); // must precede body (CHECK_DROID)
	if (d->originalBody == 0)
	{
		throw StateError("droid originalBody is 0, id " + std::to_string(id));
	}
	readBaseObjectCommon(j, d);
	d->experience = j.at("experience").get<uint32_t>();
	d->kills = j.at("kills").get<uint32_t>();
	d->expectedDamageDirect = j.value("expectedDamageDirect", 0u); // world v1: rebuilt from the projectiles instead
	d->expectedDamageIndirect = j.value("expectedDamageIndirect", 0u);
	if (j.contains("lastCheckNearestTargetFailed"))
	{
		const nlohmann::ordered_json &lcntf = j.at("lastCheckNearestTargetFailed");
		for (unsigned w = 0; w < d->numWeaps && w < lcntf.size() && w < MAX_WEAPONS; ++w)
		{
			d->lastCheckNearestTargetFailed[w] = lcntf[w].get<uint32_t>();
		}
	}
	d->shieldPoints = j.at("shieldPoints").get<int32_t>();
	d->shieldRegenTime = j.at("shieldRegenTime").get<uint32_t>();
	d->shieldInterruptRegenTime = j.at("shieldInterruptRegenTime").get<uint32_t>();
	d->lastFrustratedTime = j.at("lastFrustratedTime").get<uint32_t>();
	d->resistance = j.at("resistance").get<int>();
	d->secondaryOrder = j.at("secondaryOrder").get<uint32_t>();
	d->secondaryOrderPending = d->secondaryOrder;
	const int action = j.at("action").get<int>();
	if (!validDroidAction(action))
	{
		throw StateError("droid action out of range");
	}
	d->action = static_cast<DROID_ACTION>(action);
	d->actionPos = readVector2i(j.at("actionPos"));
	d->actionStarted = j.at("actionStarted").get<uint32_t>();
	d->actionPoints = j.at("actionPoints").get<int>();
	d->group = validControlGroupOrNone(j.at("group").get<uint8_t>());
	d->repairGroup = validControlGroupOrNone(j.at("repairGroup").get<uint8_t>());

	const nlohmann::ordered_json &weapons = j.at("weapons");
	for (unsigned w = 0; w < d->numWeaps && w < weapons.size() && w < MAX_WEAPONS; ++w)
	{
		if (d->asWeaps[w].nStat > 0)
		{
			d->asWeaps[w].ammo = weapons[w].at("ammo").get<uint32_t>();
			d->asWeaps[w].lastFired = weapons[w].at("lastFired").get<uint32_t>();
			d->asWeaps[w].shotsFired = weapons[w].at("shotsFired").get<uint32_t>();
			d->asWeaps[w].usedAmmo = weapons[w].at("usedAmmo").get<uint32_t>();
			const nlohmann::ordered_json &jr = reqArray(weapons[w].at("rot"), 3);
			d->asWeaps[w].rot.direction = jr[0].get<uint16_t>();
			d->asWeaps[w].rot.pitch = jr[1].get<uint16_t>();
			d->asWeaps[w].rot.roll = jr[2].get<uint16_t>();
		}
	}

	// Group membership (mirrors loadSaveDroid). Transporter/command droids were created with
	// their own group by reallyBuildDroid - members map back to it by saved group id.
	const int aigroup = j.value("aigroup", -1);
	if (aigroup >= 0)
	{
		auto it = groupMap.find(aigroup);
		if (it != groupMap.end() && d->isTransporter())
		{
			throw StateError("transporter in another droid's group, id " + std::to_string(id));
		}
		if (it != groupMap.end())
		{
			// Transporter cargo AND command-group members are deferred to readDroidListPass1's reverse
			// insertion pass: DROID_GROUP::add prepends (push_front), so adding them here in forward
			// (priority-sorted) order would not reproduce the saved psList order. Both are serialized in
			// psList order (cargo inline after its transporter, command members via "cmdGroupMembers" on
			// the commander) and re-added in reverse there. Other group types (GT_NORMAL) add here.
			const bool isTransporterCargo = (it->second->type == GT_TRANSPORTER && !d->isTransporter());
			const bool isCommandMember = (it->second->type == GT_COMMAND);
			if (!isTransporterCargo && !isCommandMember)
			{
				it->second->add(d);
			}
			else if (d->psGroup != nullptr)
			{
				// A command droid that is itself transporter cargo was given its own fresh group by
				// reallyBuildDroid. Its real group is the transporter's (re-added in the deferred reverse
				// pass), so drop that spurious group now: otherwise it lingers until the reverse pass and
				// its lowest-free id can collide with a later owner's grpReassignId (ex. another command
				// group that saved the same id).
				d->psGroup->remove(d);
			}
		}
		else if (d->isTransporter() || d->droidType == DROID_COMMAND)
		{
			if (d->psGroup != nullptr)
			{
				// Restore the group's saved id (grpCreate assigned a fresh lowest-free id during
				// reallyBuildDroid - the id round-trips as the "aigroup" membership key).
				// Collision-free: owners are built before their members (droidLoadPriority sort),
				// and every group already in the manager holds its final saved id, so the target
				// slot is never occupied.
				grpReassignId(d->psGroup, aigroup);
				groupMap[aigroup] = d->psGroup;
			}
		}
		else if (j.value("aigroupType", -1) == static_cast<int>(GT_NORMAL))
		{
			// A plain group has no droid that creates it on construction: it is what is left of a command group
			// whose commander died (or a transporter group whose transporter left it).
			DROID_GROUP *psGroup = grpCreate();
			grpReassignId(psGroup, aigroup);
			groupMap[aigroup] = psGroup;
			psGroup->add(d);
		}
		if (d->psGroup != nullptr && d->psGroup->type == GT_TRANSPORTER)
		{
			d->selected = false;
			if (!d->isTransporter())
			{
				visRemoveVisibility(d, world.map);
			}
		}
	}
	else if (d->psGroup != nullptr)
	{
		d->psGroup->remove(d);
	}

	// Movement state:
	const nlohmann::ordered_json &mv = j.at("move");
	d->sMove.Status = static_cast<MOVE_STATUS>(reqRange(mv.at("status").get<int>(), MOVEINACTIVE, MOVESHUFFLE));
	const nlohmann::ordered_json &path = mv.at("path");
	if (!path.is_array())
	{
		throw StateError("droid move.path must be an array");
	}
	const int savedPathIndex = reqRange(mv.at("pathIndex").get<int>(), 0, static_cast<int>(path.size()));
	std::vector<Vector2i> route(path.size());
	for (size_t p = 0; p < path.size(); ++p)
	{
		route[p] = readVector2i(path[p]);
	}
	d->sMove.setRoute(std::move(route), savedPathIndex);
	d->sMove.destination = readVector2i(mv.at("destination"));
	d->sMove.src = readVector2i(mv.at("src"));
	d->sMove.target = readVector2i(mv.at("target"));
	d->sMove.speed = mv.at("speed").get<int>();
	d->sMove.moveDir = mv.at("moveDir").get<uint16_t>();
	d->sMove.bumpDir = mv.at("bumpDir").get<uint16_t>();
	d->sMove.iVertSpeed = mv.at("vertSpeed").get<int>();
	d->sMove.bumpTime = mv.at("bumpTime").get<uint32_t>();
	d->sMove.shuffleStart = mv.at("shuffleStart").get<uint32_t>();
	d->sMove.lastBump = mv.at("lastBump").get<uint32_t>();
	d->sMove.pauseTime = mv.at("pauseTime").get<uint32_t>();
	const Vector2i bp = readVector2i(mv.at("bumpPos"));
	d->sMove.bumpPos = Vector3i(bp.x, bp.y, 0);
	d->sMove.tolerance = mv.at("tolerance").get<uint32_t>();
	d->sMove.settleTime = mv.value("settleTime", static_cast<uint32_t>(0));
	d->sMove.settleBest = mv.value("settleBest", static_cast<int32_t>(0));
	d->sMove.routeRetryUntil = mv.value("routeRetryUntil", static_cast<uint32_t>(0));
	d->sMove.routeRetryStreak = static_cast<uint16_t>(mv.value("routeRetryStreak", static_cast<uint32_t>(0)));
	if (mv.contains("backoffPos"))
	{
		d->sMove.backoffPos = readVector2i(mv.at("backoffPos"));
	}
	d->sMove.backoffTime = mv.value("backoffTime", static_cast<uint32_t>(0));
	d->sMove.backoffUntil = mv.value("backoffUntil", static_cast<uint32_t>(0));
	if (mv.contains("stillPos"))
	{
		d->sMove.stillPos = readVector2i(mv.at("stillPos"));
	}
	d->sMove.stillSince = mv.value("stillSince", static_cast<uint32_t>(0));

	d->underRepair = static_cast<uint16_t>(j.at("underRepair").get<uint32_t>());
	if (d->isTransporter())
	{
		d->selected = j.value("selected", false);
	}

	// Formation (movement formation), if any: attach to the verbatim-restored formation
	// (exact-coordinate match; formationFind's FIND_RANGE could bind a nearby wrong one).
	// No formationJoin - its state is already exact (see the formations section above).
	if (j.contains("formation"))
	{
		const nlohmann::ordered_json &f = j.at("formation");
		const int fx = f.at("x").get<int>();
		const int fy = f.at("y").get<int>();
		FORMATION *restored = findRestoredFormationExact(d->player, fx, fy);
		if (restored != nullptr)
		{
			formationRestoreAttachDroid(restored, d);
		}
		else
		{
			// Invariant violation (droid references a formation the section does not carry):
			// fail soft by re-deriving so the droid is at least tracked. Find-first so
			// co-members of the same lost formation share one re-derived formation.
			debug(LOG_ERROR, "Droid %u references formation at (%d,%d) missing from the formations section", d->id, fx, fy);
			d->sMove.psFormation = formationFind(d->player, fx, fy);
			if (d->sMove.psFormation != nullptr)
			{
				formationJoin(d->sMove.psFormation, d);
			}
			else if (formationNew(&d->sMove.psFormation, d->player, FT_LINE, fx, fy, f.at("direction").get<uint16_t>()))
			{
				formationJoin(d->sMove.psFormation, d);
			}
		}
	}

	// NOTE: Unlike legacy loadSaveDroid we do NOT re-issue a path-finding route here for a droid in
	// MOVEWAITROUTE. Legacy saves omit the movement path, so they must re-path on load, but the snapshot
	// serializes the complete sMove (status, path, pathIndex, destination), so MOVEWAITROUTE is
	// restored verbatim. The droid is not stuck: the next tick's moveUpdateDroid MOVEWAITROUTE case
	// calls moveDroidTo(), re-issuing the route exactly as the original run did on its next tick.
	// Re-pathing here would instead force MOVEINACTIVE/MOVENAVIGATE and, on route failure,
	// actionDroid(DACTION_SULK) - clobbering the authoritative restored action/actionStarted and
	// breaking the round-trip / deterministic resume.

	// Sync the render interpolation baseline. A freshly reconstructed droid keeps the prevSpacetime
	// that buildDroid set at construction time, which can match the restored time and trigger a
	// "Spacetime overlap!" assert (prevSpacetime.time == time) on the first render frame. Mirror the
	// engine idiom: prevSpacetime = current spacetime with time - 1, so interpolation is stable and
	// non-overlapping (same pos/rot, distinct time).
	d->prevSpacetime = getSpacetime(d);
	d->prevSpacetime.time = d->time - 1;
}

/// Pass 2: resolve cross-references now that all objects exist (and droids are in lists).
static void readDroidPass2(const nlohmann::ordered_json &j, std::unordered_map<uint32_t, DROID *> &droidById)
{
	const uint32_t id = j.at("id").get<uint32_t>();
	auto it = droidById.find(id);
	if (it == droidById.end())
	{
		throw StateError("droid pass 2: object not found, id " + std::to_string(id));
	}
	DROID *d = it->second;

	d->listSize = std::max(0, std::min(j.at("listSize").get<int>(), 10000));
	const nlohmann::ordered_json &orderList = j.at("orderList");
	d->asOrderList.resize(d->listSize);
	for (int i = 0; i < d->listSize && static_cast<size_t>(i) < orderList.size(); ++i)
	{
		readDroidOrder(orderList[i], d->asOrderList[i]);
	}
	d->listPendingBegin = 0;

	const nlohmann::ordered_json &actionTarget = j.at("actionTarget");
	for (int w = 0; w < MAX_WEAPONS && static_cast<size_t>(w) < actionTarget.size(); ++w)
	{
		d->psActionTarget[w] = readObjRef(actionTarget[w]);
	}

	BASE_OBJECT *base = readObjRef(j.at("baseStruct"));
	if (base != nullptr && base->type == OBJ_STRUCTURE)
	{
		setSaveDroidBase(d, static_cast<STRUCTURE *>(base));
	}

	// NOTE: Command-group membership is NOT re-established here via cmdDroidAddDroid. The droid was
	// already added to its commander's group in pass 1 (the same psGroup->add() call cmdDroidAddDroid
	// makes), and hasCommander()/the commander relationship derive from that group (psGroup->psCommander).
	// cmdDroidAddDroid is the gameplay "assign unit to commander" path: it issues orderDroidObj(DORDER_GUARD),
	// syncs secondary states from the commander, and resets group/repairGroup - all of which would clobber
	// the authoritative restored action/order/secondaryOrder/group state (and double-add the droid).
	// The saved "commander" field is therefore advisory only - membership comes from "aigroup".

	readDroidOrder(j.at("order"), d->order);

	// Drop queued orders whose target is missing, and end the action if its target is missing
	if (!validTargetForRestoredOrder(d->order) && d->order.psObj != nullptr)
	{
		throw StateError("droid order target has the wrong type, id " + std::to_string(id));
	}
	for (int i = 0; i < d->listSize; ++i)
	{
		const DroidOrder &queued = d->asOrderList[i];
		if (!validTargetForRestoredOrder(queued))
		{
			if (queued.psObj != nullptr)
			{
				throw StateError("queued droid order target has the wrong type, id " + std::to_string(id));
			}
			orderDroidListEraseRange(d, i, i + 1);
			--i;
		}
	}
	if (!validTargetForAction(d->action, d->psActionTarget[0]))
	{
		if (d->psActionTarget[0] != nullptr)
		{
			throw StateError("droid action target has the wrong type, id " + std::to_string(id));
		}
		d->action = DACTION_NONE;
	}
	if (d->psGroup != nullptr && d->psGroup->type == GT_TRANSPORTER && !d->isTransporter())
	{
		d->order = DroidOrder(DORDER_NONE);
		orderDroidListEraseRange(d, 0, d->listSize);
		d->action = DACTION_NONE;
		for (unsigned w = 0; w < MAX_WEAPONS; ++w)
		{
			setDroidActionTarget(d, nullptr, w);
		}
	}
}

/// Construction priority: transporters/commanders must be built before the droids they hold/lead.
static int droidLoadPriority(const nlohmann::ordered_json &j)
{
	switch (static_cast<DROID_TYPE>(j.at("droidType").get<int>()))
	{
	case DROID_TRANSPORTER:      return 3;
	case DROID_SUPERTRANSPORTER: return 2;
	case DROID_COMMAND:          return 1;
	default:                     return 0;
	}
}

// What pass 1 of a droid list leaves for its pass 2.
struct DroidListRestore
{
	std::unordered_map<int, DROID_GROUP *> groupMap;
	std::unordered_map<uint32_t, DROID *> droidById;
};

// Reconstruct a droid list, pass 1: construct in priority order (transporters/commanders first so their groups
// exist) and insert into targetList in the host's order (reverse rebuild of the prepending list). The
// cross-references are resolved by readDroidListPass2, once every world has been constructed.
// constructWorld supplies the build context (container/map).
static void readDroidListPass1(GameWorld &constructWorld, PerPlayerDroidLists &targetList, const nlohmann::ordered_json &jdroids, DroidListRestore &restore)
{
	std::unordered_map<int, DROID_GROUP *> &groupMap = restore.groupMap;
	std::unordered_map<uint32_t, DROID *> &droidById = restore.droidById;
	std::vector<size_t> order(jdroids.size());
	for (size_t i = 0; i < jdroids.size(); ++i)
	{
		order[i] = i;
	}
	std::stable_sort(order.begin(), order.end(),
		[&jdroids](size_t a, size_t b) { return droidLoadPriority(jdroids[a]) > droidLoadPriority(jdroids[b]); });
	for (size_t idx : order)
	{
		readDroidPass1(constructWorld, jdroids[idx], groupMap, droidById);
	}
	// Insert in reverse order (prepend -> reproduces original order). Transporter cargo is kept out of
	// the per-player list and instead added to its transporter's group here, also in reverse order, so
	// DROID_GROUP::add's push_front reproduces the saved psList order (cargo is serialized in psList
	// order). Cargo membership is deferred to here (not pass 1) precisely so it can be added in reverse.
	for (size_t i = jdroids.size(); i-- > 0; )
	{
		const nlohmann::ordered_json &jd = jdroids[i];
		DROID *d = droidById.at(jd.at("id").get<uint32_t>());
		DROID_GROUP *transporterGrp = nullptr;
		const int aigroup = jd.value("aigroup", -1);
		if (aigroup >= 0 && !d->isTransporter())
		{
			auto it = groupMap.find(aigroup);
			if (it != groupMap.end() && it->second->type == GT_TRANSPORTER)
			{
				transporterGrp = it->second;
			}
		}
		if (transporterGrp != nullptr)
		{
			transporterGrp->add(d);
			d->selected = false;
			visRemoveVisibility(d, constructWorld.map);
		}
		else
		{
			addDroid(d, targetList);
			if (aigroup < 0 && d->psGroup != nullptr)
			{
				d->psGroup->remove(d);
			}
		}
	}
	// Re-establish command-group membership in the saved psList order (deferred out of pass 1). Members
	// were serialized in psList order on their commander ("cmdGroupMembers") - DROID_GROUP::add prepends,
	// so add them in reverse to reproduce that order (sync-relevant: order.cpp iterates psList). The
	// commander is psCommander (not a psList entry) and its group already exists from pass 1.
	for (const nlohmann::ordered_json &jd : jdroids)
	{
		if (!jd.contains("cmdGroupMembers"))
		{
			continue;
		}
		DROID *psCommander = droidById.at(jd.at("id").get<uint32_t>());
		if (psCommander->psGroup == nullptr)
		{
			continue;
		}
		// Only written for a commander leading its command group (writeDroid)
		if (psCommander->droidType != DROID_COMMAND || psCommander->psGroup->type != GT_COMMAND || psCommander->psGroup->psCommander != psCommander)
		{
			throw StateError("cmdGroupMembers on a droid that doesn't lead a command group");
		}
		const nlohmann::ordered_json &members = jd.at("cmdGroupMembers");
		for (size_t i = members.size(); i-- > 0; )
		{
			auto it = droidById.find(members[i].get<uint32_t>());
			if (it != droidById.end())
			{
				// Members aren't in any group yet (pass 1 defers them)
				DROID *psMember = it->second;
				if (psMember->psGroup != nullptr || psMember->isTransporter() || psMember->droidType == DROID_COMMAND || psMember->player != psCommander->player)
				{
					throw StateError("invalid command group member, id " + std::to_string(psMember->id));
				}
				psCommander->psGroup->add(psMember);
			}
		}
	}
}

static void readDroidListPass2(const nlohmann::ordered_json &jdroids, DroidListRestore &restore)
{
	for (const nlohmann::ordered_json &jd : jdroids)
	{
		readDroidPass2(jd, restore.droidById);
	}
}

// MARK: - Per-tile dynamic map state
//
// Only the authoritative state that is NOT rebuilt from objects:
// - the explored (fog-of-war) bitmask and fire (BITS_ON_FIRE + fireEndTime)
//
// Sensor/jammer/watcher coverage is rebuilt by visTilesUpdate during object reconstruction.
// Terrain (texture/height/water) comes from the map file. Continents/aux maps are recomputed.
// Applied AFTER objects so the explored set is exactly the saved (authoritative) one rather
// than only what restored objects re-reveal.

static nlohmann::ordered_json writeMapDynamic(const GameWorld &world)
{
	nlohmann::ordered_json j = nlohmann::ordered_json::object();
	j["width"] = world.map.width;
	j["height"] = world.map.height;
	nlohmann::ordered_json explored = nlohmann::ordered_json::array();
	nlohmann::ordered_json fire = nlohmann::ordered_json::array();
	if (world.map.tiles)
	{
		const size_t n = static_cast<size_t>(world.map.width) * static_cast<size_t>(world.map.height);
		for (size_t i = 0; i < n; ++i)
		{
			const MAPTILE &t = world.map.tiles[i];
			explored.push_back(t.tileExploredBits);
			if (t.tileInfoBits & BITS_ON_FIRE)
			{
				nlohmann::ordered_json f = nlohmann::ordered_json::object();
				f["i"] = static_cast<uint32_t>(i);
				f["t"] = t.fireEndTime;
				fire.push_back(std::move(f));
			}
		}
	}
	j["explored"] = std::move(explored);
	j["fire"] = std::move(fire);
	return j;
}

static void readMapDynamic(GameWorld &world, const nlohmann::ordered_json &j)
{
	if (!world.map.tiles)
	{
		return; // no map loaded (i.e. the early-CLI self-test)
	}
	const int w = j.at("width").get<int>();
	const int h = j.at("height").get<int>();
	if (w != world.map.width || h != world.map.height)
	{
		throw StateError("map dynamic state dimensions mismatch");
	}
	const size_t n = static_cast<size_t>(w) * static_cast<size_t>(h);
	const nlohmann::ordered_json &explored = j.at("explored");
	if (!explored.is_array() || explored.size() != n)
	{
		throw StateError("map dynamic explored array size mismatch");
	}
	for (size_t i = 0; i < n; ++i)
	{
		world.map.tiles[i].tileExploredBits = static_cast<PlayerMask>(explored[i].get<uint32_t>());
		world.map.tiles[i].tileInfoBits &= ~BITS_ON_FIRE;
		world.map.tiles[i].fireEndTime = 0;
	}
	world.map.burningTiles.clear();
	world.map.burningTilesValid = false;  // mapUpdate() rebuilds the list
	for (const nlohmann::ordered_json &f : j.at("fire"))
	{
		const size_t i = f.at("i").get<uint32_t>();
		if (i < n)
		{
			world.map.tiles[i].fireEndTime = f.at("t").get<uint16_t>();
			world.map.tiles[i].tileInfoBits |= BITS_ON_FIRE;
		}
	}
}

// MARK: - Danger maps (Skirmish/MP AI threat/danger overlay)
//
// The skirmish danger system (map.cpp) refreshes one player's threat/danger overlay per
// GAME_TICKS_FOR_DANGER in a round-robin, so a running client holds STAGGERED per-player maps (each up
// to maxPlayers*2s stale). The schedule (lastDangerUpdate / lastDangerPlayer) round-trips in the
// determinism core, but the staggered CONTENT is otherwise recomputed all-fresh-at-tick-T by mapInit on
// cold load and would diverge for any player whose threat footprint changed since its last slot. astar
// reads AUXBITS_THREAT for AI ground moves and safeDest() reads AUXBITS_DANGER, so a single diverged AI
// path cascades into a permanent desync. Campaign is exempt (no danger thread).
// We serialize:
//   - Per-player auxMap[p] DANGER|THREAT|AATHREAT bits, p in [0, MAX_PLAYERS) - the harvested overlays
//     (the full range mapInit() initializes. Players in [game.maxPlayers, MAX_PLAYERS) are never refreshed
//     by the round-robin but keep init-time danger that fpath still reads, so they must be saved too).
//   - The in-flight working buffer auxMap[MAX_PLAYERS+AUX_DANGERMAP] (verbatim) + blockMap[AUX_DANGERMAP],
//     i.e. the inputs dangerFloodFill() reads for lastDangerPlayer (its DANGER/TEMPORARY scratch bits are
//     recomputed by the worker on restart, so they ride along harmlessly).
// The worker's DANGER output for the in-flight player is NOT stored: on restore the restarted thread
// re-floods it deterministically from the restored working THREAT/NONPASSABLE + blockMap + start pos.
constexpr uint32_t DANGER_SECTION_VERSION = 1;
constexpr uint8_t DANGER_OVERLAY_BITS = AUXBITS_DANGER | AUXBITS_THREAT | AUXBITS_AATHREAT;

static nlohmann::ordered_json writeDangerMaps(const GameWorld &world)
{
	nlohmann::ordered_json j = nlohmann::ordered_json::object();
	j["version"] = DANGER_SECTION_VERSION;
	// Only SKIRMISH runs the danger thread/overlay (campaign is exempt) - nothing to store otherwise.
	if (game.type != LEVEL_TYPE::SKIRMISH || !world.map.tiles || !world.map.auxMap[0])
	{
		j["present"] = false;
		return j;
	}
	j["present"] = true;
	j["width"] = world.map.width;
	j["height"] = world.map.height;
	// mapInit() initializes the danger overlay for ALL MAX_PLAYERS players, but mapUpdate's round-robin
	// only REFRESHES game.maxPlayers of them (% game.maxPlayers). Players in [maxPlayers, MAX_PLAYERS) thus
	// keep static init-time danger that fpath still reads for any droids they own (astar AUXBITS_THREAT).
	// On cold-load the snapshot-aware mapInit skips the re-init, so we must serialize the FULL MAX_PLAYERS
	// range - storing only game.maxPlayers loses those players' overlay and desyncs their AI pathfinding.
	j["maxPlayers"] = game.maxPlayers; // informational (not used to size the overlay array on read)
	const int numOverlays = MAX_PLAYERS;
	j["numPlayerOverlays"] = numOverlays;
	const size_t n = static_cast<size_t>(world.map.width) * static_cast<size_t>(world.map.height);

	// Per-player harvested overlay bits. auxMap[p] (p < MAX_PLAYERS) is only written by the main thread
	// (mapUpdate's auxMapRestore), so these reads do not race the worker.
	// Per-player harvested overlay bits, one base64 byte blob per player.
	nlohmann::ordered_json players = nlohmann::ordered_json::array();
	for (int p = 0; p < numOverlays; ++p)
	{
		std::vector<uint8_t> bytes(n);
		const uint8_t *aux = world.map.auxMap[p].get();
		for (size_t i = 0; i < n; ++i)
		{
			bytes[i] = static_cast<uint8_t>(aux[i] & DANGER_OVERLAY_BITS);
		}
		players.push_back(base64Encode(bytes));
	}
	j["players"] = std::move(players);

	// In-flight working buffer + danger blocking snapshot. The worker WRITES the working buffer, so park
	// it for the duration of this read (no-op when no worker is running, i.e. the headless self-test).
	const bool parked = mapDangerSerializeBegin();
	std::vector<uint8_t> work(n);
	std::vector<uint8_t> blockDanger(n);
	const uint8_t *wb = world.map.auxMap[MAX_PLAYERS + AUX_DANGERMAP].get();
	const uint8_t *bd = world.map.blockMap[AUX_DANGERMAP].get();
	// Only the worker's inputs are saved. Its outputs (DANGER, and the TEMPORARY scratch bit) are reset by every
	// flood (dangerFloodFill) and recomputed by the restarted worker, and would record how far it had got.
	constexpr uint8_t DANGER_WORKER_OUTPUT_BITS = AUXBITS_DANGER | AUXBITS_TEMPORARY;
	for (size_t i = 0; i < n; ++i)
	{
		work[i] = static_cast<uint8_t>(wb[i] & ~DANGER_WORKER_OUTPUT_BITS);
		blockDanger[i] = bd[i];
	}
	mapDangerSerializeEnd(parked);
	j["work"] = base64Encode(work);
	j["blockDanger"] = base64Encode(blockDanger);
	return j;
}

static void readDangerMaps(GameWorld &world, const nlohmann::ordered_json &j, uint32_t version)
{
	if (version != DANGER_SECTION_VERSION)
	{
		throw StateError("unsupported dangerMaps section version");
	}
	if (!j.value("present", false))
	{
		return; // campaign / no danger overlay serialized - mapInit recomputes fresh as usual
	}
	if (!world.map.tiles || !world.map.auxMap[0])
	{
		return; // no map (headless self-test) - nothing to apply
	}
	const int w = j.at("width").get<int>();
	const int h = j.at("height").get<int>();
	if (w != world.map.width || h != world.map.height)
	{
		throw StateError("dangerMaps dimensions mismatch");
	}
	// Number of per-player overlays stored.
	const int numOverlays = j.at("numPlayerOverlays").get<int>();
	if (numOverlays < 0 || numOverlays > MAX_PLAYERS)
	{
		throw StateError("dangerMaps player overlay count out of range");
	}
	const size_t n = static_cast<size_t>(w) * static_cast<size_t>(h);

	// Masked-merge each player's overlay into auxMap[p]: only the DANGER|THREAT|AATHREAT bits are ours.
	// The blocking bits (NONPASSABLE/OUR_BUILDING/BLOCKING) were deterministically rebuilt from the
	// restored structures and must be preserved.
	const nlohmann::ordered_json &players = j.at("players");
	if (!players.is_array() || static_cast<int>(players.size()) != numOverlays)
	{
		throw StateError("dangerMaps players array size mismatch");
	}
	for (int p = 0; p < numOverlays; ++p)
	{
		const std::vector<uint8_t> bytes = decodeBase64Field(players[p], n, "dangerMaps per-player overlay");
		uint8_t *aux = world.map.auxMap[p].get();
		for (size_t i = 0; i < n; ++i)
		{
			const uint8_t v = static_cast<uint8_t>(bytes[i] & DANGER_OVERLAY_BITS);
			aux[i] = static_cast<uint8_t>((aux[i] & ~DANGER_OVERLAY_BITS) | v);
		}
	}

	// In-flight working buffer (verbatim) + danger blocking snapshot. The danger thread is stopped during
	// reconstruct (mapStopDangerThreadForReconstruct), so these writes do not race it - mapInit restarts
	// the worker, which re-floods lastDangerPlayer from exactly these inputs.
	const std::vector<uint8_t> work = decodeBase64Field(j.at("work"), n, "dangerMaps work buffer");
	const std::vector<uint8_t> blockDanger = decodeBase64Field(j.at("blockDanger"), n, "dangerMaps blockDanger");
	uint8_t *wb = world.map.auxMap[MAX_PLAYERS + AUX_DANGERMAP].get();
	uint8_t *bd = world.map.blockMap[AUX_DANGERMAP].get();
	for (size_t i = 0; i < n; ++i)
	{
		wb[i] = work[i];
		bd[i] = blockDanger[i];
	}

	// Tell the next mapInit() to preserve this restored content (and the schedule) instead of recomputing.
	mapNoteDangerRestoredFromSnapshot();
}

static nlohmann::ordered_json writeWorldObjects(const GameWorld &world, bool onMission)
{
	nlohmann::ordered_json j = nlohmann::ordered_json::object();
	j["version"] = WORLD_SECTION_VERSION;
	j["mapDynamic"] = writeMapDynamic(world);

	// The corridor gate rebuilds its flow from synced droid state before anything reads it, with
	// one exception: which directions had flow at each corridor, which the following tick reads to
	// decide whether a junction carries both. Without it the first tick after a load may classify
	// droids at a junction differently, and the run may diverge from the one that was saved.
	// Recorded per world, so the off-world half of a campaign save carries its own flow too, and
	// per player, since each player's cohort measures its own flow. A player whose flow says
	// nothing is left out, restoring nothing leaves the same clean state behind.
	nlohmann::ordered_json jgateCarry = nlohmann::ordered_json::object();
	for (unsigned p = 0; p < MAX_PLAYERS; ++p)
	{
		const std::optional<CorridorGateCarry> gateCarry = corridorGateCarry(world, p);
		if (!gateCarry.has_value()
		    || std::all_of(gateCarry->flow.begin(), gateCarry->flow.end(), [](uint8_t f) { return f == 0; }))
		{
			continue;
		}
		jgateCarry[std::to_string(p)] = *gateCarry;
	}
	if (!jgateCarry.empty())
	{
		j["corridorFlow"] = std::move(jgateCarry);
	}
	// Whether the world's corridor map was already announced into the sync stream (corridorGateUpdate):
	// a restored world must not announce it again on its first update.
	j["corridorMapAnnounced"] = corridorGateMapAnnounced(world);

	nlohmann::ordered_json jfeatures = nlohmann::ordered_json::array();
	for (const FEATURE *psFeature : world.objects.features[0])
	{
		jfeatures.push_back(writeFeature(psFeature));
	}
	j["features"] = std::move(jfeatures);

	nlohmann::ordered_json jstructures = nlohmann::ordered_json::array();
	for (unsigned p = 0; p < MAX_PLAYERS; ++p)
	{
		for (const STRUCTURE *psStruct : world.objects.structures[p])
		{
			jstructures.push_back(writeStructure(psStruct, &world.map));
		}
	}
	j["structures"] = std::move(jstructures);

	j["droids"] = writeDroidList(world.objects.droids, onMission);

	// The sensor list mixes every player's sensor structures and sensor droids in the order they were added.
	// Reconstruction adds structures before droids, player by player, so it would not reproduce that order,
	// and target selection (aiSearchSensorTargets tie-breaks), counter-battery assignment and enumBlips walk it.
	nlohmann::ordered_json jsensors = nlohmann::ordered_json::array();
	for (const BASE_OBJECT *psSensor : world.objects.sensors[0])
	{
		jsensors.push_back(writeObjRef(psSensor));
	}
	j["sensors"] = std::move(jsensors);

	return j;
}

// Put the world's sensor list, rebuilt by the object construction, in the saved order.
// A saved list that does not hold exactly the reconstructed sensors (corrupt or hand-edited data) is ignored.
static void restoreSensorListOrder(GameWorld &world, const nlohmann::ordered_json &jsensors)
{
	SensorList &live = world.objects.sensors[0];
	if (!jsensors.is_array() || jsensors.size() != live.size())
	{
		debug(LOG_ERROR, "Saved sensor list does not match the restored sensors (%zu saved, %zu restored); keeping the rebuilt order",
		      jsensors.is_array() ? jsensors.size() : 0, live.size());
		return;
	}
	std::unordered_set<const BASE_OBJECT *> liveSet(live.begin(), live.end());
	SensorList ordered;
	for (const nlohmann::ordered_json &jref : jsensors)
	{
		BASE_OBJECT *psSensor = readObjRef(jref);
		if (psSensor == nullptr || liveSet.erase(psSensor) != 1)
		{
			debug(LOG_ERROR, "Saved sensor list does not match the restored sensors; keeping the rebuilt order");
			return;
		}
		ordered.push_back(psSensor);
	}
	live = std::move(ordered);
}

// Restoring a world takes three steps, so that every world (main, off-world, limbo) is constructed before any
// cross-reference is resolved: a reference can point into another world.
//   readWorldObjectsBegin: checks the version and puts back the corridor flow. The objects were already freed
//                          (clearWorldObjects, for every world at once).
//   readWorldObjectsPass1: constructs the objects.
//   readWorldObjectsPass2: resolves the references and applies the per-world post-passes.
static void readWorldObjectsBegin(GameWorld &world, const nlohmann::ordered_json &j, uint32_t version)
{
	if (version < WORLD_SECTION_VERSION_MIN || version > WORLD_SECTION_VERSION)
	{
		throw StateError("unsupported world section version");
	}

	// The flow state describes the world being replaced, so reset it with the objects, then put
	// back the saved carry. The world's corridors were already rebuilt from the restored terrain
	// (main world before any other section, off-world in readMissionHeader), so it applies directly,
	// checked against the checksum of the map that actually loaded.
	world.corridorFlow = CorridorFlowWorld();
	if (j.contains("corridorFlow"))
	{
		const nlohmann::ordered_json &jgateCarry = j.at("corridorFlow");
		if (!jgateCarry.is_object())
		{
			throw StateError("world.corridorFlow must be an object");
		}
		for (auto it = jgateCarry.begin(); it != jgateCarry.end(); ++it)
		{
			const std::string &key = it.key();
			const bool numeric = !key.empty()
			                     && std::all_of(key.begin(), key.end(), [](char ch) { return ch >= '0' && ch <= '9'; });
			const int p = numeric && key.size() <= 2 ? std::stoi(key) : -1;
			if (p < 0 || p >= MAX_PLAYERS)
			{
				throw StateError("world.corridorFlow player key out of range");
			}
			corridorGateRestoreCarry(world, static_cast<unsigned>(p), it.value().get<CorridorGateCarry>());
		}
	}
	if (j.value("corridorMapAnnounced", false))
	{
		corridorGateRestoreMapAnnounced(world);
	}

	if (!j.at("features").is_array() || !j.at("structures").is_array() || !j.at("droids").is_array())
	{
		throw StateError("world.features/structures/droids must be arrays");
	}
}

static void readWorldObjectsPass1(GameWorld &world, const nlohmann::ordered_json &j, DroidListRestore &droids)
{
	const nlohmann::ordered_json &jfeatures = j.at("features");
	const nlohmann::ordered_json &jstructures = j.at("structures");
	// Construct objects. Rebuild in reverse: addObjectToList prepends
	// (emplace_front), so reverse rebuild reproduces the original list order.
	std::unordered_set<uint32_t> seenIds;
	for (size_t i = jfeatures.size(); i-- > 0; )
	{
		readFeature(world, jfeatures[i], seenIds);
	}
	seenIds.clear();
	for (size_t i = jstructures.size(); i-- > 0; )
	{
		readStructurePass1(world, jstructures[i], seenIds);
	}
	resetFactoryNumFlag(world.objects);

	// Droids: construct in priority order, insert in host order.
	readDroidListPass1(world, world.objects.droids, j.at("droids"), droids);
}

static void readWorldObjectsPass2(GameWorld &world, const nlohmann::ordered_json &j, DroidListRestore &droids)
{
	const nlohmann::ordered_json &jstructures = j.at("structures");
	readDroidListPass2(j.at("droids"), droids);

	// Structure cross-references (targets/commander/repair-rearm) need all objects + lists.
	for (const nlohmann::ordered_json &js : jstructures)
	{
		const uint32_t id = js.at("id").get<uint32_t>();
		const unsigned player = js.at("player").get<unsigned>();
		STRUCTURE *psStruct = player < MAX_PLAYERS ? static_cast<STRUCTURE *>(getBaseObjFromId(world.objects.structures[player], id)) : nullptr;
		if (psStruct == nullptr)
		{
			throw StateError("structure pass 2: object not found, id " + std::to_string(id));
		}
		readStructurePass2(js, psStruct);
	}

	// Override the greedy derrick<->power-gen rebuild with the exact saved slotting (lockstep CRC).
	restorePowerLinkage(world, jstructures);

	if (j.contains("sensors"))
	{
		restoreSensorListOrder(world, j.at("sensors"));
	}

	// Apply authoritative per-tile dynamic state last (fog/fire), overriding what restored
	// objects re-revealed, so the explored set exactly matches the saved one.
	if (j.contains("mapDynamic"))
	{
		readMapDynamic(world, j.at("mapDynamic"));
	}
}

// MARK: - Section: dying objects
//
// The objects that died in the save tick (psDestroyedObj).
// The live game keeps them until the end of the next tick,
// and the objects that referenced them keep their pointers until their own updates notice the death,
// so the next tick still reads them (ex. rearm pads, repair facilities and projectiles reading a dead target).
// Restoring those references as null would change what that tick does.
//
// Each object is saved with the same writer as a live one, and restored as a "ghost":
// constructed with the live readers, then detached into the shape its death left
// (off every list, the map and the grid, no group, no structure count, no power request,
// no tile visibility unless its removal was still pending), and put back on psDestroyedObj in the saved order.
// The next tick's objmemUpdate frees it, as it would have the original.
// References to a ghost resolve through readObjRef's ghost table only.

constexpr uint32_t DYING_SECTION_VERSION = 1;

static bool isPendingVisRemoval(const GameWorld &world, const BASE_OBJECT *psObj)
{
	const auto &pending = world.objects.pendingVisRemoval;
	return std::find(pending.begin(), pending.end(), psObj) != pending.end();
}

static nlohmann::ordered_json writeDying()
{
	nlohmann::ordered_json j = nlohmann::ordered_json::object();
	j["version"] = DYING_SECTION_VERSION;
	nlohmann::ordered_json objects = nlohmann::ordered_json::array();
	for (const BASE_OBJECT *psObj : psDestroyedObj)
	{
		nlohmann::ordered_json jo;
		switch (psObj->type)
		{
		case OBJ_DROID:     jo = writeDroid(static_cast<const DROID *>(psObj), false); break;
		case OBJ_STRUCTURE: jo = writeStructure(static_cast<const STRUCTURE *>(psObj), nullptr); break;  // a dead pad blocks nothing
		case OBJ_FEATURE:   jo = writeFeature(static_cast<const FEATURE *>(psObj)); break;
		default:
			ASSERT(false, "Unexpected object type %d on the destroyed list", static_cast<int>(psObj->type));
			continue;
		}
		jo["type"] = static_cast<int>(psObj->type);
		// An object killed after this tick's flushPendingVisRemoval (ex. by an eventDestroyed handler)
		// still holds its tile visibility until the next tick's flush.
		if (isPendingVisRemoval(gameWorld, psObj))
		{
			jo["pendingVisRemoval"] = "main";
		}
		else if (isPendingVisRemoval(mission.gameWorld, psObj))
		{
			jo["pendingVisRemoval"] = "mission";
		}
		objects.push_back(std::move(jo));
	}
	j["objects"] = std::move(objects);
	return j;
}

struct DyingRestore
{
	std::vector<std::pair<const nlohmann::ordered_json *, BASE_OBJECT *>> ghosts;  ///< in document order
	std::unordered_map<uint32_t, DROID *> droidById;
};

static bool positionOnMap(const WorldMapState &map, const nlohmann::ordered_json &jo)
{
	const nlohmann::ordered_json &jpos = reqArray(jo.at("pos"), 2);
	return map.tiles != nullptr && worldOnMap(map, jpos[0].get<int32_t>(), jpos[1].get<int32_t>());
}

// Take a reconstructed feature back off its lists and the map, as removeFeature does.
static void detachGhostFeature(GameWorld &world, FEATURE *psFeature)
{
	removeFeatureFromList(psFeature, world.objects);
	const StructureBounds b = getStructureBounds(psFeature);
	for (int y = 0; y < b.size.y; ++y)
	{
		for (int x = 0; x < b.size.x; ++x)
		{
			if (tileOnMap(world.map, b.map.x + x, b.map.y + y))
			{
				MAPTILE *psTile = mapTile(world.map, b.map.x + x, b.map.y + y);
				if (psTile->psObject == psFeature)
				{
					psTile->psObject = nullptr;
					auxClearBlocking(world.map, b.map.x + x, b.map.y + y, FEATURE_BLOCKED | AIR_BLOCKED);
				}
			}
		}
	}
}

// Undo what reconstructing a structure did that its death had undone (removeStruct + killStruct).
static void detachGhostStructure(GameWorld &world, STRUCTURE *psStruct)
{
	removeStructureFromList(psStruct, world.objects);
	removeStructFromMap(psStruct, world.map);
	const size_t inc = static_cast<size_t>(psStruct->pStructureType - asStructureStats);
	if (inc < numStructureStats && asStructureStats[inc].curCount[psStruct->player] > 0)
	{
		asStructureStats[inc].curCount[psStruct->player]--;
	}
	if (psStruct->isFactory())
	{
		FACTORY *psFactory = &psStruct->pFunctionality->factory;
		if (psFactory->psAssemblyPoint != nullptr)
		{
			removeFlagPosition(psFactory->psAssemblyPoint);
			psFactory->psAssemblyPoint = nullptr;
		}
		psFactory->psCommander = nullptr;
	}
	else if (psStruct->pStructureType->type == REF_REPAIR_FACILITY)
	{
		REPAIR_FACILITY *psRepair = &psStruct->pFunctionality->repairFacility;
		if (psRepair->psDeliveryPoint != nullptr)
		{
			removeFlagPosition(psRepair->psDeliveryPoint);
			psRepair->psDeliveryPoint = nullptr;
		}
	}
	else if (psStruct->pStructureType->type == REF_POWER_GEN)
	{
		POWER_GEN *psPowerGen = &psStruct->pFunctionality->powerGenerator;
		for (int i = 0; i < NUM_POWER_MODULES; ++i)
		{
			if (psPowerGen->apResExtractors[i] != nullptr)
			{
				psPowerGen->apResExtractors[i]->pFunctionality->resourceExtractor.psPowerGen = nullptr;
				psPowerGen->apResExtractors[i] = nullptr;
			}
		}
	}
	else if (psStruct->pStructureType->type == REF_RESOURCE_EXTRACTOR)
	{
		STRUCTURE *psPowerGen = psStruct->pFunctionality->resourceExtractor.psPowerGen;
		if (psPowerGen != nullptr)
		{
			for (int i = 0; i < NUM_POWER_MODULES; ++i)
			{
				if (psPowerGen->pFunctionality->powerGenerator.apResExtractors[i] == psStruct)
				{
					psPowerGen->pFunctionality->powerGenerator.apResExtractors[i] = nullptr;
				}
			}
			psStruct->pFunctionality->resourceExtractor.psPowerGen = nullptr;
		}
	}
	delPowerRequest(psStruct);
}

// Pass 1: construct and detach every ghost. Runs before any live object is constructed, so a ghost is built on
// empty tiles (a dead structure's tiles may already hold a live one) and leaves nothing behind for them.
static void readDyingPass1(const nlohmann::ordered_json &j, uint32_t version, DyingRestore &restore)
{
	if (version != DYING_SECTION_VERSION)
	{
		throw StateError("unsupported dying section version");
	}
	const nlohmann::ordered_json &objects = j.at("objects");
	if (!objects.is_array())
	{
		throw StateError("dying.objects must be an array");
	}
	std::unordered_set<uint32_t> seenFeatures, seenStructures;
	std::unordered_map<int, DROID_GROUP *> noGroups;  // the dead have no group (removeDroidBase)
	for (const nlohmann::ordered_json &jo : objects)
	{
		const OBJECT_TYPE type = static_cast<OBJECT_TYPE>(jo.at("type").get<int>());
		const uint32_t id = jo.at("id").get<uint32_t>();
		const uint32_t died = jo.at("died").get<uint32_t>();
		if (died <= NOT_CURRENT_LIST || died > gameTime)
		{
			throw StateError("dying object " + std::to_string(id) + " has an invalid death time");
		}
		if (g_ghosts.count(ghostKey(type, id)) != 0)
		{
			throw StateError("duplicate dying object id " + std::to_string(id));
		}

		// The world whose pending tile-visibility removal holds the object, else the map it is on
		const std::string pendingVis = jo.value("pendingVisRemoval", std::string());
		if (!pendingVis.empty() && pendingVis != "main" && pendingVis != "mission")
		{
			throw StateError("dying object " + std::to_string(id) + ": unknown pendingVisRemoval world");
		}
		GameWorld *world = nullptr;
		if (pendingVis == "mission")
		{
			world = &mission.gameWorld;
		}
		else if (pendingVis == "main" || positionOnMap(gameWorld.map, jo))
		{
			world = &gameWorld;
		}
		else if (positionOnMap(mission.gameWorld.map, jo))
		{
			world = &mission.gameWorld;
		}

		BASE_OBJECT *psObj = nullptr;
		switch (type)
		{
		case OBJ_FEATURE:
		{
			if (world == nullptr)
			{
				throw StateError("dying feature " + std::to_string(id) + " is off every map");
			}
			FEATURE *psFeature = readFeature(*world, jo, seenFeatures);
			detachGhostFeature(*world, psFeature);
			psObj = psFeature;
			break;
		}
		case OBJ_STRUCTURE:
		{
			if (world == nullptr)
			{
				throw StateError("dying structure " + std::to_string(id) + " is off every map");
			}
			STRUCTURE *psStruct = readStructurePass1(*world, jo, seenStructures);
			detachGhostStructure(*world, psStruct);
			psObj = psStruct;
			break;
		}
		case OBJ_DROID:
		{
			// Constructed off the map (no tile visibility) unless its visibility removal was still pending
			nlohmann::ordered_json jd = jo;
			jd["onMission"] = pendingVis.empty();
			readDroidPass1(world != nullptr ? *world : gameWorld, jd, noGroups, restore.droidById);
			DROID *psDroid = restore.droidById.at(id);
			if (psDroid->psGroup != nullptr)
			{
				// The group a transporter or commander gets on construction
				psDroid->psGroup->remove(psDroid);
			}
			psObj = psDroid;
			break;
		}
		default:
			throw StateError("dying object " + std::to_string(id) + " has an unknown type");
		}

		if (!pendingVis.empty())
		{
			world->objects.pendingVisRemoval.push_back(psObj);
		}
		else if (world != nullptr)
		{
			visRemoveVisibility(psObj, world->map);
		}
		psDestroyedObj.push_back(psObj);
		g_ghosts[ghostKey(type, id)] = psObj;
		restore.ghosts.emplace_back(&jo, psObj);
	}
}

// Pass 2: resolve the ghosts' own references, once every live object and ghost exists.
static void readDyingPass2(DyingRestore &restore)
{
	for (const auto &ghost : restore.ghosts)
	{
		const nlohmann::ordered_json &jo = *ghost.first;
		BASE_OBJECT *psObj = ghost.second;
		if (getBaseObjFromData(psObj->id, psObj->player, psObj->type) != nullptr)
		{
			throw StateError("dying object " + std::to_string(psObj->id) + " has the id of a live object");
		}
		if (psObj->type == OBJ_DROID)
		{
			readDroidPass2(jo, restore.droidById);
		}
		else if (psObj->type == OBJ_STRUCTURE)
		{
			readStructurePass2(jo, static_cast<STRUCTURE *>(psObj));
		}
	}
}

// MARK: - Section: pendingRoutes (in-flight path results)
//
// A droid in MOVEWAITROUTE is waiting on an async fpath request whose result is engine-global and not
// part of the object graph. Re-deriving the route on restore isn't exact, so the result itself is saved,
// and the droid consumes it on its first resumed tick.
//
// fpathTakePendingResult force-completes the still-pending future (deterministic: the value is fixed by
// the frozen end-of-tick context) and re-populates it so a host that keeps simulating is unaffected.
// Version 2 added the request's queue time and whether a droid's own update made it. A version 1 section
// was written by a build that collected every result on the update that asked for it, so defaulting both
// fields reproduces what that build would have done.
constexpr uint32_t PENDING_ROUTES_VERSION = 2;
constexpr uint32_t PENDING_ROUTES_VERSION_MIN = 1;

static nlohmann::ordered_json writePendingRoutes()
{
	nlohmann::ordered_json j = nlohmann::ordered_json::object();
	j["version"] = PENDING_ROUTES_VERSION;
	nlohmann::ordered_json routes = nlohmann::ordered_json::array();
	for (unsigned p = 0; p < MAX_PLAYERS; ++p)
	{
		for (const DROID *d : gameWorld.objects.droids[p])
		{
			if (d->sMove.Status != MOVEWAITROUTE)
			{
				continue;
			}
			FPathPendingResult r;
			if (!fpathTakePendingResult(d->id, r))
			{
				// Invariant violation (MOVEWAITROUTE always has a pending request).
				// Skip - the restore-side fallback (resubmitUncoveredRoutes) will re-derive if no result is recorded for it.
				debug(LOG_WARNING, "MOVEWAITROUTE droid %u has no pending path result to serialize", d->id);
				continue;
			}
			nlohmann::ordered_json e = nlohmann::ordered_json::object();
			e["id"] = d->id;
			e["retval"] = static_cast<int>(r.retval);
			e["dest"] = writeVector2i(r.destination);
			e["origDest"] = writeVector2i(r.originalDest);
			nlohmann::ordered_json path = nlohmann::ordered_json::array();
			for (const Vector2i &pt : r.path)
			{
				path.push_back(writeVector2i(pt));
			}
			e["path"] = std::move(path);
			e["queuedTime"] = r.queuedTime;
			e["queuedInDroidUpdate"] = r.queuedInDroidUpdate;
			routes.push_back(std::move(e));
		}
	}
	j["routes"] = std::move(routes);
	return j;
}

// Restore the serialized in-flight path results into the fpath result table, and return the set of droid
// ids covered (so the caller can re-derive any MOVEWAITROUTE droid that was NOT covered - i.e. the
// invariant-violation skip above).
static std::unordered_set<uint32_t> readPendingRoutes(const nlohmann::ordered_json &j, uint32_t version)
{
	std::unordered_set<uint32_t> restored;
	if (version < PENDING_ROUTES_VERSION_MIN || version > PENDING_ROUTES_VERSION)
	{
		throw StateError("unsupported pendingRoutes section version");
	}
	const nlohmann::ordered_json &routes = j.at("routes");
	if (!routes.is_array())
	{
		throw StateError("pendingRoutes.routes must be an array");
	}
	for (const nlohmann::ordered_json &e : routes)
	{
		FPathPendingResult r;
		r.retval = static_cast<FPATH_RETVAL>(e.at("retval").get<int>());
		r.destination = readVector2i(e.at("dest"));
		r.originalDest = readVector2i(e.at("origDest"));
		const nlohmann::ordered_json &path = e.at("path");
		r.path.reserve(path.size());
		for (const nlohmann::ordered_json &pt : path)
		{
			r.path.push_back(readVector2i(pt));
		}
		if (version >= 2)
		{
			r.queuedTime = std::min(e.at("queuedTime").get<uint32_t>(), gameTime);
			r.queuedInDroidUpdate = e.at("queuedInDroidUpdate").get<bool>();
		}
		const uint32_t id = e.at("id").get<uint32_t>();
		fpathSetPendingResult(id, r);
		restored.insert(id);
	}
	return restored;
}

// Re-derive any active-world MOVEWAITROUTE droid not covered by a serialized result. Normally
// a no-op for a snapshot (every MOVEWAITROUTE droid should be in pendingRoutes) - used for the
// invariant-violation skip.
static void resubmitUncoveredRoutes(const std::unordered_set<uint32_t> &covered)
{
	for (unsigned p = 0; p < MAX_PLAYERS; ++p)
	{
		for (DROID *d : gameWorld.objects.droids[p])
		{
			if (d->sMove.Status == MOVEWAITROUTE && covered.find(d->id) == covered.end())
			{
				const Vector2i dest = d->sMove.destination;
				d->sMove.Status = MOVEINACTIVE;
				moveDroidTo(d, dest.x, dest.y);
			}
		}
	}
}

// MARK: - Section: Projectiles
//
// In-flight projectiles are global (one active world). They reference source/dest/damaged
// objects, so they are restored AFTER all world objects exist (resolved via getBaseObjFromData).
// proj_AddActiveProjectile appends, so saved order is reproduced by appending in order.

// Version 2: + idCounter. Version 1 is still read.
constexpr uint32_t PROJECTILES_SECTION_VERSION = 2;
constexpr uint32_t PROJECTILES_SECTION_VERSION_MIN = 1;

static nlohmann::ordered_json writeRotation(const Rotation &r)
{
	return nlohmann::ordered_json::array({ r.direction, r.pitch, r.roll });
}

static Rotation readRotation(const nlohmann::ordered_json &j)
{
	reqArray(j, 3);
	return Rotation(j[0].get<uint16_t>(), j[1].get<uint16_t>(), j[2].get<uint16_t>());
}

static nlohmann::ordered_json writeProjectile(const PROJECTILE *p)
{
	nlohmann::ordered_json j = nlohmann::ordered_json::object();
	j["id"] = p->id;
	j["player"] = p->player;
	j["pos"] = writeVector3i(p->pos);
	j["rot"] = writeRotation(p->rot);
	j["born"] = p->born;
	j["died"] = p->died;
	j["time"] = p->time;
	j["state"] = p->state;
	j["bVisible"] = p->bVisible;
	if (p->psWStats != nullptr)
	{
		j["weaponId"] = p->psWStats->id.toUtf8();
	}
	j["source"] = writeObjRef(p->psSource);
	j["dest"] = writeObjRef(p->psDest);
	nlohmann::ordered_json damaged = nlohmann::ordered_json::array();
	for (const BASE_OBJECT *o : p->psDamaged)
	{
		damaged.push_back(writeObjRef(o));
	}
	j["damaged"] = std::move(damaged);
	j["src"] = writeVector3i(p->src);
	j["dst"] = writeVector3i(p->dst);
	j["vXY"] = p->vXY;
	j["vZ"] = p->vZ;
	nlohmann::ordered_json pst = nlohmann::ordered_json::object();
	pst["time"] = p->prevSpacetime.time;
	pst["pos"] = writeVector3i(p->prevSpacetime.pos);
	pst["rot"] = writeRotation(p->prevSpacetime.rot);
	j["prevSpacetime"] = std::move(pst);
	j["expectedDamageCaused"] = p->expectedDamageCaused;
	j["partVisible"] = p->partVisible;
	// Selects the impact damage type (DAM_PENETRATE_IMPACT vs DAM_IMPACT), which drives attacker experience gain.
	// Set unconditionally on the live-fire path but skipped by proj_AllocForRestore.
	j["penetrating"] = p->penetratingProjectile;
	return j;
}

static void readProjectile(const nlohmann::ordered_json &j, bool addExpectedDamage)
{
	const int widx = j.contains("weaponId") ? getCompFromID(COMP_WEAPON, WzString::fromUtf8(j.at("weaponId").get<std::string>())) : -1;
	if (widx < 0)
	{
		debug(LOG_ERROR, "Skipping projectile %u with unknown weapon", j.at("id").get<uint32_t>());
		return;
	}
	PROJECTILE *p = proj_AllocForRestore(j.at("id").get<uint32_t>(), reqPlayer(j.at("player")));
	p->pos = readVector3i(j.at("pos"));
	p->rot = readRotation(j.at("rot"));
	p->born = j.at("born").get<uint32_t>();
	p->died = j.at("died").get<uint32_t>();
	p->time = j.at("time").get<uint32_t>();
	p->state = j.at("state").get<uint8_t>();
	p->bVisible = j.at("bVisible").get<uint8_t>();
	p->psWStats = &asWeaponStats[widx];
	p->psSource = readObjRef(j.at("source"));
	p->psDest = readObjRef(j.at("dest"));
	p->psDamaged.clear();
	for (const nlohmann::ordered_json &jd : j.at("damaged"))
	{
		BASE_OBJECT *o = readObjRef(jd);
		if (o != nullptr)
		{
			p->psDamaged.push_back(o);
		}
	}
	p->src = readVector3i(j.at("src"));
	p->dst = readVector3i(j.at("dst"));
	p->vXY = j.at("vXY").get<int32_t>();
	p->vZ = j.at("vZ").get<int32_t>();
	const nlohmann::ordered_json &pst = j.at("prevSpacetime");
	p->prevSpacetime.time = pst.at("time").get<uint32_t>();
	p->prevSpacetime.pos = readVector3i(pst.at("pos"));
	p->prevSpacetime.rot = readRotation(pst.at("rot"));
	p->expectedDamageCaused = j.at("expectedDamageCaused").get<uint32_t>();
	p->partVisible = j.at("partVisible").get<int>();
	p->penetratingProjectile = j.at("penetrating").get<bool>();
	// World section v1 documents: rebuild the target's incoming-damage accumulator
	// (DROID::expectedDamage{Direct,Indirect} / STRUCTURE::expectedDamage) from this projectile,
	// as freshly reconstructed targets start at 0.
	// An impacted projectile has expectedDamageCaused == 0 (zeroed on impact), so re-adding for every restored
	// projectile reproduces the live accumulator (unless the live value leaked).
	// Without this the restored in-flight projectiles later subtract on impact and drive the accumulator negative
	// (asserting in ai.cpp).
	// World section v2 restores the accumulators verbatim instead (they can hold amounts no projectile accounts
	// for any more).
	if (addExpectedDamage && p->expectedDamageCaused != 0)
	{
		aiObjectAddExpectedDamage(p->psDest, static_cast<SDWORD>(p->expectedDamageCaused), proj_Direct(p->psWStats));
	}
	proj_AddActiveProjectile(p);
}

static nlohmann::ordered_json writeProjectiles()
{
	nlohmann::ordered_json j = nlohmann::ordered_json::object();
	j["version"] = PROJECTILES_SECTION_VERSION;
	nlohmann::ordered_json list = nlohmann::ordered_json::array();
	for (PROJECTILE *p = proj_GetFirst(); p != nullptr; p = proj_GetNext())
	{
		list.push_back(writeProjectile(p));
	}
	j["list"] = std::move(list);
	// New projectile ids continue from this counter. Not part of the sync log, but without it a restored game
	// numbers its projectiles differently, and can reuse the id of a restored one.
	j["idCounter"] = proj_GetIdCounter();
	return j;
}

static void readProjectiles(const nlohmann::ordered_json &j, uint32_t version, bool addExpectedDamage)
{
	if (version < PROJECTILES_SECTION_VERSION_MIN || version > PROJECTILES_SECTION_VERSION)
	{
		throw StateError("unsupported projectiles section version");
	}
	proj_FreeAllProjectiles();
	const nlohmann::ordered_json &list = j.at("list");
	if (!list.is_array())
	{
		throw StateError("projectiles.list must be an array");
	}
	for (const nlohmann::ordered_json &jp : list)
	{
		readProjectile(jp, addExpectedDamage);
	}
	if (j.contains("idCounter"))
	{
		proj_SetIdCounter(j.at("idCounter").get<uint32_t>());
	}
}

// MARK: - Section: Spotters

constexpr uint32_t SPOTTERS_SECTION_VERSION = 1;

// Script-created timed spotters (addSpotter). They reveal objects around a point each visibility tick
// (setSeenBy -> visible[]), which gates deterministic target acquisition, so they are authoritative
// sim state. Watched against the active gameWorld map. Scope-independent (all players' spotters).
static nlohmann::ordered_json writeSpotters()
{
	nlohmann::ordered_json j = nlohmann::ordered_json::object();
	j["version"] = SPOTTERS_SECTION_VERSION;
	nlohmann::ordered_json list = nlohmann::ordered_json::array();
	for (const SpotterSaveData &s : spotterEnumerateForSave())
	{
		nlohmann::ordered_json js = nlohmann::ordered_json::object();
		js["id"] = s.id;
		js["x"] = s.x;
		js["y"] = s.y;
		js["player"] = s.player;
		js["radius"] = s.sensorRadius;
		js["type"] = s.sensorType;
		js["expiry"] = s.expiryTime;
		list.push_back(std::move(js));
	}
	j["list"] = std::move(list);
	return j;
}

static void readSpotters(const nlohmann::ordered_json &j, uint32_t version)
{
	if (version != SPOTTERS_SECTION_VERSION)
	{
		throw StateError("unsupported spotters section version");
	}
	// The pre-restore spotters were already torn down at the top of gameStateFromJson (removeSpotters).
	const nlohmann::ordered_json &list = j.at("list");
	if (!list.is_array())
	{
		throw StateError("spotters.list must be an array");
	}
	for (const nlohmann::ordered_json &js : list)
	{
		SpotterSaveData d;
		d.id = js.at("id").get<uint32_t>();
		d.x = js.at("x").get<int>();
		d.y = js.at("y").get<int>();
		d.player = reqPlayer(js.at("player"));
		d.sensorRadius = js.at("radius").get<int>();
		d.sensorType = js.at("type").get<int>();
		d.expiryTime = js.at("expiry").get<uint32_t>();
		spotterRestore(gameWorld.map, d);
	}
}

// MARK: - Section: mission (off-world / campaign)
//
// The MISSION bookkeeping struct + statics, plus the off-world world's objects (mission.gameWorld).
// In skirmish mission.gameWorld is empty, so this is a no-op there.

constexpr uint32_t MISSION_SECTION_VERSION = 1;

// Static terrain for a world (used for both the main gameWorld and mission.gameWorld). Captures the
// game-authoritative terrain (geometry, per-tile texture/height/water, scroll limits, gateways) so a
// receiver without that map loaded can reconstruct it (derived state is rebuilt, not stored). If the
// world has no map loaded (i.e. mission.gameWorld in skirmish/MP, or the headless self-test) the block
// is empty and restore is a no-op. Display-only state (ground/tileset/lightmap) is regenerated by the
// normal map-load path when the world is actually entered & rendered.
// primaryMap: the active gameWorld map, whose tileset + terrain-type table (engine globals, not
// per-tile) are stored so the terrain is self-describing. The off-world mission map passes false - there
// is only one currentMapTileset / terrainTypes global, owned by the active map.
static nlohmann::ordered_json writeMapTerrain(const WorldMapState &map, bool primaryMap)
{
	nlohmann::ordered_json j = nlohmann::ordered_json::object();
	if (!map.tiles)
	{
		return j; // no off-world map loaded (the common MP/skirmish case)
	}
	const size_t n = static_cast<size_t>(map.width) * static_cast<size_t>(map.height);
	j["width"] = map.width;
	j["height"] = map.height;
	j["scroll"] = nlohmann::ordered_json::array({ map.scroll.minX, map.scroll.minY, map.scroll.maxX, map.scroll.maxY });

	// Per-tile static terrain as base64 LE blobs (texture u16, height i32, waterLevel i32).
	std::vector<uint8_t> tex; tex.reserve(n * 2);
	std::vector<uint8_t> hgt; hgt.reserve(n * 4);
	std::vector<uint8_t> water; water.reserve(n * 4);
	for (size_t i = 0; i < n; ++i)
	{
		appendU16le(tex, map.tiles[i].texture);
		appendU32le(hgt, static_cast<uint32_t>(map.tiles[i].height));
		appendU32le(water, static_cast<uint32_t>(map.tiles[i].waterLevel));
	}
	j["texture"] = base64Encode(tex);
	j["tileHeight"] = base64Encode(hgt); // distinct from the scalar geometry "height" above
	j["water"] = base64Encode(water);

	nlohmann::ordered_json gws = nlohmann::ordered_json::array();
	for (const GATEWAY *gw : map.gateways)
	{
		gws.push_back(nlohmann::ordered_json::array({ gw->x1, gw->y1, gw->x2, gw->y2 }));
	}
	j["gateways"] = std::move(gws);

	if (primaryMap)
	{
		// Tileset id + the terrain-type table (tile texture -> movement TER_ type). terrainTypes drives
		// pathfinding, so it is sim-authoritative. Storing both lets a restore reproduce the map's terrain
		// data without re-deriving it from the installed map file.
		j["tileset"] = static_cast<int>(currentMapTileset);
		std::vector<uint8_t> tt(terrainTypes, terrainTypes + MAX_TILE_TEXTURES);
		j["terrainTypes"] = base64Encode(tt);
	}
	return j;
}

static void readMapTerrain(WorldMapState &map, const nlohmann::ordered_json &j, bool primaryMap)
{
	if (!j.contains("width"))
	{
		return; // no terrain serialized for this world (i.e. off-world in skirmish/MP, or no map loaded)
	}
	const int w = j.at("width").get<int>();
	const int h = j.at("height").get<int>();
	if (w <= 0 || h <= 0 || w > MAP_MAXWIDTH || h > MAP_MAXHEIGHT)
	{
		throw StateError("map terrain dimensions out of range");
	}
	const size_t n = static_cast<size_t>(w) * static_cast<size_t>(h);
	const std::vector<uint8_t> tex = decodeBase64Field(j.at("texture"), n * 2, "map terrain texture");
	const std::vector<uint8_t> hgt = decodeBase64Field(j.at("tileHeight"), n * 4, "map terrain tileHeight");
	const std::vector<uint8_t> water = decodeBase64Field(j.at("water"), n * 4, "map terrain water");

	// The serialized terrain is AUTHORITATIVE - always overwrite. A receiver that already has a map
	// loaded (a cold-load that just loaded the level's base map, or the in-process round-trip) might
	// hold a different terrain (random/edited map), so we never trust the loaded tiles. When the
	// dimensions already match we overwrite the static tile fields in place (preserving the tile
	// array, since objects + the dynamic fog/fire overlay are restored onto it afterwards) - otherwise
	// we (re)allocate. Either way, the aux/blocking maps + continents are rebuilt below from the
	// overwritten terrain. Dynamic per-tile state (fog/fire/explored/sensors) is applied later by
	// readMapDynamic and is untouched here.
	if (!map.tiles || map.width != w || map.height != h)
	{
		map.tiles = std::make_unique<MAPTILE[]>(n);
		map.width = w;
		map.height = h;
	}
	map.burningTiles.clear();
	map.burningTilesValid = false;  // mapUpdate() rebuilds the list
	for (size_t i = 0; i < n; ++i)
	{
		const uint16_t texture = readU16le(&tex[i * 2]);
		// terrainType() reads terrainTypes[TileNumber_tile(texture)], and that table has MAX_TILE_TEXTURES
		// entries, so reject a tile whose texture number would index past it (TILE_NUMMASK allows a larger
		// range than the table).
		if (TileNumber_tile(texture) >= MAX_TILE_TEXTURES)
		{
			throw StateError("map terrain tile texture number out of range");
		}
		map.tiles[i].texture = texture;
		map.tiles[i].height = static_cast<int32_t>(readU32le(&hgt[i * 4]));
		map.tiles[i].waterLevel = static_cast<int32_t>(readU32le(&water[i * 4]));
	}

	if (primaryMap)
	{
		// Restore the sim-authoritative terrain-type table (overrides whatever the installed map load set,
		// which matters if that map was updated or regenerated differently) and record the tileset id.
		currentMapTileset = static_cast<MAP_TILESET>(reqRange(j.at("tileset").get<int>(), 0, 2));
		const std::vector<uint8_t> tt = decodeBase64Field(j.at("terrainTypes"), MAX_TILE_TEXTURES, "map terrain terrainTypes");
		for (uint8_t t : tt)
		{
			if (t >= TER_MAX)
			{
				throw StateError("map terrain terrainTypes value out of range");
			}
		}
		std::copy(tt.begin(), tt.end(), terrainTypes);
	}

	// Gateways must be added before the aux/blocking setup (matches the map-load order).
	if (!map.gateways.empty())
	{
		gwShutDown(map);
	}
	for (const nlohmann::ordered_json &g : j.at("gateways"))
	{
		// Restore verbatim, not via gwNewGateway: its smallest-first reorder + edge clamp are not
		// idempotent on already-stored gateways (a 1-tile edge gateway is stored inverted), so re-adding
		// would shift a coordinate and break the round-trip.
		reqArray(g, 4);
		gwRestoreGateway(map, g[0].get<int>(), g[1].get<int>(), g[2].get<int>(), g[3].get<int>());
	}

	if (!mapReinitGameStateAfterTerrainRestore(map))
	{
		throw StateError("map terrain restore failed (invalid dimensions)");
	}

	// Scroll limits last, after the rebuild (matches the map-load order, which applies them only
	// once the per-map state is built).
	const nlohmann::ordered_json &sc = reqArray(j.at("scroll"), 4);
	map.scroll.minX = sc[0].get<int32_t>();
	map.scroll.minY = sc[1].get<int32_t>();
	map.scroll.maxX = sc[2].get<int32_t>();
	map.scroll.maxY = sc[3].get<int32_t>();
	mapClampScrollLimits(map);
}

// Re-stamp the authoritative saved tile heights over the map. Object reconstruction perturbs the
// terrain: a structure's build path runs alignStructure() -> buildFlatten(), which re-flattens the
// foundation tiles to foundationHeight()'s (min+max)/2 average. That average is integer-truncating
// and so *not* idempotent against already-flattened terrain (the saved terrain is already flattened),
// drifting foundation tiles by +-1. The serialized terrain is authoritative and each object restores
// its own pos.z explicitly, so the build path's re-flatten is pure noise, thus: undo it by re-applying
// saved heights once all objects are placed. Heights only - texture/water are untouched by building,
// and the aux/blocking maps + continents were already computed (in readMapTerrain) from these exact
// heights, so no reinit is needed.
static void restampTerrainHeights(WorldMapState &map, const nlohmann::ordered_json &j)
{
	if (!map.tiles || !j.contains("tileHeight"))
	{
		return;
	}
	// Same encoding as readMapTerrain (base64, little-endian int32 per tile). readMapTerrain has already
	// validated this field against the same dimensions, so a mismatch here is a programming error.
	const size_t n = static_cast<size_t>(map.width) * static_cast<size_t>(map.height);
	const std::vector<uint8_t> hgt = decodeBase64Field(j.at("tileHeight"), n * 4, "map terrain tileHeight");
	for (size_t i = 0; i < n; ++i)
	{
		map.tiles[i].height = static_cast<int32_t>(readU32le(&hgt[i * 4]));
	}
}

// Re-stamp the saved feature positions after restampTerrainHeights. Features are rebuilt before the
// structures, and a structure's build path (buildFlatten) lifts any feature on its re-flattened foundation
// tiles to the new foundation height, clobbering the feature's restored pos.z. (Structures re-stamp their
// own pos in pass 2.)
static void restampFeaturePositions(GameWorld &world, const nlohmann::ordered_json &jworld)
{
	if (!jworld.contains("features") || !jworld.at("features").is_array())
	{
		return;
	}
	for (const nlohmann::ordered_json &jf : jworld.at("features"))
	{
		BASE_OBJECT *psFeature = getBaseObjFromId(world.objects.features[0], jf.at("id").get<uint32_t>());
		if (psFeature != nullptr)
		{
			psFeature->pos = readVector3i(jf.at("pos"));
		}
	}
}

static nlohmann::ordered_json writeMission()
{
	nlohmann::ordered_json j = nlohmann::ordered_json::object();
	j["version"] = MISSION_SECTION_VERSION;
	j["type"] = static_cast<int>(mission.type);
	j["startTime"] = mission.startTime;
	j["time"] = mission.time;
	j["timerMode"] = static_cast<int>(mission.timerMode);
	j["ETA"] = mission.ETA;
	j["homeLZ_X"] = mission.homeLZ_X;
	j["homeLZ_Y"] = mission.homeLZ_Y;
	j["playerX"] = mission.playerX;
	j["playerY"] = mission.playerY;

	nlohmann::ordered_json power = nlohmann::ordered_json::array();
	nlohmann::ordered_json transp = nlohmann::ordered_json::array();
	for (unsigned p = 0; p < MAX_PLAYERS; ++p)
	{
		power.push_back(mission.asCurrentPower[p]);
		nlohmann::ordered_json t = nlohmann::ordered_json::object();
		t["entryX"] = mission.iTranspEntryTileX[p];
		t["entryY"] = mission.iTranspEntryTileY[p];
		t["exitX"] = mission.iTranspExitTileX[p];
		t["exitY"] = mission.iTranspExitTileY[p];
		transp.push_back(std::move(t));
	}
	j["asCurrentPower"] = std::move(power);
	j["transporter"] = std::move(transp);

	// Statics (via accessors where the storage is file-local)
	j["offWorldKeepLists"] = offWorldKeepLists;
	j["missionResUp"] = MissionResUp;
	j["droidsToSafety"] = getDroidsToSafetyFlag();
	j["reinforcementTime"] = missionGetReinforcementTime();
	j["playCountDown"] = getPlayCountDown();
	// Mission-countdown bitfield: which timer-warning audio cues have played + the ACTIVATED bit.
	// setMissionCountDown() can only recompute the time-derived bits, so round-trip the raw value.
	j["missionCountDown"] = getMissionCountDown();

	nlohmann::ordered_json zones = nlohmann::ordered_json::array();
	for (int i = 0; i < MAX_NOGO_AREAS; ++i)
	{
		const LANDING_ZONE *z = getLandingZone(i);
		zones.push_back(nlohmann::ordered_json::array({ z->x1, z->y1, z->x2, z->y2 }));
	}
	j["landingZones"] = std::move(zones);

	j["mapTerrain"] = writeMapTerrain(mission.gameWorld.map, false);
	j["world"] = writeWorldObjects(mission.gameWorld, true);
	// Limbo droids: held between campaign limbo-expand missions (off the active map).
	j["limboDroids"] = writeDroidList(apsLimboDroids, true);
	return j;
}

// The mission section's own state and the off-world terrain. Its objects (off-world world and limbo) are
// restored by gameStateFromJson together with the main world's.
static void readMissionHeader(const nlohmann::ordered_json &j, uint32_t version)
{
	if (version != MISSION_SECTION_VERSION)
	{
		throw StateError("unsupported mission section version");
	}
	mission.type = static_cast<LEVEL_TYPE>(reqRange(j.at("type").get<int>(),
		static_cast<int>(LEVEL_TYPE::LDS_COMPLETE), static_cast<int>(LEVEL_TYPE_MAX)));
	mission.startTime = j.at("startTime").get<uint32_t>();
	mission.time = j.at("time").get<int32_t>();
	mission.ETA = j.at("ETA").get<int32_t>();
	mission.timerMode = static_cast<MISSION_TIMER_MODE>(reqRange(j.at("timerMode").get<int>(), static_cast<int>(TIMER_NONE), static_cast<int>(TIMER_PAUSE)));
	mission.homeLZ_X = j.at("homeLZ_X").get<uint16_t>();
	mission.homeLZ_Y = j.at("homeLZ_Y").get<uint16_t>();
	mission.playerX = j.at("playerX").get<int32_t>();
	mission.playerY = j.at("playerY").get<int32_t>();

	const nlohmann::ordered_json &power = reqArray(j.at("asCurrentPower"), MAX_PLAYERS);
	const nlohmann::ordered_json &transp = reqArray(j.at("transporter"), MAX_PLAYERS);
	for (unsigned p = 0; p < MAX_PLAYERS; ++p)
	{
		mission.asCurrentPower[p] = power[p].get<int32_t>();
		mission.iTranspEntryTileX[p] = transp[p].at("entryX").get<uint16_t>();
		mission.iTranspEntryTileY[p] = transp[p].at("entryY").get<uint16_t>();
		mission.iTranspExitTileX[p] = transp[p].at("exitX").get<uint16_t>();
		mission.iTranspExitTileY[p] = transp[p].at("exitY").get<uint16_t>();
	}

	offWorldKeepLists = j.at("offWorldKeepLists").get<bool>();
	MissionResUp = j.at("missionResUp").get<bool>();
	setDroidsToSafetyFlag(j.at("droidsToSafety").get<bool>());
	missionSetReinforcementTime(j.at("reinforcementTime").get<uint32_t>());
	setPlayCountDown(static_cast<UBYTE>(j.at("playCountDown").get<bool>() ? 1 : 0));
	setMissionCountDownValue(j.value("missionCountDown", static_cast<UBYTE>(0)));

	const nlohmann::ordered_json &zones = j.at("landingZones");
	for (int i = 0; i < MAX_NOGO_AREAS && static_cast<size_t>(i) < zones.size(); ++i)
	{
		const nlohmann::ordered_json &z = reqArray(zones[i], 4);
		setNoGoArea(z[0].get<uint8_t>(), z[1].get<uint8_t>(),
		            z[2].get<uint8_t>(), z[3].get<uint8_t>(), static_cast<UBYTE>(i));
	}

	// Restore off-world terrain (if any) before the objects, so the map exists for object placement
	// and the dynamic fog/fire overlay (applied by readWorldObjectsPass2).
	if (j.contains("mapTerrain") && j.at("mapTerrain").contains("width"))
	{
		readMapTerrain(mission.gameWorld.map, j.at("mapTerrain"), false);
	}
	else if (mission.gameWorld.map.tiles)
	{
		// The snapshot has no off-world map, but the live game has one
		// (an in-process restore to a moment before an off-world mission was set up).
		// Drop it, as the end of the mission does. Its objects are already freed.
		gwShutDown(mission.gameWorld.map);
		mission.gameWorld.map = {};
	}
	const nlohmann::ordered_json &jworld = j.at("world");
	readWorldObjectsBegin(mission.gameWorld, jworld, jworld.value("version", 0u));
}

// MARK: - Section: scripting (core/rules script state)
//
// In MP only the host runs AI bots - this captures the script-engine state (globals, groups,
// timers) of whatever scripts are loaded plus the tutorial flag. Restored after objects exist
// (groups/timers reference object ids). The research event queue is intentionally omitted:
// it is only populated before scripts are ready (savegame-load replay) and is empty mid-game.

constexpr uint32_t SCRIPTING_SECTION_VERSION = 1;

static nlohmann::ordered_json writeScripting(ScriptScope scriptScope)
{
	nlohmann::ordered_json j = nlohmann::ordered_json::object();
	j["version"] = SCRIPTING_SECTION_VERSION;
	j["inTutorial"] = bInTutorial;
	if (scriptsAreReady())
	{
		nlohmann::ordered_json states;
		// AllInstances (disk savegame / round-trip): serialize every script - the rules/global script
		// AND every AI bot - so a machine that runs all AI locally can reproduce each instance's VM state.
		// LocalPlayerOnly (snapshot to another client, which lacks the host's AI instances):
		// serialize just the host's local rules/global script (selectedPlayer).
		const int onlyPlayer = (scriptScope == ScriptScope::LocalPlayerOnly) ? static_cast<int>(selectedPlayer) : -1;
		saveScriptStates(states, onlyPlayer);
		j["states"] = std::move(states);
	}
	return j;
}

// requireScriptsReady gates the state restore on scriptsAreReady(). The general restore (gameStateFromJson)
// keeps it true: during a disk cold load it runs mid-way through the world reconstruct, before the scripts
// are instantiated, so scripting must be skipped there and replayed later. The explicit deferred replay
// (applyGameStateScripting) passes false: its caller guarantees the script instances exist (all level data
// is loaded) even though scriptsReady is not set yet, mirroring the legacy loadScriptState timing.
static void readScripting(const nlohmann::ordered_json &j, uint32_t version, ScriptScope scriptScope, bool requireScriptsReady = true, bool strict = false)
{
	if (version != SCRIPTING_SECTION_VERSION)
	{
		throw StateError("unsupported scripting section version");
	}
	bInTutorial = j.value("inTutorial", false);
	if (j.contains("states") && (!requireScriptsReady || scriptsAreReady()))
	{
		// AllInstances: restore every script verbatim per saved player (targetPlayer = -1) - rules + every AI bot.
		// LocalPlayerOnly: rebind the single saved rules/global script onto this selectedPlayer.
		// Either way, loadScriptStates clears each restored instance's existing timers/groups first,
		// so saved state replaces rather than duplicates them.
		const int targetPlayer = (scriptScope == ScriptScope::LocalPlayerOnly) ? static_cast<int>(selectedPlayer) : -1;
		// A false return means the restore completed but skipped one or more malformed entries: the state is
		// self-consistent, just not byte-faithful to the document. The disk savegame / in-process round-trip
		// (AllInstances) accept the repaired result and proceed. LocalPlayerOnly instead rejects it -
		// throwing here aborts the whole snapshot apply.
		if (!loadScriptStates(j.at("states"), targetPlayer))
		{
			debug(LOG_ERROR, "Script state restore skipped malformed entries (targetPlayer %d)", targetPlayer);
			if (scriptScope == ScriptScope::LocalPlayerOnly || strict)
			{
				throw StateError("script state restore skipped malformed entries - rejecting snapshot");
			}
		}
		if (strict && scriptStatesLastUnmatchedInstances() != 0)
		{
			throw StateError(std::to_string(scriptStatesLastUnmatchedInstances()) + " saved script instance(s) have no running instance");
		}
	}
}

void applyGameStateScripting(const nlohmann::ordered_json &gameStateDoc, ScriptScope scriptScope)
{
	if (!gameStateDoc.is_object() || !gameStateDoc.contains("scripting"))
	{
		return;
	}
	const nlohmann::ordered_json &sec = gameStateDoc.at("scripting");
	readScripting(sec, sec.value("version", 0u), scriptScope, /*requireScriptsReady=*/false);
}

// MARK: - Section: win/lose flags, mission stats, score stats
//
// End-screen / scoreboard bookkeeping that the simulation does not read back, so its absence would not
// cause a desync - this is a savegame-completeness section, not a determinism one. (The sim-critical
// recycled-experience queue lives in its own "recycledExperience" section below.)

constexpr uint32_t SCORES_SECTION_VERSION = 1;

static nlohmann::ordered_json writeScores()
{
	nlohmann::ordered_json j = nlohmann::ordered_json::object();
	j["version"] = SCORES_SECTION_VERSION;
	j["playerHasWon"] = testPlayerHasWon();
	j["playerHasLost"] = testPlayerHasLost();

	// Global campaign mission tally.
	nlohmann::ordered_json md = nlohmann::ordered_json::object();
	md["unitsBuilt"] = missionData.unitsBuilt;
	md["unitsKilled"] = missionData.unitsKilled;
	md["unitsLost"] = missionData.unitsLost;
	md["strBuilt"] = missionData.strBuilt;
	md["strKilled"] = missionData.strKilled;
	md["strLost"] = missionData.strLost;
	md["artefactsFound"] = missionData.artefactsFound;
	md["missionStarted"] = missionData.missionStarted;
	md["missionEnded"] = missionData.missionEnded;
	md["shotsOnTarget"] = missionData.shotsOnTarget;
	md["shotsOffTarget"] = missionData.shotsOffTarget;
	md["babasMowedDown"] = missionData.babasMowedDown;
	j["missionData"] = std::move(md);

	// Per-player in-match ("recent*") score stats only. Career totals (played/wins/losses/total*) and
	// the identity key are profile data and are left untouched on restore.
	nlohmann::ordered_json stats = nlohmann::ordered_json::array();
	for (unsigned p = 0; p < MAX_PLAYERS; ++p)
	{
		const PLAYERSTATS &s = getMultiStats(p);
		nlohmann::ordered_json o = nlohmann::ordered_json::object();
		o["recentKills"] = s.recentKills;
		o["recentDroidsKilled"] = s.recentDroidsKilled;
		o["recentDroidsLost"] = s.recentDroidsLost;
		o["recentDroidsBuilt"] = s.recentDroidsBuilt;
		o["recentStructuresKilled"] = s.recentStructuresKilled;
		o["recentStructuresLost"] = s.recentStructuresLost;
		o["recentStructuresBuilt"] = s.recentStructuresBuilt;
		o["recentScore"] = s.recentScore;
		o["recentResearchComplete"] = s.recentResearchComplete;
		o["recentPowerLost"] = s.recentPowerLost;
		o["recentDroidPowerLost"] = s.recentDroidPowerLost;
		o["recentStructurePowerLost"] = s.recentStructurePowerLost;
		o["recentPowerWon"] = s.recentPowerWon;
		o["recentResearchPotential"] = s.recentResearchPotential;
		o["recentResearchPerformance"] = s.recentResearchPerformance;
		stats.push_back(std::move(o));
	}
	j["playerStats"] = std::move(stats);
	return j;
}

static void readScores(const nlohmann::ordered_json &j, uint32_t version, ScriptScope scriptScope)
{
	if (version != SCORES_SECTION_VERSION)
	{
		throw StateError("unsupported scores section version");
	}

	// Win/lose are selectedPlayer-local flow flags. Apply them for a full restore (disk savegame /
	// round-trip). For a host snapshot onto a joining client (LocalPlayerOnly) the host's flags are
	// not the joiner's, so leave the joiner's own.
	if (scriptScope == ScriptScope::AllInstances)
	{
		setPlayerHasWon(j.value("playerHasWon", false));
		setPlayerHasLost(j.value("playerHasLost", false));
	}

	if (j.contains("missionData"))
	{
		const nlohmann::ordered_json &md = j.at("missionData");
		missionData.unitsBuilt = md.value("unitsBuilt", 0u);
		missionData.unitsKilled = md.value("unitsKilled", 0u);
		missionData.unitsLost = md.value("unitsLost", 0u);
		missionData.strBuilt = md.value("strBuilt", 0u);
		missionData.strKilled = md.value("strKilled", 0u);
		missionData.strLost = md.value("strLost", 0u);
		missionData.artefactsFound = md.value("artefactsFound", 0u);
		missionData.missionStarted = md.value("missionStarted", 0u);
		missionData.missionEnded = md.value("missionEnded", 0u);
		missionData.shotsOnTarget = md.value("shotsOnTarget", 0u);
		missionData.shotsOffTarget = md.value("shotsOffTarget", 0u);
		missionData.babasMowedDown = md.value("babasMowedDown", 0u);
	}

	if (j.contains("playerStats"))
	{
		const nlohmann::ordered_json &stats = j.at("playerStats");
		for (unsigned p = 0; p < MAX_PLAYERS && p < stats.size(); ++p)
		{
			const nlohmann::ordered_json &o = stats[p];
			PLAYERSTATS s = getMultiStats(p); // copy: preserves identity + career totals
			s.recentKills = o.value("recentKills", 0u);
			s.recentDroidsKilled = o.value("recentDroidsKilled", 0u);
			s.recentDroidsLost = o.value("recentDroidsLost", 0u);
			s.recentDroidsBuilt = o.value("recentDroidsBuilt", 0u);
			s.recentStructuresKilled = o.value("recentStructuresKilled", 0u);
			s.recentStructuresLost = o.value("recentStructuresLost", 0u);
			s.recentStructuresBuilt = o.value("recentStructuresBuilt", 0u);
			s.recentScore = o.value("recentScore", 0u);
			s.recentResearchComplete = o.value("recentResearchComplete", 0u);
			s.recentPowerLost = o.value("recentPowerLost", static_cast<uint64_t>(0));
			s.recentDroidPowerLost = o.value("recentDroidPowerLost", static_cast<uint64_t>(0));
			s.recentStructurePowerLost = o.value("recentStructurePowerLost", static_cast<uint64_t>(0));
			s.recentPowerWon = o.value("recentPowerWon", static_cast<uint64_t>(0));
			s.recentResearchPotential = o.value("recentResearchPotential", static_cast<uint64_t>(0));
			s.recentResearchPerformance = o.value("recentResearchPerformance", static_cast<uint64_t>(0));
			setMultiStats(p, std::move(s));
		}
	}
}

// MARK: - Section: recycled-droid experience (deterministic)
//
// recycled_experience[] banks the experience of recycled units. reallyBuildDroid hands the top value to
// each newly built droid, and experience feeds combat - so unlike the scores section this IS part of the
// deterministic sim and must round-trip exactly.
//
// Restore ordering is critical: the queues are CLEARED (clearAllRecycledExperience) BEFORE any
// world/mission object is restored, and POPULATED only AFTER all object restoration. reallyBuildDroid
// pops a banked value for each non-construct/non-transporter unit it builds unless gameTimeIsStopped(),
// and the GameState reconstruction does NOT stop the clock - so a populated queue would be consumed by
// the very droids being restored (each such droid's experience is then overwritten from the snapshot,
// but the queue would be left wrongly depleted). Clearing first guarantees restored units take nothing,
// and populating last reproduces the snapshot's queues exactly.

constexpr uint32_t RECYCLED_XP_SECTION_VERSION = 1;

static nlohmann::ordered_json writeRecycledExperience()
{
	nlohmann::ordered_json j = nlohmann::ordered_json::object();
	j["version"] = RECYCLED_XP_SECTION_VERSION;
	// Drain a copy of each per-player max-heap - pop order is descending and deterministic, so the
	// round-trip is byte-stable (restore re-heapifies on push).
	nlohmann::ordered_json arr = nlohmann::ordered_json::array();
	for (unsigned p = 0; p < MAX_PLAYERS; ++p)
	{
		nlohmann::ordered_json q = nlohmann::ordered_json::array();
		std::priority_queue<int> copy = copy_experience_queue(static_cast<int>(p));
		while (!copy.empty())
		{
			q.push_back(copy.top());
			copy.pop();
		}
		arr.push_back(std::move(q));
	}
	j["queues"] = std::move(arr);
	return j;
}

static void clearAllRecycledExperience()
{
	for (unsigned p = 0; p < MAX_PLAYERS; ++p)
	{
		clear_experience_queue(static_cast<int>(p));
	}
}

static void readRecycledExperience(const nlohmann::ordered_json &j, uint32_t version)
{
	if (version != RECYCLED_XP_SECTION_VERSION)
	{
		throw StateError("unsupported recycledExperience section version");
	}
	if (!j.contains("queues"))
	{
		return;
	}
	const nlohmann::ordered_json &arr = j.at("queues");
	for (unsigned p = 0; p < MAX_PLAYERS && p < arr.size(); ++p)
	{
		clear_experience_queue(static_cast<int>(p)); // already cleared pre-world; kept idempotent
		for (const auto &v : arr[p])
		{
			add_to_experience_queue(static_cast<int>(p), v.get<int>());
		}
	}
}

// MARK: - Section: command-group fire-support designators
//
// apsCmdDesignator[player] is the commander droid currently designated for fire support. It steers AI
// target selection (ai.cpp), projectile homing (projectile.cpp) and command-droid orders (order.cpp),
// so it is deterministic sim state. Per-player commander droid id (0 = none). Restored after the world so
// the droid id resolves.

constexpr uint32_t DESIGNATORS_SECTION_VERSION = 1;

static nlohmann::ordered_json writeCommandDesignators()
{
	nlohmann::ordered_json j = nlohmann::ordered_json::object();
	j["version"] = DESIGNATORS_SECTION_VERSION;
	nlohmann::ordered_json arr = nlohmann::ordered_json::array();
	for (unsigned p = 0; p < MAX_PLAYERS; ++p)
	{
		const DROID *d = cmdDroidGetDesignator(p);
		arr.push_back(d != nullptr ? d->id : 0u);
	}
	j["designators"] = std::move(arr);
	return j;
}

static void readCommandDesignators(const nlohmann::ordered_json &j, uint32_t version)
{
	if (version != DESIGNATORS_SECTION_VERSION)
	{
		throw StateError("unsupported commandDesignators section version");
	}
	const nlohmann::ordered_json &arr = j.at("designators");
	for (unsigned p = 0; p < MAX_PLAYERS; ++p)
	{
		cmdDroidClearDesignator(p); // clear first - drops any stale pointer left by clearWorldObjects
		if (p < arr.size())
		{
			const uint32_t id = arr[p].get<uint32_t>();
			if (id != 0)
			{
				BASE_OBJECT *obj = getBaseObjFromData(id, p, OBJ_DROID);
				if (obj != nullptr)
				{
					cmdDroidSetDesignator(static_cast<DROID *>(obj)); // no-op unless it's a command droid
				}
			}
		}
	}
}

// MARK: - Section: messages / intelligence (apsMessages + proximity displays)
//
// Intel-screen messages, research notifications, and proximity blips (including MP beacons). Not
// sim-feedback (so absent messages would not desync), but part of a faithful savegame - especially
// campaign, where the skipped legacy loadGame no longer restores them. VIEWDATA is rebuilt per level
// and keyed by name, so messages are re-linked by name (not pointer) - object proximity messages store
// an (id, player, type) object ref resolved after the world is restored. Mirrors the legacy
// writeMessageFile / loadSaveMessage logic.

constexpr uint32_t MESSAGES_SECTION_VERSION = 1;

static nlohmann::ordered_json writeMessages()
{
	nlohmann::ordered_json j = nlohmann::ordered_json::object();
	j["version"] = MESSAGES_SECTION_VERSION;
	nlohmann::ordered_json arr = nlohmann::ordered_json::array();
	// Every player's messages, scope-independent: research/script/proximity messages are added in
	// the lockstep path on every machine (i.e. addMessage(MSG_RESEARCH,...) in research.cpp is not
	// selectedPlayer-gated), so the snapshotter's per-player lists are authoritative and can be
	// restored by saved player index with no remap. Known exception: human-targeted beacon blips
	// (NET_BEACONMSG is point-to-point, recvBeacon runs only on the addressee's machine).
	for (int player = 0; player < MAX_PLAYERS; ++player)
	{
		for (const MESSAGE *psMessage : apsMessages[player])
		{
			nlohmann::ordered_json m = nlohmann::ordered_json::object();
			m["player"] = player;
			m["type"] = static_cast<int>(psMessage->type);
			m["dataType"] = static_cast<int>(psMessage->dataType);
			m["read"] = psMessage->read;
			if (psMessage->type == MSG_PROXIMITY)
			{
				// The matching proximity display tells us POS_PROXDATA (view data / beacon) vs POS_PROXOBJ.
				auto it = std::find_if(apsProxDisp[player].begin(), apsProxDisp[player].end(), [psMessage](PROXIMITY_DISPLAY *psProx)
				{
					return psProx->psMessage == psMessage;
				});
				if (it == apsProxDisp[player].end())
				{
					continue; // orphaned proximity message (no display) - skip, as the legacy path asserts
				}
				if ((*it)->type == POS_PROXDATA)
				{
					m["proxData"] = true;
					const VIEWDATA *vd = psMessage->pViewData;
					m["name"] = vd != nullptr ? vd->name.toUtf8() : std::string("NULL");
					if (psMessage->dataType == MSG_DATA_BEACON)
					{
						const VIEW_PROXIMITY *vp = vd != nullptr ? static_cast<VIEW_PROXIMITY *>(vd->pData) : nullptr;
						if (vp != nullptr)
						{
							m["beaconX"] = vp->x;
							m["beaconY"] = vp->y;
							m["sender"] = vp->sender;
						}
					}
				}
				else
				{
					m["proxData"] = false;
					const BASE_OBJECT *psObj = psMessage->psObj;
					if (psObj != nullptr)
					{
						m["objId"] = psObj->id;
						m["objPlayer"] = psObj->player;
						m["objType"] = static_cast<int>(psObj->type);
					}
				}
			}
			else
			{
				const VIEWDATA *vd = psMessage->pViewData;
				m["name"] = vd != nullptr ? vd->name.toUtf8() : std::string("NULL");
			}
			arr.push_back(std::move(m));
		}
	}
	j["messages"] = std::move(arr);
	return j;
}

static void readMessages(const nlohmann::ordered_json &j, uint32_t version)
{
	if (version != MESSAGES_SECTION_VERSION)
	{
		throw StateError("unsupported messages section version");
	}
	// Clear any existing messages first so the saved set is authoritative and not duplicated.
	// Messages are re-added in saved (canonical) list order - addMessageToList keeps the type-sorted
	// ordering, so the list round-trips exactly.
	freeMessages();
	if (!j.contains("messages"))
	{
		return;
	}
	for (const auto &m : j.at("messages"))
	{
		const int player = m.value("player", 0);
		if (player < 0 || player >= MAX_PLAYERS)
		{
			continue;
		}
		const MESSAGE_TYPE type = static_cast<MESSAGE_TYPE>(reqRange(m.value("type", 0), 0, MSG_TYPES - 1));
		const int dataType = m.value("dataType", static_cast<int>(MSG_DATA_DEFAULT));
		const bool read = m.value("read", false);
		if (type == MSG_PROXIMITY)
		{
			const bool proxData = m.value("proxData", true);
			if (!proxData)
			{
				// Object proximity: resolve the object ref (objects already restored).
				BASE_OBJECT *psObj = getBaseObjFromData(m.value("objId", 0), m.value("objPlayer", 0), static_cast<OBJECT_TYPE>(m.value("objType", 0)));
				if (!validProximityMessageObject(psObj))
				{
					debug(LOG_INFO, "Skipping proximity message for missing or invalid object id %d", m.value("objId", 0));
					continue;
				}
				MESSAGE *psMessage = addMessage(type, true, player);
				if (psMessage != nullptr)
				{
					psMessage->read = read;
					psMessage->psObj = psObj;
				}
			}
			else
			{
				MESSAGE *psMessage = addMessage(type, false, player);
				if (psMessage != nullptr)
				{
					psMessage->read = read;
					VIEWDATA *psViewData = nullptr;
					if (dataType == MSG_DATA_BEACON)
					{
						psMessage->dataType = MSG_DATA_BEACON; // addMessage()/createMessage() default to DEFAULT
						psViewData = CreateBeaconViewData(m.value("sender", 0), m.value("beaconX", 0u), m.value("beaconY", 0u));
					}
					else if (m.contains("name") && m.at("name").get<std::string>() != "NULL")
					{
						psViewData = getViewData(WzString::fromUtf8(m.at("name").get<std::string>()));
					}
					if (psViewData != nullptr && (psViewData->type == VIEW_PROX || psViewData->type == VIEW_BEACON))
					{
						psMessage->pViewData = psViewData;
						// Keep the beacon/proximity z at or above terrain height.
						VIEW_PROXIMITY *vp = dynamic_cast<VIEW_PROXIMITY *>(psViewData->pData);
						if (vp != nullptr)
						{
							const int terrainHeight = map_Height(gameWorld.map, vp->x, vp->y);
							if (static_cast<int>(vp->z) < terrainHeight)
							{
								vp->z = terrainHeight;
							}
						}
					}
					else
					{
						removeMessage(psMessage, player); // unresolved view data (mod/data mismatch) - drop
					}
				}
			}
		}
		else
		{
			MESSAGE *psMessage = addMessage(type, false, player);
			if (psMessage != nullptr)
			{
				psMessage->read = read;
				VIEWDATA *psViewData = (m.contains("name") && m.at("name").get<std::string>() != "NULL")
					? getViewData(WzString::fromUtf8(m.at("name").get<std::string>())) : nullptr;
				if (psViewData != nullptr)
				{
					psMessage->pViewData = psViewData;
				}
				else
				{
					removeMessage(psMessage, player); // unresolved view data - drop
				}
			}
		}
	}
	jsDebugMessageUpdate();
}

void applyGameStateMessages(const nlohmann::ordered_json &gameStateDoc)
{
	if (!gameStateDoc.is_object() || !gameStateDoc.contains("messages"))
	{
		return;
	}
	const nlohmann::ordered_json &sec = gameStateDoc.at("messages");
	readMessages(sec, sec.value("version", 0u));
}

// MARK: - Section: combat modifiers (per-player experience gain)
//
// experienceGain[player] (projectile.cpp, default 100) is a per-player percentage that scales the
// experience every unit earns from dealing damage (proj_UpdateExperience). It changes how fast droids
// rank up, and rank feeds accuracy/damage/regen - so this is part of the deterministic simulation.
// It is set only by the setExperienceModifier script API and is otherwise reset to 100 at level init -
// without this section a cold-load resume would silently revert every player to 100%, diverging combat
// outcomes. Global sim state, so written/read for all players regardless of ScriptScope.

constexpr uint32_t COMBAT_MODIFIERS_SECTION_VERSION = 1;

static nlohmann::ordered_json writeCombatModifiers()
{
	nlohmann::ordered_json j = nlohmann::ordered_json::object();
	j["version"] = COMBAT_MODIFIERS_SECTION_VERSION;
	nlohmann::ordered_json exp = nlohmann::ordered_json::array();
	for (unsigned p = 0; p < MAX_PLAYERS; ++p)
	{
		exp.push_back(getExpGain(p));
	}
	j["experienceGain"] = std::move(exp);
	return j;
}

static void readCombatModifiers(const nlohmann::ordered_json &j, uint32_t version)
{
	if (version != COMBAT_MODIFIERS_SECTION_VERSION)
	{
		throw StateError("unsupported combatModifiers section version");
	}
	if (j.contains("experienceGain"))
	{
		const nlohmann::ordered_json &exp = j.at("experienceGain");
		for (unsigned p = 0; p < MAX_PLAYERS && p < exp.size(); ++p)
		{
			setExpGain(p, exp[p].get<int>());
		}
	}
}

// MARK: - Section: Miscellaneous synchronised sim globals with no larger home
//
//  - formationSpeedLimiting: per-player toggle (GAME_SYNC_OPT_CHANGE) gating formation movement speed
//  - transporterLaunchTime: launch time of an in-flight transporter, deciding its DACTION_TRANSPORTOUT
//    arrival tick (gameTime > launchTime + TRANSPORTOUT_TIME)
//  - transporterOnMission: transporter UI-context flag read by the synchronised embark/disembark/launch
//    paths (which droid world-list they touch). Off-world (reinforcement) mode is single-player campaign
//    only, so it is always false in multiplayer.

constexpr uint32_t SIM_MISC_SECTION_VERSION = 1;

static nlohmann::ordered_json writeSimMisc()
{
	nlohmann::ordered_json j = nlohmann::ordered_json::object();
	j["version"] = SIM_MISC_SECTION_VERSION;
	nlohmann::ordered_json fsl = nlohmann::ordered_json::array();
	for (unsigned p = 0; p < MAX_PLAYERS; ++p)
	{
		fsl.push_back(moveFormationSpeedLimitingOn(p));
	}
	j["formationSpeedLimiting"] = std::move(fsl);
	j["transporterLaunchTime"] = transporterGetLaunchTime();
	j["transporterOnMission"] = transporterGetOnMission();
	return j;
}

static void readSimMisc(const nlohmann::ordered_json &j, uint32_t version)
{
	if (version != SIM_MISC_SECTION_VERSION)
	{
		throw StateError("unsupported simMisc section version");
	}
	const nlohmann::ordered_json &fsl = j.at("formationSpeedLimiting");
	if (!fsl.is_array() || fsl.size() != MAX_PLAYERS)
	{
		throw StateError("simMisc.formationSpeedLimiting size mismatch");
	}
	for (unsigned p = 0; p < MAX_PLAYERS; ++p)
	{
		moveRestoreFormationSpeedLimiting(p, fsl[p].get<bool>());
	}
	transporterSetLaunchTime(j.at("transporterLaunchTime").get<uint32_t>());
	// The off-world reinforcement transporter mode does not exist in multiplayer - enforce the invariant
	// on restore so a malformed or campaign-authored snapshot can never leave it set in an MP session.
	bool onMission = j.value("transporterOnMission", false);
	if (bMultiPlayer)
	{
		onMission = false;
	}
	transporterRestoreOnMission(onMission);
}

// MARK: - Section: scriptPlayerData
//
// NetPlay.scriptSetPlayerDataStrings: per-player key/value strings set by the setPlayerData() wzapi
// (currently only "usertype"), consumed by the game story log and the player UI. It is script-driven and
// identical on every client. That makes it shared game state rather than per-client presentation, so it
// belongs in the GameState document rather than the disk-only local view/meta state. It is not
// sim-authoritative and does not feed the determinism CRC.

constexpr uint32_t SCRIPT_PLAYER_DATA_SECTION_VERSION = 1;

static nlohmann::ordered_json writeScriptPlayerData()
{
	nlohmann::ordered_json j = nlohmann::ordered_json::object();
	j["version"] = SCRIPT_PLAYER_DATA_SECTION_VERSION;
	// Always emit exactly MAX_PLAYERS entries (matching the read side's invariant) so the round-trip is
	// byte-stable. Each per-player store is a std::unordered_map, so emit its keys sorted. Iterating it
	// directly would reorder keys by hash between the live and restored maps.
	nlohmann::ordered_json arr = nlohmann::ordered_json::array();
	for (unsigned p = 0; p < MAX_PLAYERS; ++p)
	{
		nlohmann::ordered_json obj = nlohmann::ordered_json::object();
		if (p < NetPlay.scriptSetPlayerDataStrings.size())
		{
			const auto &m = NetPlay.scriptSetPlayerDataStrings[p];
			std::vector<std::string> keys;
			keys.reserve(m.size());
			for (const auto &kv : m) { keys.push_back(kv.first); }
			std::sort(keys.begin(), keys.end());
			for (const auto &k : keys) { obj[k] = m.at(k); }
		}
		arr.push_back(std::move(obj));
	}
	j["players"] = std::move(arr);
	return j;
}

static void readScriptPlayerData(const nlohmann::ordered_json &j, uint32_t version)
{
	if (version != SCRIPT_PLAYER_DATA_SECTION_VERSION)
	{
		throw StateError("unsupported scriptPlayerData section version");
	}
	const nlohmann::ordered_json &arr = j.at("players");
	if (!arr.is_array())
	{
		throw StateError("scriptPlayerData.players must be an array");
	}
	// Keep the MAX_PLAYERS invariant (setGameStoryLogPlayerDataValue indexes by player), tolerating an
	// over- or under-sized array from untrusted input.
	NetPlay.scriptSetPlayerDataStrings.assign(MAX_PLAYERS, {});
	for (size_t idx = 0; idx < arr.size() && idx < MAX_PLAYERS; ++idx)
	{
		NetPlay.scriptSetPlayerDataStrings[idx] = arr[idx].get<std::unordered_map<std::string, std::string>>();
	}
}

// MARK: - Section: campaign
//
// Campaign sim state that scripts mutate and deterministic code reads:
//  - campaignNumber / campaignName: set by the setCampaignNumber() wzapi. campaignNumber is read by
//    deterministic sim - notably the oil-drum pickup power (move.cpp), gated to single-player campaign,
//    where Beta/Gamma give extra power per drum - plus mission flow and the (presentation-only) radar.
//    campaignName is normally derived from the number (setCampaignNumber re-derives it), but is persisted
//    explicitly too since it can be set independently (setCampaignName) and is restored after the number
//    so the saved value wins. These gamestate values are authoritative, and applied after any savegame
//    setup header values.
//  - tweaks: camTweakOptions (campaigninfo.cpp) - campaign-config gameplay toggles chosen at campaign
//    start (fastExp, heavilyDamagedPenalty, ps1Modifiers, autosavesOnly, etc), cleared at level init, so
//    without this a cold-load would resume with every tweak reverted to default. Campaign-only (empty for
//    skirmish/MP), but simulation-related (they alter experience/damage/behaviour).
// Restored before the world/combat resumes. Campaign-only (empty/default in MP/skirmish), but campaignNumber
// feeds deterministic sim in single-player.

constexpr uint32_t CAMPAIGN_SECTION_VERSION = 1;

static nlohmann::ordered_json writeCampaign()
{
	nlohmann::ordered_json j = nlohmann::ordered_json::object();
	j["version"] = CAMPAIGN_SECTION_VERSION;
	j["campaignNumber"] = getCampaignNumber();
	j["campaignName"] = getCampaignName();
	// getCamTweakOptions() is a std::unordered_map, whose iteration order is non-deterministic and, worse,
	// differs between the live map and the map rebuilt from a restored snapshot - so iterating it directly
	// yields an unstable key order that breaks the byte-exact round-trip. Emit the keys sorted for a stable,
	// reproducible order. (Per-element assignment also sidesteps the cross-basic_json mapped-type trait: the
	// map's mapped-type is a *different* basic_json specialization than the document, so a whole-map
	// conversion mis-dispatches - element assignment uses the well-defined implicit conversion.)
	const auto &camTweaks = getCamTweakOptions();
	std::vector<std::string> tweakKeys;
	tweakKeys.reserve(camTweaks.size());
	for (const auto &kv : camTweaks)
	{
		tweakKeys.push_back(kv.first);
	}
	std::sort(tweakKeys.begin(), tweakKeys.end());
	nlohmann::ordered_json tweaks = nlohmann::ordered_json::object();
	for (const std::string &key : tweakKeys)
	{
		tweaks[key] = camTweaks.at(key); // nlohmann::json value -> ordered_json element
	}
	j["tweaks"] = std::move(tweaks);
	return j;
}

static void readCampaign(const nlohmann::ordered_json &j, uint32_t version)
{
	if (version != CAMPAIGN_SECTION_VERSION)
	{
		throw StateError("unsupported campaign section version");
	}
	setCampaignNumber(j.value("campaignNumber", 0u));
	// setCampaignNumber() re-derives campaignName from the number - override with the explicitly saved name
	// (it can be set independently via setCampaignName), applied after the number so the saved value wins
	if (j.contains("campaignName") && j.at("campaignName").is_string())
	{
		setCampaignName(j.at("campaignName").get<std::string>());
	}
	if (j.contains("tweaks") && j.at("tweaks").is_object())
	{
		// Decode into the engine's nlohmann::json-keyed map element-by-element (see writeCampaign):
		// a templated .get<unordered_map<string, nlohmann::json>>() on the document's ordered_json
		// mis-detects the differently-specialized map as an array type and throws.
		std::unordered_map<std::string, nlohmann::json> opts;
		const nlohmann::ordered_json &tweaksObj = j.at("tweaks");
		for (auto it = tweaksObj.begin(); it != tweaksObj.end(); ++it)
		{
			opts.emplace(it.key(), it.value()); // ordered_json value -> nlohmann::json
		}
		setCamTweakOptions(std::move(opts));
	}
	// The damage modifiers depend on the tweaks (ps1Modifiers), and stage two computed them before the tweaks were
	// back. In a skirmish or MP game this sets them to 100/100, as a game start does.
	resetDamageModifiers();
}

// MARK: - Section: presentation state (renderer / UI display globals)
//
// Cosmetic renderer + UI state that scripts set via setSunPosition / setSunIntensity / setFogColour /
// setWeather / setSky / setRevealStatus / setMiniMap / changePlayerColour (wzapi.cpp). These are pure
// display globals - none feed the sync-CRC / lockstep simulation - so this is a savegame-fidelity
// section, NOT a determinism one: it lives outside the CRC-covered state, and a missing or malformed
// block simply leaves the engine/tileset defaults (which the level-data load re-applies on cold-load)
// in place. Written/read unconditionally (independent of ScriptScope) and safe to apply on any client.
// playerColour is per-player identity but display-only.
//
// setSky carries a texture page name (display3d.cpp now stores it) - on restore the page is verified
// against the VFS first, and a missing texture (ex: from an unmounted mod) is logged and skipped -
// cosmetic loss, never a load failure.
//
// A mod that re-applies these in eventGameLoaded overrides this restore harmlessly (script wins,
// exactly as before) - the fidelity gain is for state changed mid-match and never re-applied on load.
//
// Version 2: "replacedTextures", the texture pages replaceTexture() loaded another file into,
// as [the file the page was loaded from, the file it shows].
// Texture pages last until stageOneShutDown, so a replacement carries over the levels of a campaign
// (a later level whose models need the page under its original name loads it again).
// The list is the pages' state, not the calls (restoreReplacedTextures makes the pages match it).
// Version 1 is still read (no textures).

constexpr uint32_t PRESENTATION_SECTION_VERSION = 2;

static nlohmann::ordered_json writeLightVec4(const glm::vec4 &v)
{
	return nlohmann::ordered_json::array({ v.x, v.y, v.z, v.w });
}

static nlohmann::ordered_json writePresentation()
{
	nlohmann::ordered_json j = nlohmann::ordered_json::object();
	j["version"] = PRESENTATION_SECTION_VERSION;

	const Vector3f sun = getTheSun();
	j["sun"] = nlohmann::ordered_json::array({ sun.x, sun.y, sun.z });

	j["ambient"] = writeLightVec4(pie_GetLighting0(LIGHT_AMBIENT));
	j["diffuse"] = writeLightVec4(pie_GetLighting0(LIGHT_DIFFUSE));
	j["specular"] = writeLightVec4(pie_GetLighting0(LIGHT_SPECULAR));

	j["fogColour"] = pie_GetFogColour().rgba();
	j["weather"] = static_cast<int>(atmosGetWeatherType());

	nlohmann::ordered_json sky = nlohmann::ordered_json::object();
	sky["page"] = getCurrentSkyboxPage();
	sky["windSpeed"] = getCurrentSkyboxWindSpeed();
	sky["scale"] = getCurrentSkyboxScale();
	j["skybox"] = std::move(sky);

	j["revealActive"] = getRevealStatus();
	j["radarPermitted"] = radarPermitted;

	nlohmann::ordered_json colours = nlohmann::ordered_json::array();
	for (unsigned p = 0; p < MAX_PLAYERS; ++p)
	{
		colours.push_back(getPlayerColour(p));
	}
	j["playerColour"] = std::move(colours);

	nlohmann::ordered_json textures = nlohmann::ordered_json::array();
	for (const auto &replaced : getReplacedTextures())
	{
		textures.push_back(nlohmann::ordered_json::array({ replaced.first, replaced.second }));
	}
	j["replacedTextures"] = std::move(textures);
	return j;
}

static void applyLightVec4(const nlohmann::ordered_json &j, const char *key, LIGHTING_TYPE entry)
{
	if (!j.contains(key))
	{
		return;
	}
	const nlohmann::ordered_json &a = j.at(key);
	if (!a.is_array() || a.size() < 4)
	{
		return;
	}
	float v[4] = { a[0].get<float>(), a[1].get<float>(), a[2].get<float>(), a[3].get<float>() };
	pie_Lighting0(entry, v);
}

static void readPresentation(const nlohmann::ordered_json &j, uint32_t version)
{
	if (version < 1 || version > PRESENTATION_SECTION_VERSION)
	{
		throw StateError("unsupported presentation section version");
	}
	if (j.contains("sun"))
	{
		const nlohmann::ordered_json &a = j.at("sun");
		if (a.is_array() && a.size() >= 3)
		{
			// setTheSun re-normalises, so feeding back getTheSun()'s scaled vector preserves direction
			setTheSun(Vector3f(a[0].get<float>(), a[1].get<float>(), a[2].get<float>()));
		}
	}
	applyLightVec4(j, "ambient", LIGHT_AMBIENT);
	applyLightVec4(j, "diffuse", LIGHT_DIFFUSE);
	applyLightVec4(j, "specular", LIGHT_SPECULAR);
	if (j.contains("fogColour"))
	{
		const uint32_t rgba = j.at("fogColour").get<uint32_t>();
		PIELIGHT c;
		c.byte.r = static_cast<uint8_t>(rgba & 0xff);
		c.byte.g = static_cast<uint8_t>((rgba >> 8) & 0xff);
		c.byte.b = static_cast<uint8_t>((rgba >> 16) & 0xff);
		c.byte.a = static_cast<uint8_t>((rgba >> 24) & 0xff);
		pie_SetFogColour(c);
	}
	if (j.contains("weather"))
	{
		const int wt = j.at("weather").get<int>();
		if (wt >= 0 && wt <= WT_NONE)
		{
			atmosSetWeatherType(static_cast<WT_CLASS>(wt));
		}
	}
	if (j.contains("skybox"))
	{
		const nlohmann::ordered_json &sky = j.at("skybox");
		if (sky.is_object() && sky.contains("page"))
		{
			const std::string page = sky.at("page").get<std::string>();
			const float wind = sky.value("windSpeed", 0.0f);
			const float scale = sky.value("scale", 10000.0f);
			// Presentation-only: the skybox texture may come from a mod that is no longer mounted, so
			// verify it exists in the VFS first. If it's missing, log and keep the current skybox rather
			// than loading a null texture - a cosmetic loss, never a load failure.
			if (page.empty())
			{
				// nothing to restore
			}
			else if (PHYSFS_exists(WzString::fromUtf8(page)))
			{
				setSkyBox(page.c_str(), wind, scale);
			}
			else
			{
				debug(LOG_WARNING, "presentation: skybox page '%s' not found in VFS - keeping current skybox", page.c_str());
			}
		}
	}
	if (j.contains("revealActive"))
	{
		setRevealStatus(j.at("revealActive").get<bool>());
		// As the script call does (setRevealStatus()). Otherwise the tiles' display levels of the abandoned
		// timeline (an in-process restore) would stay until each tile is seen again.
		// A cold load does it again in stageThreeInitialise.
		if (gameWorld.map.tiles)
		{
			preProcessVisibility(gameWorld.map);
		}
	}
	if (j.contains("radarPermitted"))
	{
		radarPermitted = j.at("radarPermitted").get<bool>();
	}
	if (j.contains("playerColour"))
	{
		const nlohmann::ordered_json &colours = j.at("playerColour");
		if (colours.is_array())
		{
			for (unsigned p = 0; p < MAX_PLAYERS && p < colours.size(); ++p)
			{
				setPlayerColour(p, colours[p].get<UDWORD>());
			}
		}
	}
	if (version >= 2 && j.contains("replacedTextures"))
	{
		std::vector<std::pair<std::string, std::string>> replaced;
		for (const nlohmann::ordered_json &r : j.at("replacedTextures"))
		{
			replaced.emplace_back(r.at(0).get<std::string>(), r.at(1).get<std::string>());
		}
		restoreReplacedTextures(replaced);
	}
}

void applyGameStatePresentation(const nlohmann::ordered_json &gameStateDoc)
{
	if (!gameStateDoc.is_object() || !gameStateDoc.contains("presentation"))
	{
		return;
	}
	const nlohmann::ordered_json &sec = gameStateDoc.at("presentation");
	readPresentation(sec, sec.value("version", 0u));
}

// MARK: - Top-level document

nlohmann::ordered_json gameStateToJson(ScriptScope scriptScope, bool forSavegame)
{
	nlohmann::ordered_json j = nlohmann::ordered_json::object();
	// An ordered_json object copies (not moves) every section built so far each time it grows.
	j.get_ref<nlohmann::ordered_json::object_t &>().reserve(32);
	j["format"] = GAMESTATE_FORMAT_TAG;
	j["formatVersion"] = GAMESTATE_FORMAT_VERSION;
	// Main-world static terrain, serialized first (restored first too) so the snapshot is
	// self-contained: the loader builds the world on this terrain before anything references tiles,
	// with no separate map-file data. (Off-world terrain stays nested in the mission section.)
	j["mapTerrain"] = writeMapTerrain(gameWorld.map, true);
	j["determinismCore"] = writeDeterminismCore();
	j["diplomacy"] = writeDiplomacy();
	j["power"] = writePower();
	j["research"] = writeResearch();
	j["upgrades"] = writeUpgrades(forSavegame);
	j["combatModifiers"] = writeCombatModifiers();
	j["simMisc"] = writeSimMisc();
	j["campaign"] = writeCampaign();
	j["availability"] = writeAvailability();
	j["limits"] = writeLimits();
	j["templates"] = writeTemplates();
	j["production"] = writeProduction();
	j["scores"] = writeScores();
	j["recycledExperience"] = writeRecycledExperience();
	j["formations"] = writeFormations();
	j["world"] = writeWorldObjects(gameWorld, false);
	j["dangerMaps"] = writeDangerMaps(gameWorld);
	j["pendingRoutes"] = writePendingRoutes();
	j["mission"] = writeMission();
	j["dying"] = writeDying();
	j["projectiles"] = writeProjectiles();
	j["spotters"] = writeSpotters();
	j["commandDesignators"] = writeCommandDesignators();
	j["messages"] = writeMessages();
	j["objectives"] = objectivesWrite();
	j["presentation"] = writePresentation();
	j["scriptPlayerData"] = writeScriptPlayerData();
	j["scripting"] = writeScripting(scriptScope);
	return j;
}

// MARK: - Document check (in-process restores)
//
// What the document alone decides is checked before an in-process restore changes anything,
// so a snapshot that can't be restored is rejected while the live game can still go on:
// the sections and their versions, the map dimensions and blobs, the stats of every object, unique object ids,
// every structure and feature on its map
// (and each structure clear of the map edge and of the others, as buildStructureDir requires),
// the death times of the dying objects,
// and that every object reference outside the scripts resolves to an object of the document.

namespace
{

[[noreturn]] void documentCheckFail(const std::string &what)
{
	throw StateError("document check: " + what);
}

struct DocumentIndex
{
	std::set<std::pair<int, uint32_t>> ids;                // (type, id): unique per type
	std::set<std::tuple<int, unsigned, uint32_t>> objects; // (type, player (0 for features), id)

	void add(int type, unsigned player, uint32_t id)
	{
		static const char *const names[] = {"droid", "structure", "feature"};
		if (!ids.insert({type, id}).second)
		{
			documentCheckFail(std::string("duplicate ") + names[type] + " id " + std::to_string(id));
		}
		objects.insert({type, type == OBJ_FEATURE ? 0u : player, id});
	}
};

void checkSectionVersion(const nlohmann::ordered_json &sec, const char *name, uint32_t version)
{
	if (!sec.is_object() || sec.value("version", 0u) != version)
	{
		documentCheckFail(std::string("section ") + name + " is missing or not version " + std::to_string(version));
	}
}

// The dimensions of a world's terrain (0 x 0: none), after checking its blobs
std::pair<int, int> checkMapTerrain(const nlohmann::ordered_json &t)
{
	if (!t.is_object() || !t.contains("width"))
	{
		return {0, 0};
	}
	const int w = t.at("width").get<int>();
	const int h = t.at("height").get<int>();
	if (w <= 0 || h <= 0 || w > MAP_MAXWIDTH || h > MAP_MAXHEIGHT)
	{
		documentCheckFail("map dimensions out of range");
	}
	const size_t n = static_cast<size_t>(w) * static_cast<size_t>(h);
	const std::pair<const char *, size_t> blobs[] = {{"texture", n * 2}, {"tileHeight", n * 4}, {"water", n * 4}};
	for (const auto &blob : blobs)
	{
		const nlohmann::ordered_json &b = t.at(blob.first);
		if (!b.is_string() || b.get_ref<const nlohmann::ordered_json::string_t &>().size() != (blob.second + 2) / 3 * 4)
		{
			documentCheckFail(std::string("map terrain ") + blob.first + " has the wrong size");
		}
	}
	return {w, h};
}

void checkDroidParts(const nlohmann::ordered_json &d)
{
	const nlohmann::ordered_json &parts = d.at("parts");
	const std::pair<const char *, COMPONENT_TYPE> single[] = {{"body", COMP_BODY}, {"brain", COMP_BRAIN}, {"propulsion", COMP_PROPULSION},
		{"repair", COMP_REPAIRUNIT}, {"ecm", COMP_ECM}, {"sensor", COMP_SENSOR}, {"construct", COMP_CONSTRUCT}};
	for (const auto &part : single)
	{
		const std::string id = parts.at(part.first).get<std::string>();
		if (getCompFromID(part.second, WzString::fromUtf8(id)) < 0)
		{
			documentCheckFail("droid " + std::to_string(d.at("id").get<uint32_t>()) + " has an unknown " + part.first + ": " + id);
		}
	}
	for (const auto &weapon : parts.at("weapons"))
	{
		if (getCompFromID(COMP_WEAPON, WzString::fromUtf8(weapon.get<std::string>())) < 0)
		{
			documentCheckFail("droid " + std::to_string(d.at("id").get<uint32_t>()) + " has an unknown weapon: " + weapon.get<std::string>());
		}
	}
}

void checkWorld(const nlohmann::ordered_json &w, std::pair<int, int> mapSize, DocumentIndex &index, const char *worldName)
{
	checkSectionVersion(w, worldName, WORLD_SECTION_VERSION);
	const nlohmann::ordered_json &dyn = w.at("mapDynamic");
	if (dyn.contains("width") && (dyn.at("width").get<int>() != mapSize.first || dyn.at("height").get<int>() != mapSize.second))
	{
		documentCheckFail(std::string(worldName) + ": the dynamic map state doesn't match the terrain's dimensions");
	}
	const bool hasMap = mapSize.first > 0;
	auto onMap = [&](const StructureBounds &b) {
		return b.map.x >= 0 && b.map.y >= 0 && b.map.x + b.size.x <= mapSize.first && b.map.y + b.size.y <= mapSize.second;
	};
	for (const auto &f : w.at("features"))
	{
		const uint32_t id = f.at("id").get<uint32_t>();
		const SDWORD statIndex = getFeatureStatFromName(WzString::fromUtf8(f.at("statId").get<std::string>()));
		if (statIndex < 0)
		{
			documentCheckFail("feature " + std::to_string(id) + " has an unknown stat");
		}
		const Vector2i pos(f.at("pos")[0].get<int>(), f.at("pos")[1].get<int>());
		if (!hasMap || !onMap(getStructureBounds(&asFeatureStats[statIndex], pos)))
		{
			documentCheckFail(std::string(worldName) + ": feature " + std::to_string(id) + " is off the map");
		}
		index.add(OBJ_FEATURE, f.at("player").get<unsigned>(), id);
	}
	std::set<std::pair<int, int>> structureTiles;
	for (const auto &s : w.at("structures"))
	{
		const uint32_t id = s.at("id").get<uint32_t>();
		const int statIndex = getStructStatFromName(WzString::fromUtf8(s.at("statId").get<std::string>()));
		if (statIndex < 0)
		{
			documentCheckFail("structure " + std::to_string(id) + " has an unknown stat");
		}
		const unsigned player = s.at("player").get<unsigned>();
		if (player >= MAX_PLAYERS)
		{
			documentCheckFail("structure " + std::to_string(id) + " has an invalid player");
		}
		// As buildStructureDir places it: snapped to the tile, clear of the map edge, on the map, on free tiles
		const STRUCTURE_STATS *psStats = &asStructureStats[statIndex];
		const uint16_t direction = s.at("rot")[0].get<uint16_t>();
		const Vector2i size = psStats->size(direction);
		const int x = (s.at("pos")[0].get<int>() & ~TILE_MASK) + size.x % 2 * TILE_UNITS / 2;
		const int y = (s.at("pos")[1].get<int>() & ~TILE_MASK) + size.y % 2 * TILE_UNITS / 2;
		if (!hasMap || map_coord(x) < TOO_NEAR_EDGE || map_coord(x) > mapSize.first - TOO_NEAR_EDGE
		    || map_coord(y) < TOO_NEAR_EDGE || map_coord(y) > mapSize.second - TOO_NEAR_EDGE)
		{
			documentCheckFail(std::string(worldName) + ": structure " + std::to_string(id) + " is too near the map edge, or off the map");
		}
		const StructureBounds b = getStructureBounds(psStats, Vector2i(x, y), direction);
		if (!onMap(b))
		{
			documentCheckFail(std::string(worldName) + ": structure " + std::to_string(id) + " extends past the map");
		}
		for (int ty = b.map.y; ty < b.map.y + b.size.y; ++ty)
		{
			for (int tx = b.map.x; tx < b.map.x + b.size.x; ++tx)
			{
				if (!structureTiles.insert({tx, ty}).second)
				{
					documentCheckFail(std::string(worldName) + ": structure " + std::to_string(id) + " overlaps another structure");
				}
			}
		}
		index.add(OBJ_STRUCTURE, player, id);
	}
	for (const auto &d : w.at("droids"))
	{
		const uint32_t id = d.at("id").get<uint32_t>();
		if (!hasMap && !d.value("onMission", false))  // (as readDroidPass1 requires)
		{
			documentCheckFail(std::string(worldName) + ": droid " + std::to_string(id) + " in a world without a map");
		}
		checkDroidParts(d);
		index.add(OBJ_DROID, d.at("player").get<unsigned>(), id);
	}
}

// Every {id, player, type} object reference (writeObjRef) in a subtree resolves to an object of the document
void checkReferences(const nlohmann::ordered_json &j, const DocumentIndex &index)
{
	if (j.is_object())
	{
		if (j.size() == 3 && j.contains("id") && j.contains("player") && j.contains("type"))
		{
			const int type = j.at("type").get<int>();
			if (type == OBJ_DROID || type == OBJ_STRUCTURE || type == OBJ_FEATURE)
			{
				const uint32_t id = j.at("id").get<uint32_t>();
				const unsigned player = type == OBJ_FEATURE ? 0u : j.at("player").get<unsigned>();
				if (index.objects.count({type, player, id}) == 0)
				{
					documentCheckFail("a reference to object " + std::to_string(id) + " (type " + std::to_string(type)
					                  + ", player " + std::to_string(player) + ") doesn't resolve");
				}
			}
			return;
		}
		for (const auto &item : j.items())
		{
			checkReferences(item.value(), index);
		}
	}
	else if (j.is_array())
	{
		for (const auto &item : j)
		{
			if (item.is_structured())
			{
				checkReferences(item, index);
			}
		}
	}
}

} // anonymous namespace

void checkGameStateDocument(const nlohmann::ordered_json &j)
{
	try
	{
		if (!j.is_object() || j.value("format", std::string()) != GAMESTATE_FORMAT_TAG || j.value("formatVersion", 0u) != GAMESTATE_FORMAT_VERSION)
		{
			documentCheckFail("not a GameState document of this version");
		}
		const std::pair<const char *, uint32_t> sections[] = {
			{"determinismCore", DETERMINISM_CORE_VERSION}, {"diplomacy", DIPLOMACY_SECTION_VERSION}, {"power", POWER_SECTION_VERSION},
			{"research", RESEARCH_SECTION_VERSION}, {"upgrades", UPGRADES_SECTION_VERSION}, {"combatModifiers", COMBAT_MODIFIERS_SECTION_VERSION},
			{"simMisc", SIM_MISC_SECTION_VERSION}, {"campaign", CAMPAIGN_SECTION_VERSION}, {"availability", AVAILABILITY_SECTION_VERSION},
			{"limits", LIMITS_SECTION_VERSION}, {"templates", TEMPLATES_SECTION_VERSION}, {"production", PRODUCTION_SECTION_VERSION},
			{"scores", SCORES_SECTION_VERSION}, {"recycledExperience", RECYCLED_XP_SECTION_VERSION}, {"formations", FORMATIONS_SECTION_VERSION},
			{"world", WORLD_SECTION_VERSION}, {"dangerMaps", DANGER_SECTION_VERSION}, {"pendingRoutes", PENDING_ROUTES_VERSION},
			{"mission", MISSION_SECTION_VERSION}, {"dying", DYING_SECTION_VERSION}, {"projectiles", PROJECTILES_SECTION_VERSION},
			{"spotters", SPOTTERS_SECTION_VERSION}, {"commandDesignators", DESIGNATORS_SECTION_VERSION}, {"messages", MESSAGES_SECTION_VERSION},
			{"presentation", PRESENTATION_SECTION_VERSION}, {"scriptPlayerData", SCRIPT_PLAYER_DATA_SECTION_VERSION},
			{"scripting", SCRIPTING_SECTION_VERSION},
		};
		for (const auto &section : sections)
		{
			if (!j.contains(section.first))
			{
				documentCheckFail(std::string("section ") + section.first + " is missing");
			}
			checkSectionVersion(j.at(section.first), section.first, section.second);
		}
		// (Optional: documents from before objectives existed have none)
		if (j.contains("objectives"))
		{
			checkSectionVersion(j.at("objectives"), "objectives", OBJECTIVES_SECTION_VERSION);
		}

		DocumentIndex index;
		checkWorld(j.at("world"), checkMapTerrain(j.at("mapTerrain")), index, "world");
		const nlohmann::ordered_json &missionSection = j.at("mission");
		checkWorld(missionSection.at("world"), checkMapTerrain(missionSection.at("mapTerrain")), index, "off-world");
		for (const auto &d : missionSection.at("limboDroids"))
		{
			checkDroidParts(d);
			index.add(OBJ_DROID, d.at("player").get<unsigned>(), d.at("id").get<uint32_t>());
		}
		// The dying objects (ghosts) can be referenced too, and died in the snapshot's tick or the one before
		const uint32_t docGameTime = j.at("determinismCore").at("gameTime").get<uint32_t>();
		for (const auto &o : j.at("dying").at("objects"))
		{
			const int type = o.at("type").get<int>();
			const uint32_t died = o.at("died").get<uint32_t>();
			if (type < OBJ_DROID || type > OBJ_FEATURE || died <= NOT_CURRENT_LIST || died > docGameTime)
			{
				documentCheckFail("dying object " + std::to_string(o.at("id").get<uint32_t>()) + " has an invalid type or death time");
			}
			index.add(type, o.at("player").get<unsigned>(), o.at("id").get<uint32_t>());
		}
		for (const auto &item : j.items())
		{
			// The scripts' saved globals may hold plain copies of objects that are gone, legitimately
			if (item.key() != "scripting" && item.key() != "mapTerrain" && item.key() != "dangerMaps")
			{
				checkReferences(item.value(), index);
			}
		}
	}
	catch (const nlohmann::ordered_json::exception &e)
	{
		documentCheckFail(std::string("malformed document: ") + e.what());
	}
}

// The running script instances are the ones the snapshot saved: every saved instance is running, and no other
static void checkScriptInstancesMatch(const nlohmann::ordered_json &j)
{
	if (!scriptsAreReady())
	{
		return;
	}
	try
	{
		const nlohmann::ordered_json &states = j.at("scripting").at("states");
		const nlohmann::ordered_json &instances = states.at("instances");
		for (const auto &instance : instances)
		{
			const int player = instance.at("me").get<int>();
			const std::string scriptName = instance.at("scriptName").get<std::string>();
			if (!scriptInstanceRunning(player, scriptName))
			{
				documentCheckFail("the snapshot's script " + scriptName + " of player " + std::to_string(player) + " isn't running");
			}
		}
		if (instances.size() != scriptInstanceCount())
		{
			documentCheckFail("the snapshot has " + std::to_string(instances.size()) + " script instance(s), the game runs "
			                  + std::to_string(scriptInstanceCount()));
		}
	}
	catch (const nlohmann::ordered_json::exception &e)
	{
		documentCheckFail(std::string("malformed scripting section: ") + e.what());
	}
}

// The restore stage gameStateFromJson has reached (nullptr: none, the live state is untouched), and a stage at
// which to throw (test-only, --gamestate-rewind-fault=throw-at:<stage>).
static const char *g_restoreStage = nullptr;
static std::string g_restoreFaultStage;

static void restoreStage(const char *name)
{
	g_restoreStage = name;
	if (!g_restoreFaultStage.empty() && g_restoreFaultStage == name)
	{
		throw StateError(std::string("injected fault at restore stage ") + name);
	}
}

const char *gameStateLastRestoreStage()
{
	return g_restoreStage;
}

void setGameStateRestoreFaultStage(const std::string &stage)
{
	g_restoreFaultStage = stage;
}

void gameStateFromJson(const nlohmann::ordered_json &j, RestoreKind kind, ScriptScope scriptScope, bool deferMessages)
{
	const bool inProcess = kind == RestoreKind::InProcess;
	g_restoreStage = nullptr;
	if (!j.is_object())
	{
		throw StateError("GameState snapshot must be a JSON object");
	}
	if (j.value("format", std::string()) != GAMESTATE_FORMAT_TAG)
	{
		throw StateError("not a GameState snapshot (bad format tag)");
	}
	const uint32_t fmtVer = j.value("formatVersion", 0u);
	if (fmtVer != GAMESTATE_FORMAT_VERSION)
	{
		throw StateError("unsupported GameState container format version");
	}

	// Each subsystem is a top-level section object carrying its own "version".
	// Unknown sections are ignored.

	// Checked before anything changes, so a snapshot that can't be restored is rejected while the live game can go on
	if (inProcess)
	{
		checkGameStateDocument(j);
		checkScriptInstancesMatch(j);
	}

	// From here on the live state is changed
	restoreStage("teardown");

	// Stop the SKIRMISH danger worker (if one is running) BEFORE the world is torn down and the aux/block
	// maps are reallocated by readMapTerrain - the worker writes auxMap[MAX_PLAYERS+AUX_DANGERMAP] /
	// reads blockMap[AUX_DANGERMAP], so reallocating those underneath it would race / use-after-free.
	// No-op on the disk cold-load path (mapInit has not started a worker yet) - the in-process round-trip
	// and in-place resume are the cases with a live worker here. The danger overlay is re-applied by the
	// dangerMaps post-pass below and the worker is (re)started by the next mapInit.
	mapStopDangerThreadForReconstruct();
	g_unresolvedObjRefs = 0;
	g_mistypedObjRefs = 0;
	g_formationRepairs = 0;

	// Let the path workers finish before the map is replaced.
	// A running search reads the live map's size and corridors.
	fpathActiveBackend().waitForIdle();

	// Drop the pathfinding caches. The current tick's blocking maps are only discarded when a request comes
	// at a different gameTime, so after an in-process restore to an earlier moment,
	// a request at the tick the live game last pathed in would reuse that tick's map (and its search contexts)
	// from the abandoned timeline.
	fpathActiveBackend().hardReset();

	// Purge the pending destroyed-object list before teardown. Objects killed in the tick(s) before the
	// snapshot were moved off the world lists onto the global psDestroyedObj, so clearWorldObjects never
	// frees them. Left in place, the next objmemUpdate would fire triggerEventDestroyed / free them on the
	// resumed tick - the pre-restore timeline leaking into the restored one. (No-op when the list is empty:
	// cold-load starts fresh, the in-process round-trip usually has none pending.)
	// First take the tile visibility of the ones whose removal is still pending off their own world's map:
	// the queue holds pointers to them, which the purge would leave dangling for the next flush.
	flushPendingVisRemoval(gameWorld);
	flushPendingVisRemoval(mission.gameWorld);
	mechanicsPurgeDestroyedObjects();

	// Tear down any live script spotters before the world/map is reset. They hold watchedTiles into the
	// active map - clearWorldObjects/readMapTerrain zero and reallocate the per-tile watcher/sensor counts,
	// so a surviving spotter's ~SPOTTER would later underflow those counts. The snapshot's own spotters are
	// rebuilt by the "spotters" section (readSpotters) after the world is restored.
	removeSpotters();

	// Free the objects of every world the snapshot replaces, all of them before any is rebuilt,
	// and while each world still has the map its objects were placed on (readMapTerrain may reallocate it):
	// - a reference can point into another world, so no world may be resolved while another still holds
	//   pre-restore objects (they would be found, then freed).
	// - the structure counts (curCount) are global, so a rebuilt world would otherwise still count the
	//   structures of a world not yet cleared.
	// - groups are global too, so restored group ids could collide with a live off-world or limbo group.
	if (j.contains("world"))
	{
		clearWorldObjects(gameWorld);
	}
	if (j.contains("mission"))
	{
		clearWorldObjects(mission.gameWorld);
		freeAllLimboDroids();
	}

	restoreStage("terrain");
	// Main-world static terrain is restored FIRST: the world is built on it and every object /
	// fog-fire overlay references tiles. The serialized terrain is authoritative and always overwrites
	// whatever the receiver had loaded (in place when dimensions match, else reallocating), then the
	// game-authoritative map state (aux/blocking maps + continents) is rebuilt from it.
	// Empty/no-op when no map was serialized (headless self-test).
	if (j.contains("mapTerrain"))
	{
		debug(LOG_GAMESTATE_SERIAL, "restoring section: mapTerrain (main-world terrain + gateways)");
		readMapTerrain(gameWorld.map, j.at("mapTerrain"), true);
	}

	restoreStage("globals");
	// The determinism clock is applied next - its counters (object IDs + RNG) are applied
	// LAST, after reconstruction (which advances them) - see end of this function.
	if (j.contains("determinismCore"))
	{
		debug(LOG_GAMESTATE_SERIAL, "restoring section: determinismCore (clock)");
		const nlohmann::ordered_json &sec = j.at("determinismCore");
		applyDeterminismClock(sec, sec.value("version", 0u));
	}
	if (j.contains("diplomacy"))
	{
		debug(LOG_GAMESTATE_SERIAL, "restoring section: diplomacy");
		const nlohmann::ordered_json &sec = j.at("diplomacy");
		readDiplomacy(sec, sec.value("version", 0u));
	}
	if (j.contains("power"))
	{
		debug(LOG_GAMESTATE_SERIAL, "restoring section: power");
		const nlohmann::ordered_json &sec = j.at("power");
		readPower(sec, sec.value("version", 0u));
	}
	if (j.contains("research"))
	{
		debug(LOG_GAMESTATE_SERIAL, "restoring section: research");
		const nlohmann::ordered_json &sec = j.at("research");
		readResearch(sec, sec.value("version", 0u), /*replayUpgrades=*/!j.contains("upgrades"));
	}
	// Before the limits section, which sets the structure limits kept in the same upgrade tables
	RecomputedUpgrades recomputedUpgrades;
	if (j.contains("upgrades"))
	{
		debug(LOG_GAMESTATE_SERIAL, "restoring section: upgrades");
		const nlohmann::ordered_json &sec = j.at("upgrades");
		// A cold load recomputes the upgrades with the data loaded now.
		// NOTE: A restore of a document from another machine, if one is ever added (ScriptScope::LocalPlayerOnly),
		// must apply the saved tables like an in-process one (a RestoreKind of its own),
		// or the machines may disagree about upgrades set by scripts.
		recomputedUpgrades = readUpgrades(sec, sec.value("version", 0u), /*recompute=*/!inProcess);
	}
	// Per-player experience-gain multiplier. Reset to 100 at level init, so restore it here (after that
	// reset, before/independent of object building - it only affects runtime combat XP, not construction).
	if (j.contains("combatModifiers"))
	{
		debug(LOG_GAMESTATE_SERIAL, "restoring section: combatModifiers (experience gain)");
		const nlohmann::ordered_json &sec = j.at("combatModifiers");
		readCombatModifiers(sec, sec.value("version", 0u));
	}
	if (j.contains("simMisc"))
	{
		debug(LOG_GAMESTATE_SERIAL, "restoring section: simMisc");
		const nlohmann::ordered_json &sec = j.at("simMisc");
		readSimMisc(sec, sec.value("version", 0u));
	}
	// Per-player script-set story-log/UI strings (setPlayerData wzapi). Not sim-authoritative. Cleared at
	// level init, so restore it here.
	if (j.contains("scriptPlayerData"))
	{
		debug(LOG_GAMESTATE_SERIAL, "restoring section: scriptPlayerData");
		const nlohmann::ordered_json &sec = j.at("scriptPlayerData");
		readScriptPlayerData(sec, sec.value("version", 0u));
	}
	// Campaign sim state: campaignNumber + gameplay tweaks (fastExp/ps1Modifiers).
	// Cleared at level init - restore before combat.
	if (j.contains("campaign"))
	{
		debug(LOG_GAMESTATE_SERIAL, "restoring section: campaign");
		const nlohmann::ordered_json &sec = j.at("campaign");
		readCampaign(sec, sec.value("version", 0u));
	}
	if (j.contains("availability"))
	{
		debug(LOG_GAMESTATE_SERIAL, "restoring section: availability");
		const nlohmann::ordered_json &sec = j.at("availability");
		readAvailability(sec, sec.value("version", 0u));
	}
	if (j.contains("limits"))
	{
		debug(LOG_GAMESTATE_SERIAL, "restoring section: limits");
		const nlohmann::ordered_json &sec = j.at("limits");
		readLimits(sec, sec.value("version", 0u));
	}
	// Templates must be restored before production (production references templates by id).
	if (j.contains("templates"))
	{
		debug(LOG_GAMESTATE_SERIAL, "restoring section: templates");
		const nlohmann::ordered_json &sec = j.at("templates");
		readTemplates(sec, sec.value("version", 0u));
	}
	if (j.contains("production"))
	{
		debug(LOG_GAMESTATE_SERIAL, "restoring section: production");
		const nlohmann::ordered_json &sec = j.at("production");
		readProduction(sec, sec.value("version", 0u));
	}
	restoreStage("formations");
	// Movement formations, restored VERBATIM before the world sections so rebuilt droids re-attach
	// to them (slot state exact, no formationJoin). The old formations died with the droids
	// clearWorldObjects freed at the top (droid teardown calls formationLeave).
	// Any left belong to no droid (left by an in-process restore that failed between here and pass1),
	// and formationFind would hand them to the next move order made at their place.
	formationShutDown();
	g_restoredFormations.clear();
	if (j.contains("formations"))
	{
		debug(LOG_GAMESTATE_SERIAL, "restoring section: formations (verbatim, pre-world)");
		const nlohmann::ordered_json &sec = j.at("formations");
		readFormations(sec, sec.value("version", 0u));
	}
	// Empty the recycled-experience queues BEFORE any droid is rebuilt, so restored units do not consume
	// banked experience (reallyBuildDroid pops from them while the clock runs). They are repopulated from
	// the snapshot after all object restoration (see readRecycledExperience).
	clearAllRecycledExperience();
	restoreStage("worlds");
	// Construct the objects of every world (pass 1) before resolving any reference (pass 2).
	const nlohmann::ordered_json *jmainWorld = j.contains("world") ? &j.at("world") : nullptr;
	const nlohmann::ordered_json *jmission = j.contains("mission") ? &j.at("mission") : nullptr;
	const nlohmann::ordered_json *jmissionWorld = nullptr;
	const nlohmann::ordered_json *jlimbo = nullptr;
	if (jmainWorld != nullptr)
	{
		debug(LOG_GAMESTATE_SERIAL, "restoring section: world (active gameWorld objects)");
		readWorldObjectsBegin(gameWorld, *jmainWorld, jmainWorld->value("version", 0u));
	}
	if (jmission != nullptr)
	{
		debug(LOG_GAMESTATE_SERIAL, "restoring section: mission (off-world terrain + objects + limbo)");
		readMissionHeader(*jmission, jmission->value("version", 0u));
		jmissionWorld = &jmission->at("world");
		jlimbo = jmission->contains("limboDroids") ? &jmission->at("limboDroids") : nullptr;
	}
	// The objects that died in the save tick, before any live object: see the dying section
	g_ghosts.clear();
	restoreStage("dying");
	DyingRestore dying;
	if (j.contains("dying"))
	{
		debug(LOG_GAMESTATE_SERIAL, "restoring section: dying (objects that died in the save tick)");
		const nlohmann::ordered_json &sec = j.at("dying");
		readDyingPass1(sec, sec.value("version", 0u), dying);
	}
	restoreStage("pass1");
	DroidListRestore mainDroids, missionDroids, limboDroids;
	if (jmainWorld != nullptr)
	{
		readWorldObjectsPass1(gameWorld, *jmainWorld, mainDroids);
	}
	if (jmissionWorld != nullptr)
	{
		readWorldObjectsPass1(mission.gameWorld, *jmissionWorld, missionDroids);
	}
	if (jlimbo != nullptr)
	{
		// Limbo droids are off the active map (onMission), so the active gameWorld supplies only the build context.
		readDroidListPass1(gameWorld, apsLimboDroids, *jlimbo, limboDroids);
	}
	restoreStage("pass2");
	if (jmainWorld != nullptr)
	{
		readWorldObjectsPass2(gameWorld, *jmainWorld, mainDroids);
	}
	if (jmissionWorld != nullptr)
	{
		readWorldObjectsPass2(mission.gameWorld, *jmissionWorld, missionDroids);
		// Undo the foundation-flattening the object build path applied to the off-world terrain
		// (see restampTerrainHeights). The saved terrain is authoritative.
		if (jmission->contains("mapTerrain"))
		{
			restampTerrainHeights(mission.gameWorld.map, jmission->at("mapTerrain"));
		}
		restampFeaturePositions(mission.gameWorld, *jmissionWorld);
	}
	if (jlimbo != nullptr)
	{
		readDroidListPass2(*jlimbo, limboDroids);
	}
	readDyingPass2(dying);
	restoreStage("post");
	// factoryNumFlag is a single global reflecting the ACTIVE world's factory/repair assembly slots.
	// readWorldObjectsPass1 rebuilds it per world (resetFactoryNumFlag clears ALL players then refills from the
	// one world it is passed), so the last pass - the mission world, empty in skirmish - would otherwise
	// leave it bound to the wrong (or empty) world. Rebind it to the active gameWorld now that both are
	// restored, else a factory built post-restore reuses a colliding factoryInc.
	resetFactoryNumFlag(gameWorld.objects);
	// All droid restoration (active world + off-world + limbo) is done: verify every restored
	// formation's members re-attached, fail-soft on violations, and drop the attach stash.
	debug(LOG_GAMESTATE_SERIAL, "post-pass: finalizeRestoredFormations");
	finalizeRestoredFormations();
	// Adjust the restored objects to the recomputed upgrades (before the coverage below)
	if (recomputedUpgrades.changed || recomputedUpgrades.withoutBase)
	{
		debug(LOG_GAMESTATE_SERIAL, "post-pass: adjustObjectsToRecomputedUpgrades");
		adjustObjectsToRecomputedUpgrades(recomputedUpgrades);
	}
	// Undo the foundation-flattening the object build path applied to the main-world terrain
	// (see restampTerrainHeights). Done after all world/mission object restoration so no later
	// structure build can re-perturb the authoritative saved terrain.
	if (j.contains("mapTerrain"))
	{
		debug(LOG_GAMESTATE_SERIAL, "post-pass: restampTerrainHeights (main world)");
		restampTerrainHeights(gameWorld.map, j.at("mapTerrain"));
	}
	if (j.contains("world"))
	{
		restampFeaturePositions(gameWorld, j.at("world"));
	}
	// Tile coverage (watched tiles and the per-tile watcher/sensor/jammer counts) is not saved.
	// The live game keeps it equal to a recompute from the current state at the end of every tick
	// (see visTilesUpdate), so recompute it now that every input is restored (terrain, positions and heights,
	// move status, structure status and models, range upgrades).
	// This replaces what the objects computed while they were built, and drops the terrain changes the rebuild
	// recorded. Changes pending in a save taken between ticks are applied now, not at the start of the next tick.
	debug(LOG_GAMESTATE_SERIAL, "post-pass: recompute tile coverage");
	recomputeRestoredCoverage(gameWorld);
	recomputeRestoredCoverage(mission.gameWorld);
	// Re-apply the power request queues now that all structures exist: structure (re)building during
	// the world restore mutates the per-player queue (delPowerRequest/requestPowerFor), so it must be
	// stamped from the snapshot after reconstruction rather than inside readPower (see reapplyPowerQueue).
	if (j.contains("power"))
	{
		debug(LOG_GAMESTATE_SERIAL, "post-pass: reapplyPowerQueue");
		reapplyPowerQueue(j.at("power"));
	}
	// Restore the in-flight path results for droids reconstructed mid-route (MOVEWAITROUTE).
	// Replay the serialized PATHRESULT directly into the fpath result table so the droid consumes it on
	// its first resumed tick - exact and order-/context-independent (see writePendingRoutes). Runs
	// after world reconstruction (the droids must exist).
	// Any MOVEWAITROUTE droid not covered (the invariant-violation skip) falls back to re-derivation,
	// which needs the full map + aux maps + restored gameTime, all available here.
	debug(LOG_GAMESTATE_SERIAL, "post-pass: pendingRoutes (restore in-flight path results)");
	std::unordered_set<uint32_t> coveredRoutes;
	if (j.contains("pendingRoutes"))
	{
		const nlohmann::ordered_json &sec = j.at("pendingRoutes");
		coveredRoutes = readPendingRoutes(sec, sec.value("version", 0u));
	}
	resubmitUncoveredRoutes(coveredRoutes);
	restoreStage("sections");
	// Projectiles reference world objects, so restore them after the world sections.
	if (j.contains("projectiles"))
	{
		debug(LOG_GAMESTATE_SERIAL, "restoring section: projectiles");
		const nlohmann::ordered_json &sec = j.at("projectiles");
		// Expected-damage accumulators come from the world section from version 2 on
		const bool worldHasExpectedDamage = j.contains("world") && j.at("world").value("version", 0u) >= 2;
		readProjectiles(sec, sec.value("version", 0u), !worldHasExpectedDamage);
	}
	// Spotters watch active-map tiles: restore them after the world is built (tile watcher/sensor counts
	// zeroed by teardown, re-added by object rebuild) so their contribution lands on the correct baseline,
	// and before the determinism counters are re-applied last (each spotter's ctor bumps the object-ID
	// counter, which the counters-last restore corrects).
	if (j.contains("spotters"))
	{
		debug(LOG_GAMESTATE_SERIAL, "restoring section: spotters");
		const nlohmann::ordered_json &sec = j.at("spotters");
		readSpotters(sec, sec.value("version", 0u));
	}
	// Messages re-link to objects (proximity-object refs) and to VIEWDATA (by name). Objects exist by
	// now, but the level's message VIEWDATA is loaded from later-index data files that the disk cold-load
	// has not processed yet at this point - so that path defers messages (deferMessages) and replays them
	// via applyGameStateMessages() once level data has finished loading.
	if (!deferMessages && j.contains("messages"))
	{
		debug(LOG_GAMESTATE_SERIAL, "restoring section: messages");
		const nlohmann::ordered_json &sec = j.at("messages");
		readMessages(sec, sec.value("version", 0u));
	}
	// The scripts' objectives (none in documents from before they existed)
	debug(LOG_GAMESTATE_SERIAL, "restoring section: objectives");
	if (j.contains("objectives"))
	{
		const nlohmann::ordered_json &sec = j.at("objectives");
		if (sec.value("version", 0u) != OBJECTIVES_SECTION_VERSION)
		{
			throw StateError("unsupported objectives section version");
		}
		objectivesRead(sec);
	}
	else
	{
		objectivesRead(nlohmann::ordered_json::object());
	}
	// Renderer-only environment (sun/lighting/fog/weather). No object or terrain dependency, restored
	// after the level-data load has already re-applied tileset defaults, so this overrides them.
	if (j.contains("presentation"))
	{
		debug(LOG_GAMESTATE_SERIAL, "restoring section: presentation (sun/lighting/fog/weather)");
		const nlohmann::ordered_json &sec = j.at("presentation");
		readPresentation(sec, sec.value("version", 0u));
	}
	// Repopulate the recycled-experience queues now that ALL droid-building is done (active world,
	// off-world + limbo). Cleared earlier (pre-world) so the restored units took nothing from them.
	if (j.contains("recycledExperience"))
	{
		debug(LOG_GAMESTATE_SERIAL, "restoring section: recycledExperience (repopulate)");
		const nlohmann::ordered_json &sec = j.at("recycledExperience");
		readRecycledExperience(sec, sec.value("version", 0u));
	}
	// Fire-support designators reference commander droids, so restore them after the world.
	if (j.contains("commandDesignators"))
	{
		debug(LOG_GAMESTATE_SERIAL, "restoring section: commandDesignators");
		const nlohmann::ordered_json &sec = j.at("commandDesignators");
		readCommandDesignators(sec, sec.value("version", 0u));
	}
	// Win/lose flags + mission/score stats. Restored AFTER all object building: reallyBuildDroid /
	// buildStructure call scoreUpdateVar(WD_UNITS_BUILT / WD_STR_BUILT), bumping missionData as the world
	// is reconstructed, so the saved tally must overwrite those bumps (not be applied before them).
	if (j.contains("scores"))
	{
		debug(LOG_GAMESTATE_SERIAL, "restoring section: scores");
		const nlohmann::ordered_json &sec = j.at("scores");
		readScores(sec, sec.value("version", 0u), scriptScope);
	}
	restoreStage("scripting");
	// An in-process restore loads the scripts again first, so they restart from their source as on a cold load.
	// State outside their saved globals (let/const, closures, globals the snapshot doesn't have, groupSizes)
	// can't survive from the abandoned timeline.
	if (inProcess && scriptsAreReady())
	{
		if (!reloadScriptInstances())
		{
			throw StateError("a script could not be loaded again");
		}
	}
	// Scripting state (groups/timers reference object ids) is restored after objects exist.
	if (j.contains("scripting"))
	{
		debug(LOG_GAMESTATE_SERIAL, "restoring section: scripting");
		const nlohmann::ordered_json &sec = j.at("scripting");
		readScripting(sec, sec.value("version", 0u), scriptScope, true, /*strict=*/inProcess);
	}
	// The reticule buttons' callbacks called functions of the script instances that were just replaced:
	// find them in the new ones
	if (inProcess)
	{
		resolveReticuleCallbacks([](const ReticuleCallbackRef &ref) {
			return scriptNamedCallback(ref.player, ref.scriptName, ref.function);
		});
	}
	restoreStage("derived");
	// Rebuild derived state (spatial grid, counts) for the active world, once.
	debug(LOG_GAMESTATE_SERIAL, "post-pass: rebuildDerivedState");
	rebuildDerivedState();

	// Restore the SKIRMISH danger overlay. Must run AFTER readMapTerrain (which reallocates+zeroes the
	// aux/block maps) and after the structures are placed (so the masked merge preserves their rebuilt
	// per-player blocking bits). The worker is still stopped here (see the teardown at the top); the next
	// mapInit restarts it snapshot-aware, preserving this content. No-op for campaign / when absent.
	if (j.contains("dangerMaps"))
	{
		debug(LOG_GAMESTATE_SERIAL, "post-pass: dangerMaps (SKIRMISH threat/danger overlay)");
		const nlohmann::ordered_json &sec = j.at("dangerMaps");
		readDangerMaps(gameWorld, sec, sec.value("version", 0u));
	}

	restoreStage("counters");
	// Apply the determinism counters (object-ID allocators + RNG state) LAST: object
	// reconstruction advances synchObjID (module building) and may consume gameRand, so the
	// authoritative post-snapshot values must overwrite whatever reconstruction left behind.
	if (j.contains("determinismCore"))
	{
		debug(LOG_GAMESTATE_SERIAL, "restoring section: determinismCore (counters: objIDs + RNG)");
		const nlohmann::ordered_json &sec = j.at("determinismCore");
		applyDeterminismCounters(sec, sec.value("version", 0u));
	}
	g_ghosts.clear();
	if (g_unresolvedObjRefs != 0)
	{
		debug(LOG_INFO, "GameState restore: %u object reference(s) did not resolve and were restored as null", g_unresolvedObjRefs);
	}
	// Strict for an in-process restore: a snapshot taken by this game restores exactly,
	// so anything the readers had to repair (which a cold load of a crafted or older save may need) is a bug,
	// and the restored game may diverge
	if (inProcess && (g_unresolvedObjRefs != 0 || g_mistypedObjRefs != 0 || g_formationRepairs != 0))
	{
		throw StateError("in-process restore repaired the snapshot: " + std::to_string(g_unresolvedObjRefs) + " unresolved and "
		                 + std::to_string(g_mistypedObjRefs) + " mistyped object reference(s), " + std::to_string(g_formationRepairs)
		                 + " formation repair(s)");
	}
	restoreStage("done");
	debug(LOG_GAMESTATE_SERIAL, "gameStateFromJson complete");
}

uint32_t gameStateLastRestoreUnresolvedReferences()
{
	return g_unresolvedObjRefs;
}

std::string serializeGameState(ScriptScope scriptScope)
{
	// Compact dump - ordered_json keeps insertion order, and every writer inserts in a fixed order, so
	// output is deterministic/byte-stable (and a JS object's property order round-trips).
	return gameStateToJson(scriptScope).dump();
}

// Hard cap on JSON nesting depth accepted at the ingress parse. nlohmann's parser and DOM destructor are
// both iterative, so a deep document does not overflow while parsing or being freed - but the downstream
// JSON->JS-VM converter recurses one native frame per level, so bounding depth here (at the single choke
// point) covers the whole document, including nested sections, in one place.
static constexpr int GAMESTATE_MAX_JSON_DEPTH = 128;

nlohmann::ordered_json parseJsonBounded(const char *begin, const char *end)
{
	if (!jsonNestingWithinLimit(begin, end, GAMESTATE_MAX_JSON_DEPTH))
	{
		throw StateError("JSON nesting depth exceeds maximum allowed");
	}
	return parseOrderedJson(begin, end);
}

void deserializeGameState(const std::string &jsonText, RestoreKind kind, ScriptScope scriptScope)
{
	g_restoreStage = nullptr;
	nlohmann::ordered_json j;
	try
	{
		j = parseJsonBounded(jsonText.data(), jsonText.data() + jsonText.size());
	}
	catch (const nlohmann::ordered_json::exception &e)
	{
		throw StateError(std::string("failed to parse GameState JSON: ") + e.what());
	}

	try
	{
		gameStateFromJson(j, kind, scriptScope, false);
	}
	catch (const StateError &)
	{
		throw;
	}
	catch (const nlohmann::ordered_json::exception &e)
	{
		throw StateError(std::string("invalid GameState JSON structure: ") + e.what());
	}
}

// MARK: - In-game write-path check (non-destructive)
//
// Serializes the current live match (real objects) and re-parses it, reporting size
// and object counts. Safe to run any time: it does NOT mutate the game. Validates that
// serializing real droids/structures/features neither crashes nor produces invalid JSON.
// (The full destructive round-trip / per-tick CRC harness needs all object types
// serialized first, otherwise restoring would drop the not-yet-serialized types.)
void runGameStateLiveWriteCheck()
{
	std::string msg;
	try
	{
		const std::string buf = serializeGameState();
		const nlohmann::ordered_json j = nlohmann::ordered_json::parse(buf);
		const size_t nf = j.at("world").at("features").size();
		const size_t ns = j.at("world").at("structures").size();
		const size_t nd = j.at("world").at("droids").size();
		char tmp[256];
		snprintf(tmp, sizeof(tmp), "GameState write OK: %zu bytes (%zu features, %zu structures, %zu droids)",
		         buf.size(), nf, ns, nd);
		msg = tmp;
	}
	catch (const std::exception &e)
	{
		msg = std::string("GameState write FAILED: ") + e.what();
	}
	CONPRINTF("%s", msg.c_str());
}

// MARK: - In-game round-trip harness (reconstruct fidelity on real data)
//
// Serialize the live match -> clear+reconstruct the whole world from it -> re-serialize,
// and require the two snapshots to be byte-identical. This exercises the full reconstruct
// path on real objects, catching missing/incorrect fields and reconstruction that perturbs
// the determinism core.
//
// DESTRUCTIVE (replaces live objects) - intended for headless autogame & other dev/testing.

static uint32_t g_roundTripTestTick = 0;

void gamestateSetRoundTripTestTick(uint32_t tick)
{
	g_roundTripTestTick = tick;
}

bool runGameStateRoundTripTest()
{
	std::string buf1, buf2;
	try
	{
		// The savegame form, as this is a cold load (which needs the remainder only savegames hold)
		buf1 = gameStateToJson(ScriptScope::AllInstances, /*forSavegame=*/true).dump();
		deserializeGameState(buf1, RestoreKind::ColdLoad);
		// Mirror ALL of what the real restore paths do after reconstruction (cold-load in init.cpp, etc):
		// discard the syncDebug accumulated while REBUILDING the world, re-seed the accumulator with the
		// CRC captured at save time (stashed by readDeterminismCore's setResumeSyncDebugCrc), and floor
		// the sync-CRC check at the resume tick.
		// Without the first two the round-trip would re-serialize the reconstruction-shifted CRC (a
		// harness-only artifact). Without the floor, the reset log would make the resume-tick GAME_GAME_TIME
		// checks spuriously flag a desync.
		resetSyncDebug();
		applyResumeSyncDebugCrc();
		setSyncCheckFloorTime(gameTime);
		buf2 = gameStateToJson(ScriptScope::AllInstances, /*forSavegame=*/true).dump();
	}
	catch (const std::exception &e)
	{
		CONPRINTF("GameState round-trip FAILED (exception): %s", e.what());
		debug(LOG_ERROR, "GameState round-trip exception: %s", e.what());
		return false;
	}

	if (buf1 == buf2)
	{
		CONPRINTF("GameState round-trip OK @ gameTime %u (%zu bytes reconstruct identically)", gameTime, buf1.size());
		return true;
	}

	size_t i = 0;
	const size_t minLen = std::min(buf1.size(), buf2.size());
	while (i < minLen && buf1[i] == buf2[i]) { ++i; }

	// Identify the object at the mismatch: the nearest preceding "id":<n> in each buffer. If these
	// differ, the lists are out of order / different length (a reorder or add/drop); if they match,
	// it's a field of the same object. Differing buffer sizes => an object was added or dropped.
	auto precedingId = [](const std::string &buf, size_t pos) -> long {
		const std::string key = "\"id\":";
		const size_t p = buf.rfind(key, pos);
		return (p == std::string::npos) ? -1 : strtol(buf.c_str() + p + key.size(), nullptr, 10);
	};
	const long id1 = precedingId(buf1, i);
	const long id2 = precedingId(buf2, i);

	CONPRINTF("GameState round-trip MISMATCH at byte %zu (sizes %zu vs %zu; ids %ld vs %ld)", i, buf1.size(), buf2.size(), id1, id2);
	const size_t start = (i > 200) ? i - 200 : 0;
	debug(LOG_ERROR, "GameState round-trip mismatch near byte %zu (buf sizes %zu vs %zu; nearest preceding \"id\": expected %ld, got %ld):\n  expected: ...%s...\n  got:      ...%s...",
	      i, buf1.size(), buf2.size(), id1, id2, buf1.substr(start, 400).c_str(), buf2.substr(start, 400).c_str());
	return false;
}

// Called once per game tick - when the configured target tick is reached, runs the
// round-trip test and exits the process with a status code (for headless CI use).
void gamestateMaybeRunRoundTripTest()
{
	if (g_roundTripTestTick == 0 || gameTime < g_roundTripTestTick)
	{
		return;
	}
	g_roundTripTestTick = 0; // run exactly once
	const bool ok = runGameStateRoundTripTest();
	debug(LOG_INFO, "GameState round-trip test %s; exiting.", ok ? "PASSED" : "FAILED");
	wzQuit(ok ? EXIT_SUCCESS : EXIT_FAILURE);
}

// MARK: - Self-test (determinism harness scaffold)

bool runGameStateSelfTest()
{
	bool ok = true;
	const auto check = [&ok](bool cond, const char *msg)
	{
		if (!cond)
		{
			fprintf(stderr, "[gamestate-selftest] FAIL: %s\n", msg);
			ok = false;
		}
	};

	// Arrange: drive the determinism core into a known, non-default configuration.
	gameSRand(0xDEADBEEFu);
	for (int i = 0; i < 1000; ++i)
	{
		(void)gameRandU32(); // advance well past a generate() boundary (624 words)
	}
	setObjectIdState(ObjectIdState{ 0x11112222u, 0x33334444u });
	setGameTime(123456u);

	// Known diplomacy + power state (these sections are flat, so we can verify restore directly).
	alliances[0][1] = ALLIANCE_FORMED;
	alliancebits[0] = 0x2;
	satuplinkbits = 0x5;
	PlayerPowerState refPow{};
	refPow.currentPower = 123456789LL;
	refPow.maxStorage = 999999999LL;
	refPow.extractedPower = 42LL;
	refPow.wastedPower = 7LL;
	refPow.powerGeneratedLastUpdate = 13LL;
	refPow.powerModifier = 137;
	setPlayerPowerState(0, refPow);

	// Known limits (flat per-player caps).
	setMaxDroids(0, 4242);
	setMaxCommanders(0, 17);
	setMaxConstructors(0, 99);

	// Known production layout: two empty factory slots (entries are checked separately below).
	asProductionRun[0].clear();
	asProductionRun[0].resize(2);

	// Known mission timer: a paused countdown holding 4242 ticks.
	mission.timerMode = TIMER_PAUSE;
	mission.time = 4242;
	mission.startTime = 100u;

	// Capture the reference RNG state, and the exact sequence that must follow it.
	const GameRandomState refRng = getGameRandomState();
	constexpr int kDraws = 32;
	std::vector<uint32_t> refSeq;
	refSeq.reserve(kDraws);
	for (int i = 0; i < kDraws; ++i)
	{
		refSeq.push_back(gameRandU32());
	}

	// Re-establish the reference point and snapshot from there.
	setGameRandomState(refRng);
	const std::string buf1 = serializeGameState();

	// Act: perturb every piece of live core state, then restore from the snapshot.
	gameSRand(0x01234567u);
	for (int i = 0; i < 50; ++i)
	{
		(void)gameRandU32();
	}
	setObjectIdState(ObjectIdState{ 0u, 0u });
	setGameTime(999u);
	alliances[0][1] = ALLIANCE_BROKEN;
	alliancebits[0] = 0xFF;
	satuplinkbits = 0xAA;
	setPlayerPowerState(0, PlayerPowerState{});
	setMaxDroids(0, 1);
	setMaxCommanders(0, 1);
	setMaxConstructors(0, 1);
	asProductionRun[0].clear();
	mission.timerMode = TIMER_NONE;
	mission.time = -1;
	mission.startTime = 0u;

	try
	{
		deserializeGameState(buf1, RestoreKind::ColdLoad);
	}
	catch (const StateError &e)
	{
		check(false, e.what());
		return ok;
	}

	// Assert: scalar state restored exactly.
	check(gameTime == 123456u, "gameTime not restored");
	const ObjectIdState ids = getObjectIdState();
	check(ids.synchObjID == 0x11112222u, "synchObjID not restored");
	check(ids.unsynchObjID == 0x33334444u, "unsynchObjID not restored");
	check(gameRand_GetSeed() == 0xDEADBEEFu, "RNG seed not restored");

	// Assert: diplomacy restored.
	check(alliances[0][1] == ALLIANCE_FORMED, "alliances not restored");
	check(alliancebits[0] == 0x2, "allianceBits not restored");
	check(satuplinkbits == 0x5, "satUplinkBits not restored");

	// Assert: power restored.
	const PlayerPowerState gotPow = getPlayerPowerState(0);
	check(gotPow.currentPower == 123456789LL, "power.currentPower not restored");
	check(gotPow.maxStorage == 999999999LL, "power.maxStorage not restored");
	check(gotPow.extractedPower == 42LL, "power.extractedPower not restored");
	check(gotPow.wastedPower == 7LL, "power.wastedPower not restored");
	check(gotPow.powerGeneratedLastUpdate == 13LL, "power.powerGeneratedLastUpdate not restored");
	check(gotPow.powerModifier == 137, "power.powerModifier not restored");

	// Assert: limits restored.
	check(getMaxDroids(0) == 4242, "limits.maxDroids not restored");
	check(getMaxCommanders(0) == 17, "limits.maxCommanders not restored");
	check(getMaxConstructors(0) == 99, "limits.maxConstructors not restored");

	// Assert: mission timer restored.
	check(mission.timerMode == TIMER_PAUSE, "mission.timerMode not restored");
	check(mission.time == 4242, "mission.time not restored");
	check(mission.startTime == 100u, "mission.startTime not restored");

	// Assert: production layout restored.
	check(asProductionRun[0].size() == 2 && asProductionRun[0][1].empty(), "production run structure not restored");

	// Assert: the restored RNG produces the exact same sequence as the reference.
	bool seqMatch = true;
	for (int i = 0; i < kDraws; ++i)
	{
		if (gameRandU32() != refSeq[i])
		{
			seqMatch = false;
			break;
		}
	}
	check(seqMatch, "RNG sequence diverged after restore");

	// Assert: byte-stability. Same live state must serialize identically...
	setGameRandomState(refRng);
	const std::string buf2 = serializeGameState();
	check(buf1 == buf2, "byte-stability: re-serialized JSON differs");

	// ...and a deserialize -> serialize round-trip must reproduce the snapshot byte-for-byte.
	try
	{
		deserializeGameState(buf1, RestoreKind::ColdLoad);
	}
	catch (const StateError &e)
	{
		check(false, e.what());
		return ok;
	}
	const std::string buf3 = serializeGameState();
	check(buf1 == buf3, "round-trip: deserialize->serialize JSON differs");

	// --- Assert: production section round-trip with a template ---
	// The production section only stores and resolves template IDs, so a stats-free template is enough.
	{
		bool templatesEmpty = true;
		enumerateTemplates(0, [&templatesEmpty](DROID_TEMPLATE *) { templatesEmpty = false; return false; });
		check(templatesEmpty, "production round-trip expects no templates for player 0");
		constexpr uint32_t kTemplateId = 0x7FFF0001u;
		auto psNew = std::make_unique<DROID_TEMPLATE>();
		psNew->multiPlayerID = kTemplateId;
		DROID_TEMPLATE *psTempl = addTemplate(0, std::move(psNew));
		const std::vector<ProductionRun> savedRuns = asProductionRun[0];
		asProductionRun[0].clear();
		asProductionRun[0].resize(2);
		ProductionRunEntry e;
		e.quantity = 5;
		e.built = 2;
		e.psTemplate = psTempl;
		asProductionRun[0][1].push_back(e);
		e.quantity = 3;
		e.built = 0;
		e.psTemplate = nullptr;
		asProductionRun[0][1].push_back(e);
		nlohmann::ordered_json jp = writeProduction();
		const nlohmann::ordered_json &jrun = jp["runs"][0][1];
		check(jrun.size() == 2 && jrun[0].value("templateId", 0u) == kTemplateId && jrun[1].value("templateId", 1u) == 0u, "production entries not written with their template IDs");
		nlohmann::ordered_json unknown = jrun[0];
		unknown["templateId"] = kTemplateId + 1;
		jp["runs"][0][1].push_back(unknown);
		asProductionRun[0].clear();
		try
		{
			readProduction(jp, jp.value("version", 0u));
			if (asProductionRun[0].size() == 2 && asProductionRun[0][1].size() == 1)
			{
				const ProductionRunEntry &r = asProductionRun[0][1][0];
				check(r.quantity == 5, "production quantity not restored");
				check(r.built == 2, "production built not restored");
				check(r.psTemplate == psTempl, "production template not resolved");
			}
			else
			{
				check(false, "production entries not restored (or entries without a known template kept)");
			}
		}
		catch (const std::exception &ex)
		{
			check(false, ex.what());
		}
		asProductionRun[0] = savedRuns;
		if (templatesEmpty)
		{
			clearTemplates(0);
		}
	}

	// --- Assert: map terrain write/read round-trip on a synthetic map ---
	// The rest of the self-test runs with no map loaded, so writeMapTerrain/readMapTerrain (and the
	// "height" geometry vs per-tile-array key separation) are otherwise never exercised headlessly.
	{
		WorldMapState tm;
		tm.tiles = std::make_unique<MAPTILE[]>(16);
		tm.width = 4;
		tm.height = 4;
		tm.scroll.minX = 0; tm.scroll.minY = 0; tm.scroll.maxX = 4; tm.scroll.maxY = 4;
		for (size_t i = 0; i < 16; ++i)
		{
			tm.tiles[i].texture = static_cast<uint16_t>(i + 1);
			tm.tiles[i].height = static_cast<int>(100 + i);
			tm.tiles[i].waterLevel = static_cast<int>(i);
		}
		// Exercise the primaryMap path (tileset + terrainTypes). Save/restore the globals so the headless
		// self-test stays side-effect-free.
		const MAP_TILESET savedTileset = currentMapTileset;
		UBYTE savedTtypes[MAX_TILE_TEXTURES];
		std::copy(std::begin(terrainTypes), std::end(terrainTypes), savedTtypes);
		currentMapTileset = MAP_TILESET::URBAN;
		terrainTypes[6] = 3;
		const nlohmann::ordered_json tj = writeMapTerrain(tm, true);
		// Geometry "height" must stay a scalar; the per-tile heights live under "tileHeight".
		check(tj.contains("height") && tj.at("height").is_number(), "mapTerrain geometry height must be a number");
		check(tj.contains("tileHeight") && tj.at("tileHeight").is_string(), "mapTerrain per-tile heights must be a base64 string");
		check(tj.value("height", -1) == 4, "mapTerrain geometry height value wrong");
		check(tj.contains("tileset") && tj.at("tileset").is_number(), "mapTerrain tileset must be a number");
		check(tj.contains("terrainTypes") && tj.at("terrainTypes").is_string(), "mapTerrain terrainTypes must be a base64 string");
		// Perturb the globals so the read has something to restore over.
		currentMapTileset = MAP_TILESET::ARIZONA;
		terrainTypes[6] = 0;
		WorldMapState tm2;
		try
		{
			readMapTerrain(tm2, tj, true);
			check(tm2.width == 4 && tm2.height == 4, "terrain round-trip dimensions wrong");
			check(tm2.tiles != nullptr, "terrain round-trip did not allocate tiles");
			if (tm2.tiles)
			{
				check(tm2.tiles[5].texture == 6, "terrain round-trip texture wrong");
				check(tm2.tiles[5].height == 105, "terrain round-trip height wrong");
				check(tm2.tiles[5].waterLevel == 5, "terrain round-trip water wrong");
			}
			check(currentMapTileset == MAP_TILESET::URBAN, "terrain round-trip tileset wrong");
			check(terrainTypes[6] == 3, "terrain round-trip terrainTypes wrong");
			// Object reconstruction re-flattens structure foundations.
			// restampTerrainHeights must put the saved heights back.
			if (tm2.tiles)
			{
				tm2.tiles[5].height += 1;
				tm2.tiles[10].height -= 1;
				restampTerrainHeights(tm2, tj);
				check(tm2.tiles[5].height == 105 && tm2.tiles[10].height == 110, "restampTerrainHeights did not restore the saved heights");
			}
		}
		catch (const std::exception &e)
		{
			check(false, e.what());
		}
		currentMapTileset = savedTileset;
		std::copy(std::begin(savedTtypes), std::end(savedTtypes), terrainTypes);
	}

	// --- Assert: how the upgrades are restored.
	// In-process: the saved tables and bookkeeping.
	// Cold load: the replay of the completed research, plus the remainder that disk saves (forSavegame) hold.
	// No stats or research are loaded here, so the tables are empty and the replay gives nothing.
	// The research bookkeeping shows which way it went: the saved one, the remainder (all of it here), or none.
	// Self-repair is restored either way.
	{
		ResearchUpgradeBookkeeping refBook;
		refBook.numWeaponImpactClassUpgrades["CANNON"] = 3;
		refBook.numBodyClassArmourUpgrades["Light"] = 2;
		refBook.rawUpgradeChange["Cannon1Mk1"]["damage"] = 2500;
		setResearchUpgradeBookkeeping(0, refBook);
		setSelfRepairEnabled(0, true);
		const std::string before = serializeGameState();
		const std::string diskText = gameStateToJson(ScriptScope::AllInstances, /*forSavegame=*/true).dump();
		check(serializeGameState() == before, "upgrades: writing a savegame (its remainder) changed the game");
		const nlohmann::ordered_json diskDoc = nlohmann::ordered_json::parse(diskText);
		const nlohmann::ordered_json snapshotDoc = nlohmann::ordered_json::parse(before);
		check(diskDoc.at("upgrades").contains("remainder") && diskDoc.at("upgrades").contains("base"), "upgrades: a savegame must have the remainder and the base values");
		check(!snapshotDoc.at("upgrades").contains("remainder") && !snapshotDoc.at("upgrades").contains("base"), "upgrades: a snapshot must not have the remainder or the base values");

		const auto bookkeepingIs = [](const ResearchUpgradeBookkeeping &expected)
		{
			const ResearchUpgradeBookkeeping b = getResearchUpgradeBookkeeping(0);
			return b.numWeaponImpactClassUpgrades == expected.numWeaponImpactClassUpgrades
				&& b.numBodyClassArmourUpgrades == expected.numBodyClassArmourUpgrades
				&& b.numBodyClassThermalUpgrades == expected.numBodyClassThermalUpgrades
				&& b.rawUpgradeChange == expected.rawUpgradeChange;
		};
		// Loads over a perturbed state, returning false if it threw
		const auto load = [&check](const std::string &text, RestoreKind kind, const char *what)
		{
			setSelfRepairEnabled(0, false);
			ResearchUpgradeBookkeeping other;
			other.numBodyClassThermalUpgrades["Heavy"] = 9;
			setResearchUpgradeBookkeeping(0, other);
			try
			{
				deserializeGameState(text, kind);
				return true;
			}
			catch (const StateError &e)
			{
				check(false, (std::string(what) + ": " + e.what()).c_str());
				return false;
			}
		};
		if (load(before, RestoreKind::InProcess, "upgrades: in-process restore"))
		{
			check(selfRepairEnabled(0), "upgrades: in-process restore: self-repair not restored");
			check(bookkeepingIs(refBook), "upgrades: in-process restore: the saved bookkeeping was not restored");
		}
		if (load(diskText, RestoreKind::ColdLoad, "upgrades: cold load of a savegame"))
		{
			check(selfRepairEnabled(0), "upgrades: cold load of a savegame: self-repair not restored");
			check(bookkeepingIs(refBook), "upgrades: cold load of a savegame: replay + remainder is not the saved bookkeeping");
		}
		if (load(before, RestoreKind::ColdLoad, "upgrades: cold load without a remainder"))
		{
			check(selfRepairEnabled(0), "upgrades: cold load without a remainder: self-repair not restored");
			check(bookkeepingIs(ResearchUpgradeBookkeeping{}), "upgrades: cold load without a remainder: the bookkeeping is not the replay's");
		}

		const auto rejected = [](const std::string &text)
		{
			try
			{
				deserializeGameState(text, RestoreKind::ColdLoad);
			}
			catch (const StateError &)
			{
				return true;
			}
			return false;
		};
		nlohmann::ordered_json d = diskDoc;
		d["upgrades"]["version"] = UPGRADES_SECTION_VERSION + 1;
		check(rejected(d.dump()), "upgrades: a newer section version must be rejected");

		setResearchUpgradeBookkeeping(0, ResearchUpgradeBookkeeping{});
		setSelfRepairEnabled(0, false);
	}

	if (ok)
	{
		fprintf(stderr, "[gamestate-selftest] PASS (%zu-byte JSON)\n", buf1.size());
	}
	return ok;
}

} // namespace gamestate
