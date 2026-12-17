// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/data/ayu_database.h"

#include "ayu/data/entities.h"
#include "ayu/libs/sqlite/sqlite_orm.h"
#include "base/unixtime.h"

#include <algorithm>
#include <limits>
#include <map>
#include <mutex>
#include <set>

using namespace sqlite_orm;

std::mutex databaseMutex;

auto storage = make_storage(
	"./tdata/ayudata.db",
	make_table<SchemaVersion>(
		"SchemaVersion",
		make_column("id", &SchemaVersion::id, primary_key()),
		make_column("version", &SchemaVersion::version)
	),
	make_index("idx_deleted_message_userId_dialogId_topicId_messageId",
			   column<DeletedMessage>(&DeletedMessage::userId),
			   column<DeletedMessage>(&DeletedMessage::dialogId),
			   column<DeletedMessage>(&DeletedMessage::topicId),
			   column<DeletedMessage>(&DeletedMessage::messageId)),
	make_index("idx_edited_message_userId_dialogId_messageId",
			   column<EditedMessage>(&EditedMessage::userId),
			   column<EditedMessage>(&EditedMessage::dialogId),
			   column<EditedMessage>(&EditedMessage::messageId)),
	make_table<DeletedMessage>(
		"DeletedMessage",
		make_column("fakeId", &DeletedMessage::fakeId, primary_key().autoincrement()),
		make_column("userId", &DeletedMessage::userId),
		make_column("dialogId", &DeletedMessage::dialogId),
		make_column("groupedId", &DeletedMessage::groupedId),
		make_column("peerId", &DeletedMessage::peerId),
		make_column("fromId", &DeletedMessage::fromId),
		make_column("topicId", &DeletedMessage::topicId),
		make_column("messageId", &DeletedMessage::messageId),
		make_column("date", &DeletedMessage::date),
		make_column("flags", &DeletedMessage::flags),
		make_column("editDate", &DeletedMessage::editDate),
		make_column("views", &DeletedMessage::views),
		make_column("fwdFlags", &DeletedMessage::fwdFlags),
		make_column("fwdFromId", &DeletedMessage::fwdFromId),
		make_column("fwdName", &DeletedMessage::fwdName),
		make_column("fwdDate", &DeletedMessage::fwdDate),
		make_column("fwdPostAuthor", &DeletedMessage::fwdPostAuthor),
		make_column("replyFlags", &DeletedMessage::replyFlags),
		make_column("replyMessageId", &DeletedMessage::replyMessageId),
		make_column("replyPeerId", &DeletedMessage::replyPeerId),
		make_column("replyTopId", &DeletedMessage::replyTopId),
		make_column("replyForumTopic", &DeletedMessage::replyForumTopic),
		make_column("replySerialized", &DeletedMessage::replySerialized),
		make_column("entityCreateDate", &DeletedMessage::entityCreateDate),
		make_column("text", &DeletedMessage::text),
		make_column("textEntities", &DeletedMessage::textEntities),
		make_column("mediaPath", &DeletedMessage::mediaPath),
		make_column("hqThumbPath", &DeletedMessage::hqThumbPath),
		make_column("documentType", &DeletedMessage::documentType),
		make_column("documentSerialized", &DeletedMessage::documentSerialized),
		make_column("thumbsSerialized", &DeletedMessage::thumbsSerialized),
		make_column("documentAttributesSerialized", &DeletedMessage::documentAttributesSerialized),
		make_column("mimeType", &DeletedMessage::mimeType)
	),
	make_table<EditedMessage>(
		"EditedMessage",
		make_column("fakeId", &EditedMessage::fakeId, primary_key().autoincrement()),
		make_column("userId", &EditedMessage::userId),
		make_column("dialogId", &EditedMessage::dialogId),
		make_column("groupedId", &EditedMessage::groupedId),
		make_column("peerId", &EditedMessage::peerId),
		make_column("fromId", &EditedMessage::fromId),
		make_column("topicId", &EditedMessage::topicId),
		make_column("messageId", &EditedMessage::messageId),
		make_column("date", &EditedMessage::date),
		make_column("flags", &EditedMessage::flags),
		make_column("editDate", &EditedMessage::editDate),
		make_column("views", &EditedMessage::views),
		make_column("fwdFlags", &EditedMessage::fwdFlags),
		make_column("fwdFromId", &EditedMessage::fwdFromId),
		make_column("fwdName", &EditedMessage::fwdName),
		make_column("fwdDate", &EditedMessage::fwdDate),
		make_column("fwdPostAuthor", &EditedMessage::fwdPostAuthor),
		make_column("replyFlags", &EditedMessage::replyFlags),
		make_column("replyMessageId", &EditedMessage::replyMessageId),
		make_column("replyPeerId", &EditedMessage::replyPeerId),
		make_column("replyTopId", &EditedMessage::replyTopId),
		make_column("replyForumTopic", &EditedMessage::replyForumTopic),
		make_column("replySerialized", &EditedMessage::replySerialized),
		make_column("entityCreateDate", &EditedMessage::entityCreateDate),
		make_column("text", &EditedMessage::text),
		make_column("textEntities", &EditedMessage::textEntities),
		make_column("mediaPath", &EditedMessage::mediaPath),
		make_column("hqThumbPath", &EditedMessage::hqThumbPath),
		make_column("documentType", &EditedMessage::documentType),
		make_column("documentSerialized", &EditedMessage::documentSerialized),
		make_column("thumbsSerialized", &EditedMessage::thumbsSerialized),
		make_column("documentAttributesSerialized", &EditedMessage::documentAttributesSerialized),
		make_column("mimeType", &EditedMessage::mimeType)
	),
	make_table<DeletedDialog>(
		"DeletedDialog",
		make_column("fakeId", &DeletedDialog::fakeId, primary_key().autoincrement()),
		make_column("userId", &DeletedDialog::userId),
		make_column("dialogId", &DeletedDialog::dialogId),
		make_column("peerId", &DeletedDialog::peerId),
		make_column("folderId", &DeletedDialog::folderId),
		make_column("topMessage", &DeletedDialog::topMessage),
		make_column("lastMessageDate", &DeletedDialog::lastMessageDate),
		make_column("flags", &DeletedDialog::flags),
		make_column("entityCreateDate", &DeletedDialog::entityCreateDate)
	),
	make_table<RegexFilter>(
		"RegexFilter",
		make_column("id", &RegexFilter::id, primary_key()),
		make_column("text", &RegexFilter::text),
		make_column("enabled", &RegexFilter::enabled),
		make_column("reversed", &RegexFilter::reversed),
		make_column("caseInsensitive", &RegexFilter::caseInsensitive),
		make_column("dialogId", &RegexFilter::dialogId)
	),
	make_table<RegexFilterGlobalExclusion>(
		"RegexFilterGlobalExclusion",
		make_column("fakeId", &RegexFilterGlobalExclusion::fakeId, primary_key().autoincrement()),
		make_column("dialogId", &RegexFilterGlobalExclusion::dialogId),
		make_column("filterId", &RegexFilterGlobalExclusion::filterId)
	),
	make_table<SpyMessageRead>(
		"SpyMessageRead",
		make_column("fakeId", &SpyMessageRead::fakeId, primary_key().autoincrement()),
		make_column("userId", &SpyMessageRead::userId),
		make_column("dialogId", &SpyMessageRead::dialogId),
		make_column("messageId", &SpyMessageRead::messageId),
		make_column("entityCreateDate", &SpyMessageRead::entityCreateDate)
	),
	make_table<SpyMessageContentsRead>(
		"SpyMessageContentsRead",
		make_column("fakeId", &SpyMessageContentsRead::fakeId, primary_key().autoincrement()),
		make_column("userId", &SpyMessageContentsRead::userId),
		make_column("dialogId", &SpyMessageContentsRead::dialogId),
		make_column("messageId", &SpyMessageContentsRead::messageId),
		make_column("entityCreateDate", &SpyMessageContentsRead::entityCreateDate)
	),
	make_index("idx_monitor_file_userId_mediaId",
			   column<MonitorFile>(&MonitorFile::userId),
			   column<MonitorFile>(&MonitorFile::mediaId)),
	make_index("idx_monitor_file_userId_peerId_messageId",
			   column<MonitorFile>(&MonitorFile::userId),
			   column<MonitorFile>(&MonitorFile::peerId),
			   column<MonitorFile>(&MonitorFile::messageId)),
	make_index("idx_monitor_file_userId_status",
			   column<MonitorFile>(&MonitorFile::userId),
			   column<MonitorFile>(&MonitorFile::status)),
	make_table<MonitorTarget>(
		"MonitorTarget",
		make_column("fakeId", &MonitorTarget::fakeId, primary_key().autoincrement()),
		make_column("userId", &MonitorTarget::userId),
		make_column("peerId", &MonitorTarget::peerId),
		make_column("topicId", &MonitorTarget::topicId),
		make_column("enabled", &MonitorTarget::enabled),
		make_column("mediaTypes", &MonitorTarget::mediaTypes),
		make_column("addedDate", &MonitorTarget::addedDate)
	),
	make_table<MonitorFile>(
		"MonitorFile",
		make_column("fakeId", &MonitorFile::fakeId, primary_key().autoincrement()),
		make_column("userId", &MonitorFile::userId),
		make_column("mediaId", &MonitorFile::mediaId),
		make_column("peerId", &MonitorFile::peerId),
		make_column("topicId", &MonitorFile::topicId),
		make_column("messageId", &MonitorFile::messageId),
		make_column("version", &MonitorFile::version),
		make_column("type", &MonitorFile::type),
		make_column("filePath", &MonitorFile::filePath),
		make_column("fileSize", &MonitorFile::fileSize),
		make_column("status", &MonitorFile::status),
		make_column("errorInfo", &MonitorFile::errorInfo),
		make_column("date", &MonitorFile::date),
		make_column("downloadedDate", &MonitorFile::downloadedDate),
		// Defaults matter for the migration: ALTER TABLE ADD COLUMN on
		// existing databases carries them, so pre-v1.4 rows read back
		// as 0 / empty instead of NULL.
		make_column("deletedDate", &MonitorFile::deletedDate, default_value(0)),
		make_column("caption", &MonitorFile::caption, default_value(std::string())),
		make_column("fromId", &MonitorFile::fromId, default_value(0)),
		make_column("fromName", &MonitorFile::fromName, default_value(std::string()))
	),
	make_table<MonitorEvent>(
		"MonitorEvent",
		make_column("fakeId", &MonitorEvent::fakeId, primary_key().autoincrement()),
		make_column("userId", &MonitorEvent::userId),
		make_column("date", &MonitorEvent::date),
		make_column("level", &MonitorEvent::level),
		make_column("category", &MonitorEvent::category),
		make_column("peerId", &MonitorEvent::peerId),
		make_column("messageId", &MonitorEvent::messageId),
		make_column("text", &MonitorEvent::text)
	)
);

namespace AyuMigrations {

void migrateToV1(decltype(storage) &storage) {
	// drop RegexFilter table as we've added primary_key()
	try {
		storage.drop_table_if_exists("RegexFilter");
		LOG(("Migration to V1 successful."));
	} catch (const std::exception &ex) {
		LOG(("Migration to V1 failed: %1").arg(ex.what()));
	}
}

}

void runMigrations(decltype(storage) &storage) {
	constexpr int kLatestVersion = 1;

	const std::map<int, Fn<void(decltype(storage) &)>> migrations = {
		{1, AyuMigrations::migrateToV1},
	};

	int currentVersion = 0;
	try {
		if (auto versionRow = storage.get_pointer<SchemaVersion>(1)) {
			currentVersion = versionRow->version;
		} else {
			storage.insert(SchemaVersion{1, 0});
		}
	} catch (...) {
		LOG(("No SchemaVersion, assuming 0"));
		storage.insert(SchemaVersion{1, 0});
	}

	if (currentVersion >= kLatestVersion) {
		LOG(("Database is ok"));
		return;
	}

	LOG(("Database version: %1. Latest version: %2.").arg(currentVersion).arg(kLatestVersion));

	for (int v = currentVersion + 1; v <= kLatestVersion; ++v) {
		if (migrations.contains(v)) {
			try {
				LOG(("Migration for version: %1").arg(v));
				storage.begin_transaction();

				migrations.at(v)(storage);

				storage.update_all(set(c(&SchemaVersion::version) = v), where(c(&SchemaVersion::id) == 1));
				storage.commit();
				LOG(("Applied migration for version: %1.").arg(v));
			} catch (...) {
				storage.rollback();
				LOG(("Failed to apply migration for version: %1.").arg(v));
				AyuDatabase::moveCurrentDatabase();

				return;
			}
		}
	}
}

namespace AyuDatabase {

void moveCurrentDatabase() {
	const auto time = base::unixtime::now();

	if (QFile::exists("./tdata/ayudata.db")) {
		QFile::rename("./tdata/ayudata.db", QString("./tdata/ayudata_%1.db").arg(time));
	}

	if (QFile::exists("./tdata/ayudata.db-shm")) {
		QFile::rename("./tdata/ayudata.db-shm", QString("./tdata/ayudata_%1.db-shm").arg(time));
	}

	if (QFile::exists("./tdata/ayudata.db-wal")) {
		QFile::rename("./tdata/ayudata.db-wal", QString("./tdata/ayudata_%1.db-wal").arg(time));
	}
}

void initialize() {
	std::lock_guard lock(databaseMutex);
	try {
		// Monitor downloader writes several small transactions per
		// download on the main thread; DELETE+FULL would fsync on every
		// one of them. WAL + NORMAL amortizes that (and allows the
		// async readers to proceed without blocking). NORMAL under WAL
		// may lose the last transactions on a crash but never corrupts
		// the database - acceptable for re-downloadable bookkeeping.
		storage.pragma.journal_mode(sqlite_orm::journal_mode::WAL);
		storage.pragma.synchronous(1); // NORMAL
		storage.busy_timeout(5000);

		storage.sync_schema(true);

		runMigrations(storage);

		storage.sync_schema(true);
	} catch (const std::exception &ex) {
		LOG(("Database initialization failed: %1").arg(ex.what()));
		moveCurrentDatabase();

		storage.sync_schema(true);
		if (!storage.get_pointer<SchemaVersion>(1)) {
			storage.insert(SchemaVersion{1, 0});
		}
	}

	try {
		storage.open_forever();
	} catch (const std::exception &ex) {
		LOG(("Failed to keep database open: %1").arg(ex.what()));
	}
}

void addEditedMessage(const EditedMessage &message) {
	std::lock_guard lock(databaseMutex);
	// The rollback in the catch must only run if THIS transaction was
	// actually started: a concurrent writer's transaction could be the
	// open one (begin fails with "within a transaction"), and rolling
	// that back would silently discard its insert.
	auto began = false;
	try {
		storage.begin_transaction();
		began = true;
		storage.insert(message);
		storage.commit();
		began = false;
	} catch (std::exception &ex) {
		if (began) {
			try {
				storage.rollback();
			} catch (...) {
			}
		}
		LOG(("Failed to save edited message for some reason: %1").arg(ex.what()));
	}
}

std::vector<EditedMessage> getEditedMessages(ID userId, ID dialogId, ID messageId, ID minId, ID maxId, int totalLimit) {
	std::lock_guard lock(databaseMutex);
	try {
		return storage.get_all<EditedMessage>(
			where(
				column<EditedMessage>(&EditedMessage::userId) == userId and
				column<EditedMessage>(&EditedMessage::dialogId) == dialogId and
				column<EditedMessage>(&EditedMessage::messageId) == messageId and
				(column<EditedMessage>(&EditedMessage::fakeId) > minId or minId == 0) and
				(column<EditedMessage>(&EditedMessage::fakeId) < maxId or maxId == 0)
			),
			order_by(column<EditedMessage>(&EditedMessage::fakeId)).desc(),
			limit(totalLimit)
		);
	} catch (std::exception &ex) {
		LOG(("Failed to get edited messages: %1").arg(ex.what()));
		return {};
	}
}

bool hasRevisions(ID userId, ID dialogId, ID messageId) {
	std::lock_guard lock(databaseMutex);
	try {
		return !storage.select(
			columns(column<EditedMessage>(&EditedMessage::messageId)),
			where(
				column<EditedMessage>(&EditedMessage::userId) == userId and
				column<EditedMessage>(&EditedMessage::dialogId) == dialogId and
				column<EditedMessage>(&EditedMessage::messageId) == messageId
			),
			limit(1)
		).empty();
	} catch (std::exception &ex) {
		LOG(("Failed to check if message has revisions: %1").arg(ex.what()));
		return false;
	}
}

void addDeletedMessage(const DeletedMessage &message) {
	std::lock_guard lock(databaseMutex);
	auto began = false;
	try {
		storage.begin_transaction();
		began = true;
		storage.insert(message);
		storage.commit();
		began = false;
	} catch (std::exception &ex) {
		if (began) {
			try {
				storage.rollback();
			} catch (...) {
			}
		}
		LOG(("Failed to save deleted message for some reason: %1").arg(ex.what()));
	}
}

std::vector<DeletedMessage> getDeletedMessages(ID userId, ID dialogId, ID topicId, ID minId, ID maxId, int totalLimit, const std::string &searchQuery) {
	std::lock_guard lock(databaseMutex);
	try {
		if (searchQuery.empty()) {
			return storage.get_all<DeletedMessage>(
				where(
					column<DeletedMessage>(&DeletedMessage::userId) == userId and
					column<DeletedMessage>(&DeletedMessage::dialogId) == dialogId and
					(column<DeletedMessage>(&DeletedMessage::topicId) == topicId or topicId == 0) and
					(column<DeletedMessage>(&DeletedMessage::messageId) > minId or minId == 0) and
					(column<DeletedMessage>(&DeletedMessage::messageId) < maxId or maxId == 0)
				),
				order_by(column<DeletedMessage>(&DeletedMessage::messageId)).desc(),
				limit(totalLimit)
			);
		}

		std::string escaped;
		escaped.reserve(searchQuery.size());
		for (const auto c : searchQuery) {
			if (c == '%' || c == '_' || c == '\\') {
				escaped += '\\';
			}
			escaped += c;
		}
		const auto pattern = "%" + escaped + "%";
		return storage.get_all<DeletedMessage>(
			where(
				column<DeletedMessage>(&DeletedMessage::userId) == userId and
				column<DeletedMessage>(&DeletedMessage::dialogId) == dialogId and
				(column<DeletedMessage>(&DeletedMessage::topicId) == topicId or topicId == 0) and
				(column<DeletedMessage>(&DeletedMessage::messageId) > minId or minId == 0) and
				(column<DeletedMessage>(&DeletedMessage::messageId) < maxId or maxId == 0) and
				like(column<DeletedMessage>(&DeletedMessage::text), pattern, "\\")
			),
			order_by(column<DeletedMessage>(&DeletedMessage::messageId)).desc(),
			limit(totalLimit)
		);
	} catch (std::exception &ex) {
		LOG(("Failed to get deleted messages: %1").arg(ex.what()));
		return {};
	}
}

bool hasDeletedMessages(ID userId, ID dialogId, ID topicId) {
	std::lock_guard lock(databaseMutex);
	try {
		return !storage.select(
			columns(column<DeletedMessage>(&DeletedMessage::dialogId)),
			where(
				column<DeletedMessage>(&DeletedMessage::userId) == userId and
				column<DeletedMessage>(&DeletedMessage::dialogId) == dialogId and
				(column<DeletedMessage>(&DeletedMessage::topicId) == topicId or topicId == 0)
			),
			limit(1)
		).empty();
	} catch (std::exception &ex) {
		LOG(("Failed to check if dialog has deleted message: %1").arg(ex.what()));
		return false;
	}
}

void removeDeletedMessage(ID userId, ID dialogId, ID messageId) {
	std::lock_guard lock(databaseMutex);
	try {
		storage.remove_all<DeletedMessage>(
			where(
				column<DeletedMessage>(&DeletedMessage::userId) == userId and
				column<DeletedMessage>(&DeletedMessage::dialogId) == dialogId and
				column<DeletedMessage>(&DeletedMessage::messageId) == messageId
			)
		);
	} catch (std::exception &ex) {
		LOG(("Failed to remove deleted message: %1").arg(ex.what()));
	}
}

void clearDeletedMessages(ID userId, ID dialogId, ID topicId) {
	std::lock_guard lock(databaseMutex);
	try {
		storage.remove_all<DeletedMessage>(
			where(
				column<DeletedMessage>(&DeletedMessage::userId) == userId and
				column<DeletedMessage>(&DeletedMessage::dialogId) == dialogId and
				(column<DeletedMessage>(&DeletedMessage::topicId) == topicId or topicId == 0)
			)
		);
	} catch (std::exception &) {
	}
}

template<typename T>
std::vector<T> getAllT() {
	std::lock_guard lock(databaseMutex);
	try {
		return storage.get_all<T>();
	} catch (std::exception &ex) {
		LOG(("Failed to get all: %1").arg(ex.what()));
		return {};
	}
}

std::vector<RegexFilter> getAllRegexFilters() {
	return getAllT<RegexFilter>();
}

std::vector<RegexFilterGlobalExclusion> getAllFiltersExclusions() {
	return getAllT<RegexFilterGlobalExclusion>();
}

std::vector<RegexFilter> getExcludedByDialogId(ID dialogId) {
	std::lock_guard lock(databaseMutex);
	try {
		return storage.get_all<RegexFilter>(
			where(in(&RegexFilter::id,
					 storage.select(columns(&RegexFilterGlobalExclusion::filterId),
									where(is_equal(&RegexFilterGlobalExclusion::dialogId, dialogId))
					 )
			))
		);
	} catch (std::exception &ex) {
		LOG(("Failed to get excluded by dialog id: %1").arg(ex.what()));
		return {};
	}
}

int getCount() {
	std::lock_guard lock(databaseMutex);
	try {
		return storage.count<RegexFilter>();
	} catch (std::exception &ex) {
		LOG(("Failed to get count: %1").arg(ex.what()));
		return 0;
	}
}

RegexFilter getById(std::vector<char> id) {
	std::lock_guard lock(databaseMutex);
	try {
		return storage.get<RegexFilter>(
			where(column<RegexFilter>(&RegexFilter::id) == std::move(id))
		);
	} catch (std::exception &ex) {
		LOG(("Failed to get filters by id: %1").arg(ex.what()));
		return {};
	}
}

std::vector<RegexFilter> getShared() {
	std::lock_guard lock(databaseMutex);
	try {
		return storage.get_all<RegexFilter>(
			where(is_null(column<RegexFilter>(&RegexFilter::dialogId)))
		);
	} catch (std::exception &ex) {
		LOG(("Failed to get shared filters: %1").arg(ex.what()));
		return {};
	}
}

std::vector<RegexFilter> getByDialogId(ID dialogId) {
	std::lock_guard lock(databaseMutex);
	try {
		return storage.get_all<RegexFilter>(
			where(column<RegexFilter>(&RegexFilter::dialogId) == dialogId)
		);
	} catch (std::exception &ex) {
		LOG(("Failed to get filters by dialog id: %1").arg(ex.what()));
		return {};
	}
}

void addRegexFilter(const RegexFilter &filter) {
	std::lock_guard lock(databaseMutex);
	auto began = false;
	try {
		storage.begin_transaction();
		began = true;
		storage.replace(filter); // we're using replace as we set std::vector<char> as primary key
		storage.commit();
		began = false;
	} catch (std::exception &ex) {
		if (began) {
			try {
				storage.rollback();
			} catch (...) {
			}
		}
		LOG(("Failed to save regex filter for some reason: %1").arg(ex.what()));
	}
}

void addRegexExclusion(const RegexFilterGlobalExclusion &exclusion) {
	std::lock_guard lock(databaseMutex);
	auto began = false;
	try {
		storage.begin_transaction();
		began = true;
		storage.insert(exclusion);
		storage.commit();
		began = false;
	} catch (std::exception &ex) {
		if (began) {
			try {
				storage.rollback();
			} catch (...) {
			}
		}
		LOG(("Failed to save regex filter exclusion for some reason: %1").arg(ex.what()));
	}
}

void updateRegexFilter(const RegexFilter &filter) {
	std::lock_guard lock(databaseMutex);
	try {
		storage.update_all(
			set(
				c(&RegexFilter::text) = filter.text,
				c(&RegexFilter::enabled) = filter.enabled,
				c(&RegexFilter::reversed) = filter.reversed,
				c(&RegexFilter::caseInsensitive) = filter.caseInsensitive,
				c(&RegexFilter::dialogId) = filter.dialogId
			),
			where(c(&RegexFilter::id) == filter.id)
		);
	} catch (std::exception &ex) {
		LOG(("Failed to update regex filter for some reason: %1").arg(ex.what()));
	}
}

void deleteFilter(const std::vector<char> &id) {
	std::lock_guard lock(databaseMutex);
	try {
		storage.remove_all<RegexFilter>(
			where(column<RegexFilter>(&RegexFilter::id) == id)
		);
	} catch (std::exception &ex) {
		LOG(("Failed to delete regex filter for some reason: %1").arg(ex.what()));
	}
}

void deleteExclusionsByFilterId(const std::vector<char> &id) {
	std::lock_guard lock(databaseMutex);
	try {
		storage.remove_all<RegexFilterGlobalExclusion>(
			where(column<RegexFilterGlobalExclusion>(&RegexFilterGlobalExclusion::filterId) == id)
		);
	} catch (std::exception &ex) {
		LOG(("Failed to delete regex filter exclusion by filter id for some reason: %1").arg(ex.what()));
	}
}

void deleteExclusion(ID dialogId, std::vector<char> filterId) {
	std::lock_guard lock(databaseMutex);
	try {
		storage.remove_all<RegexFilterGlobalExclusion>(
			where(column<RegexFilterGlobalExclusion>(&RegexFilterGlobalExclusion::filterId) == filterId and
				column<RegexFilterGlobalExclusion>(&RegexFilterGlobalExclusion::dialogId) == dialogId
			)
		);
	} catch (std::exception &ex) {
		LOG(("Failed to delete regex filter exclusion for some reason: %1").arg(ex.what()));
	}
}

void deleteAllFilters() {
	std::lock_guard lock(databaseMutex);
	try {
		storage.remove_all<RegexFilter>();
	} catch (std::exception &ex) {
		LOG(("Failed to delete all regex filter for some reason: %1").arg(ex.what()));
	}
}

void deleteAllExclusions() {
	std::lock_guard lock(databaseMutex);
	try {
		storage.remove_all<RegexFilterGlobalExclusion>();
	} catch (std::exception &ex) {
		LOG(("Failed to delete all regex filter exclusions for some reason: %1").arg(ex.what()));
	}
}

bool hasFilters() {
	std::lock_guard lock(databaseMutex);
	try {
		return !storage.select(
			columns(column<RegexFilter>(&RegexFilter::id)),
			limit(1)
		).empty();
	} catch (std::exception &ex) {
		LOG(("Failed to check if there's any filters: %1").arg(ex.what()));
		return false;
	}
}

bool hasPerDialogFilters() {
	std::lock_guard lock(databaseMutex);
	try {
		return
			!storage.select(
				columns(column<RegexFilter>(&RegexFilter::id)),
				where(is_not_null(column<RegexFilter>(&RegexFilter::dialogId))),
				limit(1)
			).empty() ||
			!storage.select(
				columns(column<RegexFilterGlobalExclusion>(&RegexFilterGlobalExclusion::fakeId)),
				limit(1)
			).empty();
	} catch (std::exception &ex) {
		LOG(("Failed to check if there's any filters: %1").arg(ex.what()));
		return false;
	}
}

namespace Monitor {

std::vector<MonitorTarget> getAllMonitorTargets(ID userId) {
	try {
		return storage.get_all<MonitorTarget>(
			where(c(&MonitorTarget::userId) == userId));
	} catch (std::exception &ex) {
		LOG(("Failed to get monitor targets: %1").arg(ex.what()));
		return {};
	}
}

std::optional<MonitorTarget> getMonitorTarget(ID userId, ID peerId, ID topicId) {
	try {
		auto rows = storage.get_all<MonitorTarget>(
			where(
				c(&MonitorTarget::userId) == userId &&
				c(&MonitorTarget::peerId) == peerId &&
				c(&MonitorTarget::topicId) == topicId),
			limit(1));
		if (rows.empty()) {
			return std::nullopt;
		}
		return rows.front();
	} catch (std::exception &ex) {
		LOG(("Failed to get monitor target: %1").arg(ex.what()));
		return std::nullopt;
	}
}

void upsertMonitorTarget(const MonitorTarget &target) {
	try {
		auto existing = getMonitorTarget(target.userId, target.peerId, target.topicId);
		if (existing.has_value()) {
			auto updated = *existing;
			updated.enabled = target.enabled;
			updated.mediaTypes = target.mediaTypes;
			storage.update(updated);
		} else {
			storage.insert(target);
		}
	} catch (std::exception &ex) {
		LOG(("Failed to upsert monitor target: %1").arg(ex.what()));
	}
}

void removeMonitorTarget(ID userId, ID peerId, ID topicId) {
	try {
		storage.remove_all<MonitorTarget>(
			where(
				c(&MonitorTarget::userId) == userId &&
				c(&MonitorTarget::peerId) == peerId &&
				c(&MonitorTarget::topicId) == topicId));
	} catch (std::exception &ex) {
		LOG(("Failed to remove monitor target: %1").arg(ex.what()));
	}
}

void clearMonitorFiles(ID userId) {
	try {
		storage.remove_all<MonitorFile>(
			where(c(&MonitorFile::userId) == userId));
	} catch (std::exception &ex) {
		LOG(("Failed to clear monitor files: %1").arg(ex.what()));
	}
}

bool hasMonitorFile(ID userId, ID mediaId, const std::string &type) {
	try {
		return !storage.select(
			columns(&MonitorFile::fakeId),
			where(
				c(&MonitorFile::userId) == userId &&
				c(&MonitorFile::mediaId) == mediaId &&
				c(&MonitorFile::type) == type),
			limit(1)).empty();
	} catch (std::exception &ex) {
		LOG(("Failed to check monitor file: %1").arg(ex.what()));
		return false;
	}
}

std::optional<MonitorFile> getMonitorFile(ID userId, ID mediaId, const std::string &type) {
	try {
		// Skipped rows are bookkeeping (duplicates, deletion markers):
		// the dedup/repair lookups must only see real archive rows.
		auto rows = storage.get_all<MonitorFile>(
			where(
				c(&MonitorFile::userId) == userId &&
				c(&MonitorFile::mediaId) == mediaId &&
				c(&MonitorFile::type) == type &&
				c(&MonitorFile::status) != int(MonitorFileStatus::skipped)),
			order_by(&MonitorFile::fakeId).desc(),
			limit(1));
		if (rows.empty()) {
			return std::nullopt;
		}
		return rows.front();
	} catch (std::exception &ex) {
		LOG(("Failed to get monitor file: %1").arg(ex.what()));
		return std::nullopt;
	}
}

std::optional<MonitorFile> getMonitorFileById(ID userId, ID rowId) {
	try {
		auto rows = storage.get_all<MonitorFile>(
			where(
				c(&MonitorFile::userId) == userId &&
				c(&MonitorFile::fakeId) == rowId),
			limit(1));
		if (rows.empty()) {
			return std::nullopt;
		}
		return rows.front();
	} catch (std::exception &ex) {
		LOG(("Failed to get monitor file by id: %1").arg(ex.what()));
		return std::nullopt;
	}
}

std::optional<ID> addMonitorFile(const MonitorFile &file) {
	try {
		return storage.insert(file);
	} catch (std::exception &ex) {
		LOG(("Failed to add monitor file: %1").arg(ex.what()));
		return std::nullopt;
	}
}

void updateMonitorFile(const MonitorFile &file) {
	try {
		storage.update(file);
	} catch (std::exception &ex) {
		LOG(("Failed to update monitor file: %1").arg(ex.what()));
	}
}

std::optional<int> getLatestFileVersion(ID userId, ID peerId, int messageId) {
	try {
		auto rows = storage.select(
			columns(&MonitorFile::version),
			where(
				c(&MonitorFile::userId) == userId &&
				c(&MonitorFile::peerId) == peerId &&
				c(&MonitorFile::messageId) == messageId),
			order_by(&MonitorFile::version).desc(),
			limit(1));
		if (rows.empty()) {
			return 0;
		}
		return std::get<0>(rows.front());
	} catch (std::exception &ex) {
		LOG(("Failed to get latest monitor file version: %1").arg(ex.what()));
		return std::nullopt;
	}
}

std::vector<MonitorFile> getMonitorFiles(ID userId, int limitRows) {
	try {
		return storage.get_all<MonitorFile>(
			where(c(&MonitorFile::userId) == userId),
			order_by(&MonitorFile::fakeId).desc(),
			limit(limitRows));
	} catch (std::exception &ex) {
		LOG(("Failed to get monitor files: %1").arg(ex.what()));
		return {};
	}
}

std::vector<MonitorFile> getMonitorReportFiles(
		const std::vector<ID> &userIds,
		int totalLimit,
		int perPeerReserve) {
	auto result = std::vector<MonitorFile>();
	if (userIds.empty() || totalLimit <= 0) {
		return result;
	}
	try {
		auto seenFakeIds = std::set<ID>();
		const auto perAccount = std::max(
			perPeerReserve,
			totalLimit / int(userIds.size()));
		for (const auto uid : userIds) {
			auto batch = storage.get_all<MonitorFile>(
				where(c(&MonitorFile::userId) == uid),
				order_by(&MonitorFile::fakeId).desc(),
				limit(perAccount));
			auto peerCounts = std::map<ID, int>();
			for (const auto &row : batch) {
				if (seenFakeIds.insert(row.fakeId).second) {
					++peerCounts[row.peerId];
					result.push_back(row);
				}
			}
			// If this account has more rows than perAccount, make sure
			// quiet chats are not starved out of the report.
			if (int(batch.size()) >= perAccount && perPeerReserve > 0) {
				const auto peers = storage.select(
					columns(&MonitorFile::peerId),
					where(c(&MonitorFile::userId) == uid),
					group_by(&MonitorFile::peerId));
				for (const auto &peerRow : peers) {
					const auto peerId = std::get<0>(peerRow);
					if (peerCounts[peerId] >= perPeerReserve) {
						continue;
					}
					auto extra = storage.get_all<MonitorFile>(
						where(
							c(&MonitorFile::userId) == uid &&
							c(&MonitorFile::peerId) == peerId),
						order_by(&MonitorFile::fakeId).desc(),
						limit(perPeerReserve));
					for (const auto &row : extra) {
						if (seenFakeIds.insert(row.fakeId).second) {
							result.push_back(row);
						}
					}
				}
			}
		}
		std::sort(
			result.begin(),
			result.end(),
			[](const MonitorFile &a, const MonitorFile &b) {
				return a.fakeId > b.fakeId;
			});
	} catch (std::exception &ex) {
		LOG(("Failed to get monitor report files: %1").arg(ex.what()));
	}
	return result;
}

MonitorFilePage getMonitorFilesPage(
		ID userId,
		const MonitorFileFilter &filter,
		ID beforeFakeId,
		int limitRows) {
	// Keyset pagination on fakeId with a rolling window: every batch is
	// an index-ordered scan, matching rows are kept until the page is
	// full. Filtering in memory keeps a single code path for all the
	// optional filter combinations.
	constexpr auto kBatchSize = 500;
	constexpr auto kMaxScanned = 20000;
	auto result = MonitorFilePage();
	auto cursor = beforeFakeId > 0
		? beforeFakeId
		: std::numeric_limits<ID>::max();
	auto scanned = 0;
	try {
		while (int(result.rows.size()) < limitRows
			&& scanned < kMaxScanned) {
			auto rows = storage.get_all<MonitorFile>(
				where(
					c(&MonitorFile::userId) == userId &&
					c(&MonitorFile::fakeId) < cursor),
				order_by(&MonitorFile::fakeId).desc(),
				limit(kBatchSize));
			if (rows.empty()) {
				result.endReached = true;
				break;
			}
			scanned += int(rows.size());
			for (auto &row : rows) {
				cursor = row.fakeId;
				if (filter.peerId != 0 && row.peerId != filter.peerId) {
					continue;
				}
				if (!filter.type.empty() && row.type != filter.type) {
					continue;
				}
				if (filter.status >= 0 && row.status != filter.status) {
					continue;
				}
				if (filter.minVersion > 0 && row.version < filter.minVersion) {
					continue;
				}
				if (filter.deletedOnly && row.deletedDate == 0) {
					continue;
				}
				if (filter.duplicateOnly
					&& (row.status != int(MonitorFileStatus::skipped)
						|| row.filePath.empty())) {
					continue;
				}
				result.rows.push_back(row);
				if (int(result.rows.size()) >= limitRows) {
					break;
				}
			}
		}
	} catch (std::exception &ex) {
		LOG(("Failed to get monitor file page: %1").arg(ex.what()));
		result.endReached = true;
	}
	result.nextFakeId = result.endReached ? 0 : cursor;
	return result;
}

std::vector<MonitorFile> getMonitorVersions(ID userId, ID peerId, int messageId) {
	try {
		return storage.get_all<MonitorFile>(
			where(
				c(&MonitorFile::userId) == userId &&
				c(&MonitorFile::peerId) == peerId &&
				c(&MonitorFile::messageId) == messageId),
			order_by(&MonitorFile::version));
	} catch (std::exception &ex) {
		LOG(("Failed to get monitor file versions: %1").arg(ex.what()));
		return {};
	}
}

std::vector<MonitorTargetStats> getTargetStats(ID userId) {
	try {
		auto result = std::vector<MonitorTargetStats>();
		// Aggregate per (peerId, topicId): a forum mixing chat-level and
		// topic-level targets shows each row its own scope, the chat
		// totals are summed up by the caller.
		using Key = std::pair<ID, ID>;
		auto done = std::map<Key, std::pair<int, int64>>();
		auto doneRows = storage.select(
			columns(
				&MonitorFile::peerId,
				&MonitorFile::topicId,
				count(&MonitorFile::fakeId),
				sum(&MonitorFile::fileSize)),
			where(
				c(&MonitorFile::userId) == userId &&
				c(&MonitorFile::status) == int(MonitorFileStatus::done)),
			group_by(&MonitorFile::peerId, &MonitorFile::topicId));
		for (auto &row : doneRows) {
			auto bytes = int64(0);
			if (const auto &sumBytes = std::get<3>(row)) {
				bytes = int64(*sumBytes);
			}
			done.emplace(
				Key{ std::get<0>(row), std::get<1>(row) },
				std::make_pair(std::get<2>(row), bytes));
		}
		auto failedRows = storage.select(
			columns(
				&MonitorFile::peerId,
				&MonitorFile::topicId,
				count(&MonitorFile::fakeId)),
			where(
				c(&MonitorFile::userId) == userId &&
				c(&MonitorFile::status) == int(MonitorFileStatus::failed)),
			group_by(&MonitorFile::peerId, &MonitorFile::topicId));
		auto failed = std::map<Key, int>();
		for (auto &row : failedRows) {
			failed.emplace(
				Key{ std::get<0>(row), std::get<1>(row) },
				std::get<2>(row));
		}
		for (const auto &[key, doneStats] : done) {
			auto stats = MonitorTargetStats();
			stats.peerId = key.first;
			stats.topicId = key.second;
			stats.doneCount = doneStats.first;
			stats.doneBytes = doneStats.second;
			const auto it = failed.find(key);
			stats.failedCount = (it != failed.end()) ? it->second : 0;
			failed.erase(key);
			result.push_back(stats);
		}
		for (const auto &[key, failedCount] : failed) {
			auto stats = MonitorTargetStats();
			stats.peerId = key.first;
			stats.topicId = key.second;
			stats.failedCount = failedCount;
			result.push_back(stats);
		}
		return result;
	} catch (std::exception &ex) {
		LOG(("Failed to get target stats: %1").arg(ex.what()));
		return {};
	}
}

MonitorGlobalStats getGlobalStats(ID userId, int dayStart) {
	auto stats = MonitorGlobalStats();
	try {
		auto totalRows = storage.select(
			columns(
				count(&MonitorFile::fakeId),
				sum(&MonitorFile::fileSize)),
			where(
				c(&MonitorFile::userId) == userId &&
				c(&MonitorFile::status) == int(MonitorFileStatus::done)));
		if (!totalRows.empty()) {
			stats.totalCount = std::get<0>(totalRows.front());
			if (const auto &bytes = std::get<1>(totalRows.front())) {
				stats.totalBytes = int64(*bytes);
			}
		}
		auto todayRows = storage.select(
			columns(
				count(&MonitorFile::fakeId),
				sum(&MonitorFile::fileSize)),
			where(
				c(&MonitorFile::userId) == userId &&
				c(&MonitorFile::status) == int(MonitorFileStatus::done) &&
				c(&MonitorFile::downloadedDate) >= dayStart));
		if (!todayRows.empty()) {
			stats.todayCount = std::get<0>(todayRows.front());
			if (const auto &bytes = std::get<1>(todayRows.front())) {
				stats.todayBytes = int64(*bytes);
			}
		}
		auto failedRows = storage.select(
			columns(count(&MonitorFile::fakeId)),
			where(
				c(&MonitorFile::userId) == userId &&
				c(&MonitorFile::status) == int(MonitorFileStatus::failed)));
		if (!failedRows.empty()) {
			stats.failedCount = std::get<0>(failedRows.front());
		}
		auto deletedRows = storage.select(
			columns(count(&MonitorFile::fakeId)),
			where(
				c(&MonitorFile::userId) == userId &&
				c(&MonitorFile::deletedDate) > 0));
		if (!deletedRows.empty()) {
			stats.deletedCount = std::get<0>(deletedRows.front());
		}
	} catch (std::exception &ex) {
		LOG(("Failed to get global stats: %1").arg(ex.what()));
	}
	return stats;
}

void addMonitorEvent(const MonitorEvent &event) {
	constexpr auto kMaxEvents = 500;
	// Trimming scans the table, so only do it once in a while; the cap
	// is soft and can lag a little behind.
	static auto sinceTrim = 0;
	try {
		storage.insert(event);
		if (++sinceTrim < 32) {
			return;
		}
		sinceTrim = 0;
		const auto keep = storage.select(&MonitorEvent::fakeId,
			order_by(&MonitorEvent::fakeId).desc(),
			limit(kMaxEvents));
		if (keep.size() >= kMaxEvents) {
			const auto minKeep = *std::min_element(keep.begin(), keep.end());
			storage.remove_all<MonitorEvent>(
				where(c(&MonitorEvent::fakeId) < minKeep));
		}
	} catch (std::exception &ex) {
		LOG(("Failed to add monitor event: %1").arg(ex.what()));
	}
}

void failPendingMonitorFiles(ID userId) {
	try {
		storage.update_all(
			set(
				c(&MonitorFile::status) = int(MonitorFileStatus::failed),
				c(&MonitorFile::errorInfo) = "interrupted by app exit",
				// Anchor the retry cooldown at the interruption, not at
				// the row creation: these rows are failed as of now.
				c(&MonitorFile::downloadedDate) = base::unixtime::now()),
			where(
				c(&MonitorFile::userId) == userId &&
				c(&MonitorFile::status) == int(MonitorFileStatus::pending)));
	} catch (std::exception &ex) {
		LOG(("Failed to fail pending monitor files: %1").arg(ex.what()));
	}
}

void markMonitorFilesDeleted(
		ID userId,
		ID peerId,
		int messageId,
		int deletedDate,
		const std::string &caption) {
	try {
		// One UPDATE for every row of the message (all versions plus any
		// duplicate rows); a purge-sized delete storm stays linear in
		// single statements instead of per-row read-modify-write.
		storage.update_all(
			set(
				c(&MonitorFile::deletedDate) = deletedDate,
				c(&MonitorFile::caption) = caption),
			where(
				c(&MonitorFile::userId) == userId &&
				c(&MonitorFile::peerId) == peerId &&
				c(&MonitorFile::messageId) == messageId));
	} catch (std::exception &ex) {
		LOG(("Failed to mark monitor files deleted: %1").arg(ex.what()));
	}
}

bool hasMonitorMessageRows(ID userId, ID peerId, int messageId) {
	try {
		// Any row at all (archive, duplicate or an earlier marker - the
		// marker itself blocks a second marker on repeated events).
		auto rows = storage.get_all<MonitorFile>(
			where(
				c(&MonitorFile::userId) == userId &&
				c(&MonitorFile::peerId) == peerId &&
				c(&MonitorFile::messageId) == messageId),
			limit(1));
		return !rows.empty();
	} catch (std::exception &ex) {
		LOG(("Failed to check monitor message rows: %1").arg(ex.what()));
		return true; // fail closed: never stack markers on errors
	}
}

bool hasMonitorDuplicateRow(
		ID userId,
		ID mediaId,
		const std::string &type,
		int messageId) {
	try {
		// Duplicate rows: skipped status with a path pointing at the
		// first-seen file. Markers never collide here: the WHERE also
		// matches on this message, and markers belong to messages that
		// were deleted without any archive - they are not re-triggered.
		auto rows = storage.get_all<MonitorFile>(
			where(
				c(&MonitorFile::userId) == userId &&
				c(&MonitorFile::mediaId) == mediaId &&
				c(&MonitorFile::type) == type &&
				c(&MonitorFile::messageId) == messageId &&
				c(&MonitorFile::status) == int(MonitorFileStatus::skipped)),
			limit(1));
		return !rows.empty();
	} catch (std::exception &ex) {
		LOG(("Failed to check monitor duplicate row: %1").arg(ex.what()));
		return true; // fail closed: never stack duplicate rows on errors
	}
}

void updateMonitorDuplicatePaths(const std::string &from, const std::string &to) {
	try {
		storage.update_all(
			set(c(&MonitorFile::filePath) = to),
			where(
				c(&MonitorFile::status) == int(MonitorFileStatus::skipped) &&
				c(&MonitorFile::filePath) == from));
	} catch (std::exception &ex) {
		LOG(("Failed to update monitor duplicate paths: %1").arg(ex.what()));
	}
}

std::vector<MonitorEvent> getMonitorEvents(ID userId, int limitRows) {
	try {
		return storage.get_all<MonitorEvent>(
			where(c(&MonitorEvent::userId) == userId),
			order_by(&MonitorEvent::fakeId).desc(),
			limit(limitRows));
	} catch (std::exception &ex) {
		LOG(("Failed to get monitor events: %1").arg(ex.what()));
		return {};
	}
}

}

}
