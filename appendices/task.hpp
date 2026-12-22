#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace leasing {

struct DirectRequest {
    double propertyPrice{};
    double advancePercent{};
    double annualRate{};
    int termMonths{};
    double commission{};
};

struct InverseRequest {
    double maxMonthlyPayment{};
    double advancePercent{};
    double annualRate{};
    int termMonths{};
    double commission{};
};

struct LeasingResult {
    std::string mode;
    double propertyPrice{};
    double advance{};
    double financedAmount{};
    double monthlyPayment{};
    double totalPayments{};
    double overpayment{};
    double commission{};
    double annualRate{};
    int termMonths{};
    std::vector<double> paymentSchedule;
};

struct UserInfo {
    std::int64_t id{};
    std::string username;
    std::string role;
};

struct StoredUser {
    UserInfo info;
    std::string passwordSalt;
    std::string passwordHash;
};

struct HistoryEntry {
    std::int64_t id{};
    std::string mode;
    std::string requestJson;
    std::string resultJson;
    std::string createdAt;
};

} // namespace leasing
