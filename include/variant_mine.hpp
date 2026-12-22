#pragma once

#include "task.hpp"

#include <cmath>
#include <stdexcept>
#include <string>

namespace leasing {

inline void validateCommon(double advancePercent, double annualRate,
                           int termMonths, double commission) {
    if (!std::isfinite(advancePercent) || advancePercent < 0.0 || advancePercent > 90.0) {
        throw std::invalid_argument("Аванс должен находиться в диапазоне от 0 до 90 процентов.");
    }
    if (!std::isfinite(annualRate) || annualRate < 0.0 || annualRate > 100.0) {
        throw std::invalid_argument("Годовая ставка должна находиться в диапазоне от 0 до 100 процентов.");
    }
    if (termMonths < 1 || termMonths > 600) {
        throw std::invalid_argument("Срок договора должен составлять от 1 до 600 месяцев.");
    }
    if (!std::isfinite(commission) || commission < 0.0 || commission > 1.0e12) {
        throw std::invalid_argument("Комиссия должна находиться в диапазоне от 0 до 1 000 000 000 000 рублей.");
    }
}

inline double calculateAnnuityPayment(double principal, double annualRate, int months) {
    if (!std::isfinite(principal) || principal <= 0.0 || months < 1) {
        throw std::invalid_argument("Некорректная финансируемая сумма или срок.");
    }
    const double monthlyRate = annualRate / 1200.0;
    if (monthlyRate == 0.0) {
        return principal / static_cast<double>(months);
    }
    const double denominator = 1.0 - std::pow(1.0 + monthlyRate, -months);
    if (denominator <= 0.0 || !std::isfinite(denominator)) {
        throw std::invalid_argument("Не удалось вычислить аннуитетный платеж.");
    }
    return principal * monthlyRate / denominator;
}

inline double calculateMaxFinancedAmount(double maxMonthlyPayment,
                                         double annualRate, int months) {
    if (!std::isfinite(maxMonthlyPayment) || maxMonthlyPayment <= 0.0 || months < 1) {
        throw std::invalid_argument("Некорректный лимит ежемесячного платежа или срок.");
    }
    const double monthlyRate = annualRate / 1200.0;
    if (monthlyRate == 0.0) {
        return maxMonthlyPayment * static_cast<double>(months);
    }
    return maxMonthlyPayment *
           (1.0 - std::pow(1.0 + monthlyRate, -months)) / monthlyRate;
}

inline LeasingResult calculateDirect(const DirectRequest& request) {
    validateCommon(request.advancePercent, request.annualRate,
                   request.termMonths, request.commission);
    if (!std::isfinite(request.propertyPrice) || request.propertyPrice <= 0.0 || request.propertyPrice > 1.0e12) {
        throw std::invalid_argument("Стоимость имущества должна быть больше 0 и не превышать 1 000 000 000 000 рублей.");
    }

    LeasingResult result;
    result.mode = "direct";
    result.propertyPrice = request.propertyPrice;
    result.advance = request.propertyPrice * request.advancePercent / 100.0;
    result.financedAmount = request.propertyPrice - result.advance;
    result.annualRate = request.annualRate;
    result.termMonths = request.termMonths;
    result.commission = request.commission;
    result.monthlyPayment = calculateAnnuityPayment(
        result.financedAmount, request.annualRate, request.termMonths);
    result.paymentSchedule.assign(static_cast<std::size_t>(request.termMonths),
                                   result.monthlyPayment);
    result.totalPayments = result.advance +
        result.monthlyPayment * request.termMonths + request.commission;
    result.overpayment = result.totalPayments - result.propertyPrice;
    return result;
}

inline LeasingResult calculateInverse(const InverseRequest& request) {
    validateCommon(request.advancePercent, request.annualRate,
                   request.termMonths, request.commission);
    if (!std::isfinite(request.maxMonthlyPayment) || request.maxMonthlyPayment <= 0.0 || request.maxMonthlyPayment > 1.0e12) {
        throw std::invalid_argument("Лимит ежемесячного платежа должен быть больше 0 и не превышать 1 000 000 000 000 рублей.");
    }

    LeasingResult result;
    result.mode = "inverse";
    result.financedAmount = calculateMaxFinancedAmount(
        request.maxMonthlyPayment, request.annualRate, request.termMonths);
    const double financedShare = 1.0 - request.advancePercent / 100.0;
    result.propertyPrice = result.financedAmount / financedShare;
    result.advance = result.propertyPrice * request.advancePercent / 100.0;
    result.monthlyPayment = request.maxMonthlyPayment;
    result.annualRate = request.annualRate;
    result.termMonths = request.termMonths;
    result.commission = request.commission;
    result.paymentSchedule.assign(static_cast<std::size_t>(request.termMonths),
                                   request.maxMonthlyPayment);
    result.totalPayments = result.advance +
        request.maxMonthlyPayment * request.termMonths + request.commission;
    result.overpayment = result.totalPayments - result.propertyPrice;
    return result;
}

} // namespace leasing
