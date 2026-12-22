#pragma once

#include "task.hpp"
#include <sqlite3.h>
#include <optional>
#include <string>
#include <vector>

namespace leasing {

class Database {
public:
    explicit Database(const std::string& path);
    ~Database();
    Database(const Database&) = delete;
    Database& operator=(const Database&) = delete;

    void initialize(const std::string& adminUsername,
                    const std::string& adminSalt,
                    const std::string& adminHash);
    bool usernameExists(const std::string& username) const;
    std::int64_t createUser(const std::string& username,
                            const std::string& salt,
                            const std::string& hash,
                            const std::string& role = "user");
    std::optional<StoredUser> findUser(const std::string& username) const;
    void createSession(std::int64_t userId, const std::string& tokenHash,
                       std::int64_t expiresAt);
    std::optional<UserInfo> findSession(const std::string& tokenHash,
                                        std::int64_t now) const;
    void revokeSession(const std::string& tokenHash);
    std::int64_t addCalculation(std::int64_t userId, const std::string& mode,
                                const std::string& requestJson,
                                const std::string& resultJson);
    std::vector<HistoryEntry> historyFor(std::int64_t userId) const;
    std::vector<UserInfo> listUsers() const;

private:
    sqlite3* db_{};
    void execute(const std::string& sql) const;
};

} // namespace leasing
