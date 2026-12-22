#include "database.hpp"

#include <stdexcept>
#include <memory>

namespace leasing {
namespace {
struct StatementDeleter {
    void operator()(sqlite3_stmt* statement) const { sqlite3_finalize(statement); }
};
using Statement = std::unique_ptr<sqlite3_stmt, StatementDeleter>;

Statement prepare(sqlite3* db, const std::string& sql) {
    sqlite3_stmt* raw = nullptr;
    if (sqlite3_prepare_v2(db, sql.c_str(), -1, &raw, nullptr) != SQLITE_OK) {
        throw std::runtime_error(sqlite3_errmsg(db));
    }
    return Statement(raw);
}
std::string columnText(sqlite3_stmt* stmt, int index) {
    const auto* value = sqlite3_column_text(stmt, index);
    return value ? reinterpret_cast<const char*>(value) : "";
}
}

Database::Database(const std::string& path) {
    if (sqlite3_open(path.c_str(), &db_) != SQLITE_OK) {
        const std::string message = db_ ? sqlite3_errmsg(db_) : "Не удалось открыть SQLite";
        if (db_) sqlite3_close(db_);
        db_ = nullptr;
        throw std::runtime_error(message);
    }
    sqlite3_busy_timeout(db_, 5000);
}

Database::~Database() {
    if (db_) sqlite3_close(db_);
}

void Database::execute(const std::string& sql) const {
    char* error = nullptr;
    if (sqlite3_exec(db_, sql.c_str(), nullptr, nullptr, &error) != SQLITE_OK) {
        std::string message = error ? error : sqlite3_errmsg(db_);
        sqlite3_free(error);
        throw std::runtime_error(message);
    }
}

void Database::initialize(const std::string& adminUsername,
                          const std::string& adminSalt,
                          const std::string& adminHash) {
    execute("PRAGMA foreign_keys = ON;");
    execute("CREATE TABLE IF NOT EXISTS users ("
            "id INTEGER PRIMARY KEY AUTOINCREMENT,"
            "username TEXT NOT NULL UNIQUE,"
            "password_salt TEXT NOT NULL,"
            "password_hash TEXT NOT NULL,"
            "role TEXT NOT NULL CHECK(role IN ('user','admin')),"
            "created_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP);");
    execute("CREATE TABLE IF NOT EXISTS sessions ("
            "id INTEGER PRIMARY KEY AUTOINCREMENT,"
            "user_id INTEGER NOT NULL REFERENCES users(id) ON DELETE CASCADE,"
            "token_hash TEXT NOT NULL UNIQUE,"
            "expires_at INTEGER NOT NULL,"
            "created_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP);");
    execute("CREATE TABLE IF NOT EXISTS calculations ("
            "id INTEGER PRIMARY KEY AUTOINCREMENT,"
            "user_id INTEGER NOT NULL REFERENCES users(id) ON DELETE CASCADE,"
            "mode TEXT NOT NULL, request_json TEXT NOT NULL, result_json TEXT NOT NULL,"
            "created_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP);");
    if (!usernameExists(adminUsername)) {
        createUser(adminUsername, adminSalt, adminHash, "admin");
    }
}

bool Database::usernameExists(const std::string& username) const {
    auto stmt = prepare(db_, "SELECT 1 FROM users WHERE username = ? LIMIT 1");
    sqlite3_bind_text(stmt.get(), 1, username.c_str(), -1, SQLITE_TRANSIENT);
    return sqlite3_step(stmt.get()) == SQLITE_ROW;
}

std::int64_t Database::createUser(const std::string& username,
                                  const std::string& salt,
                                  const std::string& hash,
                                  const std::string& role) {
    auto stmt = prepare(db_, "INSERT INTO users(username,password_salt,password_hash,role) VALUES(?,?,?,?)");
    sqlite3_bind_text(stmt.get(), 1, username.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt.get(), 2, salt.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt.get(), 3, hash.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt.get(), 4, role.c_str(), -1, SQLITE_TRANSIENT);
    if (sqlite3_step(stmt.get()) != SQLITE_DONE) throw std::runtime_error(sqlite3_errmsg(db_));
    return sqlite3_last_insert_rowid(db_);
}

std::optional<StoredUser> Database::findUser(const std::string& username) const {
    auto stmt = prepare(db_, "SELECT id,username,role,password_salt,password_hash FROM users WHERE username=?");
    sqlite3_bind_text(stmt.get(), 1, username.c_str(), -1, SQLITE_TRANSIENT);
    if (sqlite3_step(stmt.get()) != SQLITE_ROW) return std::nullopt;
    StoredUser user;
    user.info.id = sqlite3_column_int64(stmt.get(), 0);
    user.info.username = columnText(stmt.get(), 1);
    user.info.role = columnText(stmt.get(), 2);
    user.passwordSalt = columnText(stmt.get(), 3);
    user.passwordHash = columnText(stmt.get(), 4);
    return user;
}

void Database::createSession(std::int64_t userId, const std::string& tokenHash,
                             std::int64_t expiresAt) {
    auto stmt = prepare(db_, "INSERT INTO sessions(user_id,token_hash,expires_at) VALUES(?,?,?)");
    sqlite3_bind_int64(stmt.get(), 1, userId);
    sqlite3_bind_text(stmt.get(), 2, tokenHash.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt.get(), 3, expiresAt);
    if (sqlite3_step(stmt.get()) != SQLITE_DONE) throw std::runtime_error(sqlite3_errmsg(db_));
}

std::optional<UserInfo> Database::findSession(const std::string& tokenHash,
                                               std::int64_t now) const {
    auto stmt = prepare(db_, "SELECT u.id,u.username,u.role FROM sessions s "
                             "JOIN users u ON u.id=s.user_id WHERE s.token_hash=? AND s.expires_at>? LIMIT 1");
    sqlite3_bind_text(stmt.get(), 1, tokenHash.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt.get(), 2, now);
    if (sqlite3_step(stmt.get()) != SQLITE_ROW) return std::nullopt;
    UserInfo user;
    user.id = sqlite3_column_int64(stmt.get(), 0);
    user.username = columnText(stmt.get(), 1);
    user.role = columnText(stmt.get(), 2);
    return user;
}

void Database::revokeSession(const std::string& tokenHash) {
    auto stmt = prepare(db_, "DELETE FROM sessions WHERE token_hash=?");
    sqlite3_bind_text(stmt.get(), 1, tokenHash.c_str(), -1, SQLITE_TRANSIENT);
    if (sqlite3_step(stmt.get()) != SQLITE_DONE) throw std::runtime_error(sqlite3_errmsg(db_));
}

std::int64_t Database::addCalculation(std::int64_t userId, const std::string& mode,
                                      const std::string& requestJson,
                                      const std::string& resultJson) {
    auto stmt = prepare(db_, "INSERT INTO calculations(user_id,mode,request_json,result_json) VALUES(?,?,?,?)");
    sqlite3_bind_int64(stmt.get(), 1, userId);
    sqlite3_bind_text(stmt.get(), 2, mode.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt.get(), 3, requestJson.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt.get(), 4, resultJson.c_str(), -1, SQLITE_TRANSIENT);
    if (sqlite3_step(stmt.get()) != SQLITE_DONE) throw std::runtime_error(sqlite3_errmsg(db_));
    return sqlite3_last_insert_rowid(db_);
}

std::vector<HistoryEntry> Database::historyFor(std::int64_t userId) const {
    auto stmt = prepare(db_, "SELECT id,mode,request_json,result_json,created_at FROM calculations "
                             "WHERE user_id=? ORDER BY id DESC LIMIT 100");
    sqlite3_bind_int64(stmt.get(), 1, userId);
    std::vector<HistoryEntry> result;
    while (sqlite3_step(stmt.get()) == SQLITE_ROW) {
        HistoryEntry entry;
        entry.id = sqlite3_column_int64(stmt.get(), 0);
        entry.mode = columnText(stmt.get(), 1);
        entry.requestJson = columnText(stmt.get(), 2);
        entry.resultJson = columnText(stmt.get(), 3);
        entry.createdAt = columnText(stmt.get(), 4);
        result.push_back(std::move(entry));
    }
    return result;
}

std::vector<UserInfo> Database::listUsers() const {
    auto stmt = prepare(db_, "SELECT id,username,role FROM users ORDER BY id");
    std::vector<UserInfo> result;
    while (sqlite3_step(stmt.get()) == SQLITE_ROW) {
        UserInfo user;
        user.id = sqlite3_column_int64(stmt.get(), 0);
        user.username = columnText(stmt.get(), 1);
        user.role = columnText(stmt.get(), 2);
        result.push_back(std::move(user));
    }
    return result;
}

} // namespace leasing
