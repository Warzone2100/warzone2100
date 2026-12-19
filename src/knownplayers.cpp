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
/** \file
 *  knownplayers2.db (see knownplayers.h).
 */

#include "knownplayers.h"

#include "lib/framework/frame.h"
#include "lib/framework/physfs_ext.h"
#include "lib/framework/displayname.h"

#include <SQLiteCpp/SQLiteCpp.h>

#include <ctime>
#include <functional>
#include <map>
#include <memory>
#include <unordered_set>

#define KNOWNPLAYERS_DB_NAME		"knownplayers2.db"
#define KNOWNPLAYERS_OLD_DB_NAME	"knownPlayers.db"
#define KNOWNPLAYERS_MAX_NAMES		20			// names kept per identity, the most recent
#define KNOWNPLAYERS_MAX_PRUNABLE	10000		// identities with nothing else kept for them, the most recently seen

static int64_t nowSeconds()
{
	return static_cast<int64_t>(std::time(nullptr));
}

static std::string keyToText(IdentityId const &id)
{
	return base64Encode(id);
}

class KnownPlayersStore
{
public:
	// Throws on database errors
	explicit KnownPlayersStore(std::string const &path)
	{
		db = std::make_unique<SQLite::Database>(path, SQLite::OPEN_READWRITE | SQLite::OPEN_CREATE);
		db->exec("PRAGMA journal_mode=WAL");
		db->exec("PRAGMA foreign_keys=ON");
		createTables();
	}

	SQLite::Database &database() { return *db; }

	/// The id of the identity row for this ID, made if needed (without dates when \p now is empty, for an import).
	/// Throws on database errors.
	int64_t identityId(IdentityId const &id, optional<int64_t> now)
	{
		SQLite::Statement insert(*db, "INSERT OR IGNORE INTO identities(pk, first_seen, last_seen) VALUES(?1, ?2, ?2)");
		insert.bind(1, keyToText(id));
		if (now.has_value())
		{
			insert.bind(2, now.value());
		}
		insert.exec();
		return findIdentity(id).value();
	}

	optional<int64_t> findIdentity(IdentityId const &id)
	{
		SQLite::Statement query(*db, "SELECT id FROM identities WHERE pk = ?");
		query.bind(1, keyToText(id));
		if (!query.executeStep())
		{
			return nullopt;
		}
		return query.getColumn(0).getInt64();
	}

	/// Records \p name for \p identity, seen at \p now (or, when empty, imported without dates)
	void noteName(int64_t identity, std::string const &name, optional<int64_t> now)
	{
		if (now.has_value())
		{
			SQLite::Statement upsert(*db, "INSERT INTO identity_names(identity_id, name, first_seen, last_seen) VALUES(?1, ?2, ?3, ?3) "
				"ON CONFLICT(identity_id, name) DO UPDATE SET first_seen = COALESCE(first_seen, excluded.first_seen), "
				"last_seen = excluded.last_seen, times_seen = times_seen + 1");
			upsert.bind(1, identity);
			upsert.bind(2, name);
			upsert.bind(3, now.value());
			upsert.exec();
		}
		else
		{
			SQLite::Statement insert(*db, "INSERT OR IGNORE INTO identity_names(identity_id, name, times_seen) VALUES(?, ?, 0)");
			insert.bind(1, identity);
			insert.bind(2, name);
			insert.exec();
		}
		SQLite::Statement prune(*db, "DELETE FROM identity_names WHERE identity_id = ?1 AND name NOT IN "
			"(SELECT name FROM identity_names WHERE identity_id = ?1 ORDER BY last_seen DESC LIMIT ?2)");
		prune.bind(1, identity);
		prune.bind(2, KNOWNPLAYERS_MAX_NAMES);
		prune.exec();
	}

	/// Records the old IDs \p identity continues, unless another ID was seen continuing them first
	void noteLinks(int64_t identity, Identity const &continuing, int64_t now)
	{
		for (auto const &oldId : continuing.previousIds())
		{
			if (!identityCanContinue(continuing, oldId))
			{
				continue;
			}
			SQLite::Statement link(*db, "INSERT OR IGNORE INTO identity_links(old_identity_id, new_identity_id, first_seen) VALUES(?, ?, ?)");
			link.bind(1, identityId(oldId, now));
			link.bind(2, identity);
			link.bind(3, now);
			link.exec();
		}
	}

private:
	void createTables()
	{
		SQLite::Transaction transaction(*db);
		int version = db->execAndGet("PRAGMA user_version").getInt();
		switch (version)
		{
			case 0:
				db->exec("CREATE TABLE meta (key TEXT PRIMARY KEY, value TEXT) WITHOUT ROWID");
				// (first_seen and last_seen are NULL for what knownPlayers.db had, until it's seen again)
				db->exec("CREATE TABLE identities (id INTEGER PRIMARY KEY, pk TEXT NOT NULL UNIQUE, "
					"first_seen INTEGER, last_seen INTEGER, times_met INTEGER NOT NULL DEFAULT 0)");
				db->exec("CREATE TABLE identity_names (identity_id INTEGER NOT NULL REFERENCES identities(id) ON DELETE CASCADE, "
					"name TEXT NOT NULL, first_seen INTEGER, last_seen INTEGER, times_seen INTEGER NOT NULL DEFAULT 1, "
					"PRIMARY KEY (identity_id, name)) WITHOUT ROWID");
				db->exec("CREATE INDEX idx_identity_names_name ON identity_names (name)");
				db->exec("CREATE TABLE name_bindings (name TEXT PRIMARY KEY, "
					"identity_id INTEGER NOT NULL REFERENCES identities(id) ON DELETE CASCADE) WITHOUT ROWID");
				db->exec("CREATE INDEX idx_name_bindings_identity ON name_bindings (identity_id)");
				db->exec("CREATE TABLE identity_links (old_identity_id INTEGER PRIMARY KEY REFERENCES identities(id) ON DELETE CASCADE, "
					"new_identity_id INTEGER NOT NULL REFERENCES identities(id) ON DELETE CASCADE, first_seen INTEGER NOT NULL)");
				db->exec("CREATE INDEX idx_identity_links_new ON identity_links (new_identity_id)");
				db->exec("CREATE TABLE identity_marks (identity_id INTEGER NOT NULL REFERENCES identities(id) ON DELETE CASCADE, "
					"mark_version INTEGER NOT NULL, output BLOB NOT NULL, "
					"PRIMARY KEY (identity_id, mark_version)) WITHOUT ROWID");
				db->exec("CREATE TABLE identity_options (identity_id INTEGER PRIMARY KEY REFERENCES identities(id) ON DELETE CASCADE, "
					"muted INTEGER NOT NULL DEFAULT 0, banned INTEGER NOT NULL DEFAULT 0)");
				db->exec("CREATE TABLE games (id INTEGER PRIMARY KEY, started_at INTEGER NOT NULL, ended_at INTEGER, "
					"map_name TEXT, map_hash TEXT, me INTEGER REFERENCES identities(id), my_team INTEGER, "
					"blind INTEGER NOT NULL DEFAULT 0, saw_end INTEGER NOT NULL DEFAULT 0)");
				db->exec("CREATE TABLE game_players (game_id INTEGER NOT NULL REFERENCES games(id) ON DELETE CASCADE, "
					"slot INTEGER NOT NULL, identity_id INTEGER REFERENCES identities(id), verified_by INTEGER NOT NULL DEFAULT 0, "
					"name TEXT NOT NULL, team INTEGER, result INTEGER, left_at INTEGER, PRIMARY KEY (game_id, slot)) WITHOUT ROWID");
				db->exec("CREATE INDEX idx_game_players_identity ON game_players (identity_id)");
				db->exec("PRAGMA user_version = 1");
				// fall-through
			case 1:
				db->exec("ALTER TABLE identity_options ADD COLUMN alias TEXT");
				db->exec("ALTER TABLE identity_options ADD COLUMN note TEXT");
				db->exec("ALTER TABLE identity_options ADD COLUMN note_updated INTEGER");
				db->exec("PRAGMA user_version = 2");
				// fall-through
			case 2:
				db->exec("ALTER TABLE games ADD COLUMN replay_sha256 TEXT");
				db->exec("CREATE INDEX idx_games_replay ON games (replay_sha256)");
				db->exec("PRAGMA user_version = 3");
				// fall-through
			default:
				break;
		}
		transaction.commit();
	}

private:
	std::unique_ptr<SQLite::Database> db;
};

static std::unique_ptr<KnownPlayersStore> store;
static std::unordered_set<std::string> metThisMeeting;

// knownPlayers.db saved times as system_clock ticks, whose length depends on the platform (ns, 100 ns or us).
// Divides back to seconds, which holds until 2286.
static int64_t oldTimeToSeconds(int64_t value)
{
	while (value > 10000000000LL)
	{
		value /= 10;
	}
	return value;
}

static void importOldDatabase(KnownPlayersStore &s, std::string const &oldPath)
{
	SQLite::Database &db = s.database();
	SQLite::Transaction transaction(db);
	std::string result = "none";
	if (PHYSFS_exists(KNOWNPLAYERS_OLD_DB_NAME))
	{
		try {
			SQLite::Database old(oldPath, SQLite::OPEN_READONLY);
			size_t bindings = 0, options = 0;
			// (the old database's keys are old IDs: Ed25519 public keys. It kept no dates, so these have none.)
			auto validKey = [](std::string const &text) -> optional<IdentityId> {
				IdentityId key = base64Decode(text);
				EcKey check;
				if (key.empty() || !check.fromBytes(key, EcKey::Public))
				{
					return nullopt;
				}
				return key;
			};
			if (old.tableExists("known_players"))
			{
				SQLite::Statement rows(old, "SELECT name, pk FROM known_players");
				SQLite::Statement bind(db, "INSERT OR IGNORE INTO name_bindings(name, identity_id) VALUES(?, ?)");
				while (rows.executeStep())
				{
					std::string name = rows.getColumn(0).getString();
					auto key = validKey(rows.getColumn(1).getString());
					if (name.empty() || !key.has_value())
					{
						continue;
					}
					int64_t id = s.identityId(key.value(), nullopt);
					s.noteName(id, name, nullopt);
					bind.bind(1, name);
					bind.bind(2, id);
					bind.exec();
					bind.reset();
					++bindings;
				}
			}
			if (old.tableExists("player_options"))
			{
				// one row per key: a mute or ban stays on if any of the key's rows had one, at the latest time
				SQLite::Statement rows(old, "SELECT pk, name, muted, banned FROM player_options");
				SQLite::Statement upsert(db, "INSERT INTO identity_options(identity_id, muted, banned) VALUES(?, ?, ?) "
					"ON CONFLICT(identity_id) DO UPDATE SET muted = MAX(muted, excluded.muted), banned = MAX(banned, excluded.banned)");
				while (rows.executeStep())
				{
					auto key = validKey(rows.getColumn(0).getString());
					if (!key.has_value())
					{
						continue;
					}
					int64_t id = s.identityId(key.value(), nullopt);
					std::string name = rows.getColumn(1).getString();
					if (!name.empty())
					{
						s.noteName(id, name, nullopt);
					}
					int64_t muted = rows.getColumn(2).isNull() ? 0 : rows.getColumn(2).getInt64();
					int64_t banned = rows.getColumn(3).isNull() ? 0 : rows.getColumn(3).getInt64();
					upsert.bind(1, id);
					upsert.bind(2, muted > 0 ? oldTimeToSeconds(muted) : 0);
					upsert.bind(3, banned > 0 ? oldTimeToSeconds(banned) : 0);
					upsert.exec();
					upsert.reset();
					++options;
				}
			}
			result = astringf("%zu names, %zu option rows", bindings, options);
			debug(LOG_INFO, "Imported %s from %s", result.c_str(), KNOWNPLAYERS_OLD_DB_NAME);
		}
		catch (std::exception const &e) {
			debug(LOG_ERROR, "Couldn't import %s: %s", KNOWNPLAYERS_OLD_DB_NAME, e.what());
			result = "failed";
		}
	}
	SQLite::Statement meta(db, "INSERT OR REPLACE INTO meta(key, value) VALUES('imported_knownPlayers_db', ?)");
	meta.bind(1, astringf("%lld: %s", static_cast<long long>(nowSeconds()), result.c_str()));
	meta.exec();
	transaction.commit();
}

/// Deletes the identities with nothing kept for them, past the KNOWNPLAYERS_MAX_PRUNABLE most recently seen.
/// Those knownPlayers.db brought, with no dates, go first. An old ID stays while its first-seen link does.
static void pruneForgotten(KnownPlayersStore &s)
{
	SQLite::Statement prune(s.database(), "DELETE FROM identities WHERE id IN (SELECT id FROM identities "
		"WHERE id NOT IN (SELECT identity_id FROM identity_options WHERE muted > 0 OR banned > 0 OR alias IS NOT NULL OR note IS NOT NULL) "
		"AND id NOT IN (SELECT identity_id FROM game_players WHERE identity_id IS NOT NULL) "
		"AND id NOT IN (SELECT me FROM games WHERE me IS NOT NULL) "
		"AND id NOT IN (SELECT old_identity_id FROM identity_links) "
		"ORDER BY last_seen DESC, id DESC LIMIT -1 OFFSET ?)");
	prune.bind(1, KNOWNPLAYERS_MAX_PRUNABLE);
	int removed = prune.exec();
	if (removed > 0)
	{
		debug(LOG_INFO, "Forgot the %d least recently seen players", removed);
	}
}

void initKnownPlayers()
{
	if (store)
	{
		return;
	}
	const char *pWriteDir = PHYSFS_getWriteDir();
	ASSERT_OR_RETURN(, pWriteDir, "PHYSFS_getWriteDir returned null");
	std::string path = std::string(pWriteDir) + "/" KNOWNPLAYERS_DB_NAME;
	try {
		store = std::make_unique<KnownPlayersStore>(path);
		bool imported = store->database().execAndGet("SELECT COUNT(*) FROM meta WHERE key = 'imported_knownPlayers_db'").getInt() > 0;
		if (!imported)
		{
			importOldDatabase(*store, std::string(pWriteDir) + "/" KNOWNPLAYERS_OLD_DB_NAME);
		}
		pruneForgotten(*store);
	}
	catch (std::exception const &e) {
		debug(LOG_ERROR, "Unable to load or initialize %s: %s", path.c_str(), e.what());
		store.reset();
	}
}

static void clearLabelCache();

void shutdownKnownPlayers()
{
	clearLabelCache();
	store.reset();
	metThisMeeting.clear();
}

void knownPlayersBeginMeeting()
{
	metThisMeeting.clear();
	if (!store)
	{
		return;
	}
	try {
		pruneForgotten(*store);
	}
	catch (std::exception const &e) {
		debug(LOG_ERROR, "Failed to prune the known players: %s", e.what());
	}
}

void noteKnownPlayer(std::string const &name, Identity const &identity)
{
	if (!store || identity.empty())
	{
		return;
	}
	try {
		const int64_t now = nowSeconds();
		SQLite::Transaction transaction(store->database());
		int64_t id = store->identityId(identity.id(), now);
		store->noteLinks(id, identity, now);
		bool firstThisMeeting = metThisMeeting.insert(keyToText(identity.id())).second;
		SQLite::Statement seen(store->database(), "UPDATE identities SET first_seen = COALESCE(first_seen, ?1), last_seen = ?1, "
			"times_met = times_met + ?2 WHERE id = ?3");
		seen.bind(1, now);
		seen.bind(2, firstThisMeeting ? 1 : 0);
		seen.bind(3, id);
		seen.exec();
		if (!name.empty())
		{
			store->noteName(id, name, now);
		}
		transaction.commit();
	}
	catch (std::exception const &e) {
		debug(LOG_ERROR, "Failed to note a known player: %s", e.what());
	}
}

bool isLocallyKnownPlayer(std::string const &name, Identity const &identity)
{
	if (!store || identity.empty() || name.empty())
	{
		return false;
	}
	try {
		SQLite::Statement query(store->database(), "SELECT i.pk FROM name_bindings b JOIN identities i ON i.id = b.identity_id WHERE b.name = ?");
		query.bind(1, name);
		return query.executeStep() && query.getColumn(0).getString() == keyToText(identity.id());
	}
	catch (std::exception const &e) {
		debug(LOG_ERROR, "Failed to look up a known player: %s", e.what());
		return false;
	}
}

void addKnownPlayer(std::string const &name, Identity const &identity, bool override)
{
	if (!store || identity.empty())
	{
		return;
	}
	noteKnownPlayer(name, identity);
	if (name.empty())
	{
		return;
	}
	try {
		int64_t id = store->identityId(identity.id(), nowSeconds());
		SQLite::Statement bind(store->database(), override
			? "INSERT OR REPLACE INTO name_bindings(name, identity_id) VALUES(?, ?)"
			: "INSERT OR IGNORE INTO name_bindings(name, identity_id) VALUES(?, ?)");
		bind.bind(1, name);
		bind.bind(2, id);
		bind.exec();
	}
	catch (std::exception const &e) {
		debug(LOG_ERROR, "Failed to add a known player: %s", e.what());
	}
}

optional<StoredPlayerOptions> getStoredPlayerOptions(Identity const &identity)
{
	if (!store || identity.empty())
	{
		return nullopt;
	}
	try {
		SQLite::Statement query(store->database(), "SELECT o.muted, o.banned FROM identity_options o JOIN identities i ON i.id = o.identity_id WHERE i.pk = ?");
		query.bind(1, keyToText(identity.id()));
		if (!query.executeStep())
		{
			const IdentityId oldId = identity.continuedOldId();
			if (oldId.empty())
			{
				return nullopt;
			}
			query.reset();
			query.bind(1, keyToText(oldId));
			if (!query.executeStep())
			{
				return nullopt;
			}
		}
		StoredPlayerOptions options;
		int64_t muted = query.getColumn(0).getInt64(), banned = query.getColumn(1).getInt64();
		if (muted > 0)
		{
			options.mutedTime = std::chrono::system_clock::time_point(std::chrono::seconds(muted));
		}
		if (banned > 0)
		{
			options.bannedTime = std::chrono::system_clock::time_point(std::chrono::seconds(banned));
		}
		return options;
	}
	catch (std::exception const &e) {
		debug(LOG_ERROR, "Failed to look up player options: %s", e.what());
		return nullopt;
	}
}

void storePlayerMuteOption(std::string const &name, Identity const &identity, bool muted)
{
	if (!store || identity.empty())
	{
		return;
	}
	try {
		const int64_t now = nowSeconds();
		SQLite::Transaction transaction(store->database());
		int64_t id = store->identityId(identity.id(), now);
		if (!name.empty())
		{
			store->noteName(id, name, now);
		}
		SQLite::Statement upsert(store->database(), "INSERT INTO identity_options(identity_id, muted) VALUES(?1, ?2) "
			"ON CONFLICT(identity_id) DO UPDATE SET muted = ?2");
		upsert.bind(1, id);
		upsert.bind(2, muted ? now : 0);
		upsert.exec();
		transaction.commit();
	}
	catch (std::exception const &e) {
		debug(LOG_ERROR, "Failed to store a player mute option: %s", e.what());
	}
}

optional<IdentityId> getKnownContinuingId(IdentityId const &oldId)
{
	if (!store || oldId.empty())
	{
		return nullopt;
	}
	try {
		SQLite::Statement query(store->database(), "SELECT n.pk FROM identity_links l JOIN identities o ON o.id = l.old_identity_id "
			"JOIN identities n ON n.id = l.new_identity_id WHERE o.pk = ?");
		query.bind(1, keyToText(oldId));
		if (!query.executeStep())
		{
			return nullopt;
		}
		return base64Decode(query.getColumn(0).getString());
	}
	catch (std::exception const &e) {
		debug(LOG_ERROR, "Failed to look up an old ID: %s", e.what());
		return nullopt;
	}
}

// ---- saved marks ----------------------------------------------------------------------------------

optional<MarkOutput> getSavedMark(IdentityId const &id, uint32_t markVersion)
{
	if (!store)
	{
		return nullopt;
	}
	try {
		SQLite::Statement query(store->database(), "SELECT m.output FROM identity_marks m JOIN identities i ON i.id = m.identity_id "
			"WHERE i.pk = ? AND m.mark_version = ?");
		query.bind(1, keyToText(id));
		query.bind(2, static_cast<int64_t>(markVersion));
		if (!query.executeStep() || query.getColumn(0).getBytes() != static_cast<int>(sizeof(MarkOutput)))
		{
			return nullopt;
		}
		MarkOutput out;
		memcpy(out.data(), query.getColumn(0).getBlob(), out.size());
		return out;
	}
	catch (std::exception const &e) {
		debug(LOG_ERROR, "Failed to look up a saved mark: %s", e.what());
		return nullopt;
	}
}

void saveMark(IdentityId const &id, uint32_t markVersion, MarkOutput const &output)
{
	if (!store)
	{
		return;
	}
	try {
		const int64_t now = nowSeconds();
		SQLite::Transaction transaction(store->database());
		int64_t identity = store->identityId(id, now);
		SQLite::Statement upsert(store->database(), "INSERT INTO identity_marks(identity_id, mark_version, output) "
			"VALUES(?1, ?2, ?3) ON CONFLICT(identity_id, mark_version) DO UPDATE SET output = ?3");
		upsert.bind(1, identity);
		upsert.bind(2, static_cast<int64_t>(markVersion));
		upsert.bind(3, output.data(), static_cast<int>(output.size()));
		upsert.exec();
		// rows from older mark versions are derived again when needed, so they can go
		SQLite::Statement old(store->database(), "DELETE FROM identity_marks WHERE identity_id = ? AND mark_version < ?");
		old.bind(1, identity);
		old.bind(2, static_cast<int64_t>(markVersion));
		old.exec();
		transaction.commit();
	}
	catch (std::exception const &e) {
		debug(LOG_ERROR, "Failed to save a mark: %s", e.what());
	}
}

// ---- the game log ---------------------------------------------------------------------------------

int64_t knownPlayersBeginGame(KnownGameStart const &start)
{
	if (!store || start.me.empty())
	{
		return 0;
	}
	try {
		const int64_t now = nowSeconds();
		SQLite::Database &db = store->database();
		SQLite::Transaction transaction(db);
		SQLite::Statement game(db, "INSERT INTO games(started_at, map_name, map_hash, me, my_team, blind) VALUES(?, ?, ?, ?, ?, ?)");
		game.bind(1, now);
		game.bind(2, start.mapName);
		game.bind(3, start.mapHash);
		game.bind(4, store->identityId(start.me, now));
		if (start.myTeam.has_value())
		{
			game.bind(5, start.myTeam.value());
		}
		else
		{
			game.bind(5);
		}
		game.bind(6, start.blind ? 1 : 0);
		game.exec();
		int64_t gameId = db.getLastInsertRowid();
		SQLite::Statement player(db, "INSERT OR REPLACE INTO game_players(game_id, slot, identity_id, verified_by, name, team) VALUES(?, ?, ?, ?, ?, ?)");
		for (auto const &p : start.players)
		{
			player.bind(1, gameId);
			player.bind(2, static_cast<int64_t>(p.slot));
			bool withIdentity = p.identity.has_value() && p.verifiedBy != KnownPlayerVerifiedBy::Unverified;
			if (withIdentity)
			{
				player.bind(3, store->identityId(p.identity.value(), now));
			}
			else
			{
				player.bind(3);
			}
			player.bind(4, withIdentity ? static_cast<int>(p.verifiedBy) : 0);
			player.bind(5, p.name);
			if (p.team.has_value())
			{
				player.bind(6, p.team.value());
			}
			else
			{
				player.bind(6);
			}
			player.exec();
			player.reset();
		}
		transaction.commit();
		return gameId;
	}
	catch (std::exception const &e) {
		debug(LOG_ERROR, "Failed to record a game: %s", e.what());
		return 0;
	}
}

void knownPlayersPlayerLeft(int64_t gameId, uint32_t slot)
{
	if (!store || !gameId)
	{
		return;
	}
	try {
		SQLite::Statement left(store->database(), "UPDATE game_players SET left_at = ? WHERE game_id = ? AND slot = ? AND left_at IS NULL");
		left.bind(1, nowSeconds());
		left.bind(2, gameId);
		left.bind(3, static_cast<int64_t>(slot));
		left.exec();
	}
	catch (std::exception const &e) {
		debug(LOG_ERROR, "Failed to record a player leaving: %s", e.what());
	}
}

void knownPlayersSetIdentity(int64_t gameId, uint32_t slot, IdentityId const &identity, KnownPlayerVerifiedBy verifiedBy)
{
	if (!store || !gameId || identity.empty() || verifiedBy == KnownPlayerVerifiedBy::Unverified)
	{
		return;
	}
	try {
		SQLite::Transaction transaction(store->database());
		int64_t id = store->identityId(identity, nowSeconds());
		// (a slot left during the game may be taken by someone else)
		SQLite::Statement update(store->database(), verifiedBy == KnownPlayerVerifiedBy::HostReveal
			? "UPDATE game_players SET identity_id = ?, verified_by = ? WHERE game_id = ? AND slot = ? AND identity_id IS NULL"
			: "UPDATE game_players SET identity_id = ?, verified_by = ? WHERE game_id = ? AND slot = ? AND identity_id IS NULL "
				"AND left_at IS NULL");
		update.bind(1, id);
		update.bind(2, static_cast<int>(verifiedBy));
		update.bind(3, gameId);
		update.bind(4, static_cast<int64_t>(slot));
		update.exec();
		transaction.commit();
	}
	catch (std::exception const &e) {
		debug(LOG_ERROR, "Failed to record an identity in the game log: %s", e.what());
	}
}

void knownPlayersEndGame(int64_t gameId, bool sawEnd, std::vector<std::pair<uint32_t, bool>> const &results)
{
	if (!store || !gameId)
	{
		return;
	}
	try {
		SQLite::Database &db = store->database();
		SQLite::Transaction transaction(db);
		SQLite::Statement game(db, "UPDATE games SET ended_at = ?, saw_end = ? WHERE id = ? AND ended_at IS NULL");
		game.bind(1, nowSeconds());
		game.bind(2, sawEnd ? 1 : 0);
		game.bind(3, gameId);
		if (game.exec() > 0 && sawEnd)
		{
			SQLite::Statement result(db, "UPDATE game_players SET result = ? WHERE game_id = ? AND slot = ?");
			for (auto const &r : results)
			{
				result.bind(1, r.second ? 1 : 0);
				result.bind(2, gameId);
				result.bind(3, static_cast<int64_t>(r.first));
				result.exec();
				result.reset();
			}
		}
		transaction.commit();
	}
	catch (std::exception const &e) {
		debug(LOG_ERROR, "Failed to record the end of a game: %s", e.what());
	}
}

void knownPlayersSetReplay(int64_t gameId, Sha256 const &replayHash)
{
	if (!store || !gameId || replayHash.isZero())
	{
		return;
	}
	try {
		SQLite::Statement update(store->database(), "UPDATE games SET replay_sha256 = ? WHERE id = ?");
		update.bind(1, replayHash.toString());
		update.bind(2, gameId);
		update.exec();
	}
	catch (std::exception const &e) {
		debug(LOG_ERROR, "Failed to record a game's replay: %s", e.what());
	}
}

optional<std::vector<KnownReplayPlayer>> getKnownReplayPlayers(Sha256 const &replayHash)
{
	if (!store || replayHash.isZero())
	{
		return nullopt;
	}
	try {
		SQLite::Database &db = store->database();
		SQLite::Statement game(db, "SELECT id FROM games WHERE replay_sha256 = ? ORDER BY id DESC LIMIT 1");
		game.bind(1, replayHash.toString());
		if (!game.executeStep())
		{
			return nullopt;
		}
		SQLite::Statement q(db, "SELECT p.slot, i.pk, p.result FROM game_players p "
			"LEFT JOIN identities i ON i.id = p.identity_id WHERE p.game_id = ? ORDER BY p.slot");
		q.bind(1, game.getColumn(0).getInt64());
		std::vector<KnownReplayPlayer> players;
		while (q.executeStep())
		{
			KnownReplayPlayer p;
			p.slot = static_cast<uint32_t>(q.getColumn(0).getInt64());
			if (!q.getColumn(1).isNull())
			{
				p.identity = base64Decode(q.getColumn(1).getString());
			}
			if (!q.getColumn(2).isNull())
			{
				p.won = q.getColumn(2).getInt() == 1;
			}
			players.push_back(std::move(p));
		}
		return players;
	}
	catch (std::exception const &e) {
		debug(LOG_ERROR, "Failed to read the game of a replay: %s", e.what());
		return nullopt;
	}
}

// ---- what the player card shows -------------------------------------------------------------------

// The rows of an identity and of the old IDs it was seen continuing
#define KNOWNPLAYERS_WITH_OLD_IDS "(SELECT ?1 UNION SELECT old_identity_id FROM identity_links WHERE new_identity_id = ?1)"

optional<KnownPlayerHistory> getKnownPlayerHistory(IdentityId const &key, IdentityId const &me)
{
	if (!store || key.empty())
	{
		return nullopt;
	}
	try {
		SQLite::Database &db = store->database();
		auto id = store->findIdentity(key);
		if (!id.has_value())
		{
			return nullopt;
		}
		KnownPlayerHistory h;
		{
			SQLite::Statement q(db, "SELECT SUM(times_met), MIN(first_seen) FROM identities WHERE id IN " KNOWNPLAYERS_WITH_OLD_IDS);
			q.bind(1, id.value());
			if (q.executeStep())
			{
				h.timesMet = static_cast<uint32_t>(q.getColumn(0).getInt64());
				if (!q.getColumn(1).isNull())
				{
					h.firstSeen = std::chrono::system_clock::time_point(std::chrono::seconds(q.getColumn(1).getInt64()));
				}
			}
		}
		{
			SQLite::Statement q(db, "SELECT name FROM identity_names WHERE identity_id IN " KNOWNPLAYERS_WITH_OLD_IDS
				" GROUP BY name ORDER BY MAX(last_seen) DESC");
			q.bind(1, id.value());
			while (q.executeStep())
			{
				h.names.push_back(q.getColumn(0).getString());
			}
		}
		// Each game where this client verified them, and saw it decided. "mine" is my own row in that game.
		auto myId = me.empty() ? nullopt : store->findIdentity(me);
		SQLite::Statement q(db, "SELECT them.result, them.left_at IS NOT NULL, g.my_team, them.team, g.me = ?2 "
			"FROM game_players them JOIN games g ON g.id = them.game_id "
			"WHERE them.identity_id IN " KNOWNPLAYERS_WITH_OLD_IDS " AND them.verified_by = 1 AND g.saw_end = 1");
		q.bind(1, id.value());
		if (myId.has_value())
		{
			q.bind(2, myId.value());
		}
		else
		{
			q.bind(2);
		}
		while (q.executeStep())
		{
			bool hasResult = !q.getColumn(0).isNull(), won = hasResult && q.getColumn(0).getInt() == 1;
			bool left = q.getColumn(1).getInt() != 0;
			auto count = [&](KnownPlayerRecord &r) {
				r.played++;
				if (hasResult)
				{
					(won ? r.won : r.lost)++;
				}
			};
			count(h.watched);
			if (left)
			{
				h.leftEarly++;
			}
			bool iPlayed = !q.getColumn(2).isNull() && q.getColumn(4).getInt() == 1;
			if (iPlayed && !q.getColumn(3).isNull())
			{
				count(q.getColumn(2).getInt() == q.getColumn(3).getInt() ? h.withMe : h.againstMe);
			}
		}
		return h;
	}
	catch (std::exception const &e) {
		debug(LOG_ERROR, "Failed to read a player's history: %s", e.what());
		return nullopt;
	}
}

std::vector<KnownGameSummary> getKnownRecentGames(IdentityId const &me, size_t limit)
{
	std::vector<KnownGameSummary> games;
	if (!store || me.empty())
	{
		return games;
	}
	try {
		SQLite::Database &db = store->database();
		auto myId = store->findIdentity(me);
		if (!myId.has_value())
		{
			return games;
		}
		SQLite::Statement q(db, "SELECT g.id, g.started_at, g.map_name, g.my_team, "
			"(SELECT p.result FROM game_players p WHERE p.game_id = g.id AND p.identity_id = g.me) "
			"FROM games g WHERE g.me = ? AND g.saw_end = 1 ORDER BY g.started_at DESC, g.id DESC LIMIT ?");
		q.bind(1, myId.value());
		q.bind(2, static_cast<int64_t>(limit));
		SQLite::Statement teams(db, "SELECT COUNT(*) AS n FROM game_players WHERE game_id = ? AND team IS NOT NULL "
			"GROUP BY team ORDER BY n DESC");
		while (q.executeStep())
		{
			KnownGameSummary g;
			g.startedAt = q.getColumn(1).getInt64();
			g.mapName = q.getColumn(2).isNull() ? std::string() : q.getColumn(2).getString();
			g.spectated = q.getColumn(3).isNull();
			if (!q.getColumn(4).isNull())
			{
				g.won = q.getColumn(4).getInt() == 1;
			}
			teams.bind(1, q.getColumn(0).getInt64());
			while (teams.executeStep())
			{
				g.teamSizes.push_back(static_cast<uint32_t>(teams.getColumn(0).getInt64()));
			}
			teams.reset();
			games.push_back(std::move(g));
		}
	}
	catch (std::exception const &e) {
		debug(LOG_ERROR, "Failed to read the recent games: %s", e.what());
	}
	return games;
}

// ---- your labels and the known players list ------------------------------------------------------

// (the lobby asks for each row as it updates)
static std::map<IdentityId, optional<IdentityLabel>, IdentityIdLess> labelCache;

optional<IdentityLabel> getIdentityLabel(IdentityId const &id)
{
	if (!store || id.empty())
	{
		return nullopt;
	}
	auto cached = labelCache.find(id);
	if (cached != labelCache.end())
	{
		return cached->second;
	}
	optional<IdentityLabel> &entry = labelCache[id];
	try {
		SQLite::Statement query(store->database(), "SELECT o.alias, o.note, o.note_updated FROM identity_options o "
			"JOIN identities i ON i.id = o.identity_id WHERE i.pk = ?");
		query.bind(1, keyToText(id));
		if (!query.executeStep())
		{
			return nullopt;
		}
		IdentityLabel label;
		label.alias = query.getColumn(0).isNull() ? std::string() : query.getColumn(0).getString();
		label.note = query.getColumn(1).isNull() ? std::string() : query.getColumn(1).getString();
		if (!query.getColumn(2).isNull())
		{
			label.noteUpdated = query.getColumn(2).getInt64();
		}
		if (label.alias.empty() && label.note.empty())
		{
			return nullopt;
		}
		entry = label;
		return label;
	}
	catch (std::exception const &e) {
		debug(LOG_ERROR, "Failed to look up an identity's label: %s", e.what());
		return nullopt;
	}
}

/// At most \p bytes of \p text, not cutting a UTF-8 character
static std::string utf8Prefix(std::string const &text, size_t bytes)
{
	if (text.size() <= bytes)
	{
		return text;
	}
	while (bytes > 0 && (static_cast<unsigned char>(text[bytes]) & 0xC0) == 0x80)
	{
		--bytes;
	}
	return text.substr(0, bytes);
}

static void setIdentityOption(IdentityId const &id, const char *assignment, std::function<void (SQLite::Statement &)> const &bindValues)
{
	if (!store || id.empty())
	{
		return;
	}
	labelCache.erase(id);
	try {
		SQLite::Transaction transaction(store->database());
		int64_t row = store->identityId(id, nowSeconds());
		SQLite::Statement insert(store->database(), "INSERT OR IGNORE INTO identity_options(identity_id) VALUES(?)");
		insert.bind(1, row);
		insert.exec();
		SQLite::Statement update(store->database(), std::string("UPDATE identity_options SET ") + assignment + " WHERE identity_id = ?1");
		update.bind(1, row);
		bindValues(update);
		update.exec();
		transaction.commit();
	}
	catch (std::exception const &e) {
		debug(LOG_ERROR, "Failed to store an identity's option: %s", e.what());
	}
}

void setIdentityAlias(IdentityId const &id, std::string const &alias)
{
	// (an alias is only seen here, so it can mix scripts and have any punctuation)
	static constexpr DisplayNameLimits aliasLimits = {KNOWNPLAYERS_MAX_ALIAS_BYTES, KNOWNPLAYERS_MAX_ALIAS_CHARS, 3, false, false};
	const std::string sanitized = sanitizeDisplayName(alias, aliasLimits);
	setIdentityOption(id, "alias = ?2", [&sanitized](SQLite::Statement &statement) {
		if (sanitized.empty())
		{
			statement.bind(2);
		}
		else
		{
			statement.bind(2, sanitized);
		}
	});
}

void setIdentityNote(IdentityId const &id, std::string const &note)
{
	setIdentityOption(id, "note = ?2, note_updated = ?3", [&note](SQLite::Statement &statement) {
		if (note.empty())
		{
			statement.bind(2);
			statement.bind(3);
		}
		else
		{
			statement.bind(2, utf8Prefix(note, KNOWNPLAYERS_MAX_NOTE_BYTES));
			statement.bind(3, nowSeconds());
		}
	});
}

void setIdentityMuted(IdentityId const &id, bool muted)
{
	setIdentityOption(id, "muted = ?2", [muted](SQLite::Statement &statement) {
		statement.bind(2, muted ? nowSeconds() : int64_t(0));
	});
}

std::vector<KnownPlayerEntry> getKnownPlayers(std::vector<IdentityId> const &mine)
{
	std::vector<KnownPlayerEntry> result;
	if (!store)
	{
		return result;
	}
	try {
		SQLite::Statement query(store->database(),
			"SELECT i.id, i.pk, i.last_seen, o.alias, o.note, COALESCE(o.muted, 0), "
			"(SELECT COUNT(DISTINCT p.game_id) FROM game_players p WHERE p.identity_id = i.id AND p.verified_by > 0) "
			"FROM identities i LEFT JOIN identity_options o ON o.identity_id = i.id "
			"WHERE i.id NOT IN (SELECT me FROM games WHERE me IS NOT NULL) "
			"AND i.id NOT IN (SELECT old_identity_id FROM identity_links) ORDER BY i.last_seen DESC");
		std::unordered_set<std::string> mineText;
		for (auto const &id : mine)
		{
			mineText.insert(keyToText(id));
		}
		// (ties, ex. two names seen in one second, in a fixed order)
		SQLite::Statement names(store->database(), "SELECT name FROM identity_names WHERE identity_id = ? ORDER BY last_seen DESC, name DESC");
		while (query.executeStep())
		{
			KnownPlayerEntry entry;
			const std::string pk = query.getColumn(1).getString();
			if (mineText.count(pk) > 0)
			{
				continue;
			}
			entry.id = base64Decode(pk);
			entry.lastSeen = query.getColumn(2).isNull() ? 0 : query.getColumn(2).getInt64();
			entry.alias = query.getColumn(3).isNull() ? std::string() : query.getColumn(3).getString();
			entry.note = query.getColumn(4).isNull() ? std::string() : query.getColumn(4).getString();
			entry.muted = query.getColumn(5).getInt64() > 0;
			entry.games = static_cast<uint32_t>(query.getColumn(6).getInt64());
			names.reset();
			names.bind(1, query.getColumn(0).getInt64());
			while (names.executeStep())
			{
				entry.names.push_back(names.getColumn(0).getString());
			}
			if (entry.names.empty())
			{
				continue; // (an identity seen without a name, ex. a revealed blind player: nothing to show)
			}
			result.push_back(std::move(entry));
		}
	}
	catch (std::exception const &e) {
		debug(LOG_ERROR, "Failed to list the known players: %s", e.what());
	}
	return result;
}

static void clearLabelCache()
{
	labelCache.clear();
}

bool forgetKnownPlayer(IdentityId const &id)
{
	if (!store || id.empty())
	{
		return false;
	}
	try {
		auto row = store->findIdentity(id);
		if (!row.has_value())
		{
			return false;
		}
		SQLite::Statement played(store->database(), "SELECT 1 FROM games WHERE me = ? LIMIT 1");
		played.bind(1, row.value());
		if (played.executeStep())
		{
			return false; // one of your own
		}
		SQLite::Transaction transaction(store->database());
		std::vector<int64_t> rows = {row.value()};
		SQLite::Statement oldIds(store->database(), "SELECT old_identity_id FROM identity_links WHERE new_identity_id = ? "
			"AND old_identity_id NOT IN (SELECT me FROM games WHERE me IS NOT NULL)");
		oldIds.bind(1, row.value());
		while (oldIds.executeStep())
		{
			rows.push_back(oldIds.getColumn(0).getInt64());
		}
		// (the game log keeps its rows, without the link)
		SQLite::Statement unlink(store->database(), "UPDATE game_players SET identity_id = NULL WHERE identity_id = ?");
		SQLite::Statement remove(store->database(), "DELETE FROM identities WHERE id = ?");
		for (int64_t each : rows)
		{
			unlink.bind(1, each);
			unlink.exec();
			unlink.reset();
			remove.bind(1, each);
			remove.exec();
			remove.reset();
		}
		transaction.commit();
		clearLabelCache();
		return true;
	}
	catch (std::exception const &e) {
		debug(LOG_ERROR, "Failed to forget a known player: %s", e.what());
		return false;
	}
}
