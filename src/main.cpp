#include <boost/json/src.hpp>
#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <boost/beast/http.hpp>

#include "database.hpp"
#include "variant_mine.hpp"

#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <openssl/sha.h>

#include <array>
#include <chrono>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <regex>
#include <sstream>
#include <stdexcept>
#include <string>

namespace beast = boost::beast;
namespace http = beast::http;
namespace net = boost::asio;
using tcp = net::ip::tcp;
namespace json = boost::json;
using namespace leasing;

namespace {
constexpr int kPbkdf2Iterations = 120000;
constexpr int kSessionLifetimeSeconds = 8 * 60 * 60;

std::string envOr(const char* name, const std::string& fallback) {
    const char* value = std::getenv(name);
    return value && *value ? value : fallback;
}

std::string toHex(const unsigned char* data, std::size_t length) {
    static constexpr char digits[] = "0123456789abcdef";
    std::string result(length * 2, '0');
    for (std::size_t i = 0; i < length; ++i) {
        result[2 * i] = digits[data[i] >> 4];
        result[2 * i + 1] = digits[data[i] & 0x0F];
    }
    return result;
}

std::string randomHex(std::size_t byteCount) {
    std::vector<unsigned char> bytes(byteCount);
    if (RAND_bytes(bytes.data(), static_cast<int>(bytes.size())) != 1) {
        throw std::runtime_error("Не удалось получить криптографически стойкие случайные данные.");
    }
    return toHex(bytes.data(), bytes.size());
}

std::vector<unsigned char> fromHex(const std::string& value) {
    if (value.size() % 2 != 0) throw std::runtime_error("Некорректное hex-значение.");
    std::vector<unsigned char> result(value.size() / 2);
    auto nibble = [](char c) -> unsigned char {
        if (c >= '0' && c <= '9') return static_cast<unsigned char>(c - '0');
        if (c >= 'a' && c <= 'f') return static_cast<unsigned char>(c - 'a' + 10);
        if (c >= 'A' && c <= 'F') return static_cast<unsigned char>(c - 'A' + 10);
        throw std::runtime_error("Некорректное hex-значение.");
    };
    for (std::size_t i = 0; i < result.size(); ++i) {
        result[i] = static_cast<unsigned char>((nibble(value[2 * i]) << 4) | nibble(value[2 * i + 1]));
    }
    return result;
}

std::string passwordHash(const std::string& password, const std::string& saltHex) {
    const auto salt = fromHex(saltHex);
    std::array<unsigned char, 32> output{};
    if (PKCS5_PBKDF2_HMAC(password.c_str(), static_cast<int>(password.size()),
                          salt.data(), static_cast<int>(salt.size()), kPbkdf2Iterations,
                          EVP_sha256(), static_cast<int>(output.size()), output.data()) != 1) {
        throw std::runtime_error("Не удалось вычислить хеш пароля.");
    }
    return toHex(output.data(), output.size());
}

std::string sha256Hex(const std::string& value) {
    std::array<unsigned char, SHA256_DIGEST_LENGTH> digest{};
    SHA256(reinterpret_cast<const unsigned char*>(value.data()), value.size(), digest.data());
    return toHex(digest.data(), digest.size());
}

bool secureEqual(const std::string& left, const std::string& right) {
    if (left.size() != right.size()) return false;
    return CRYPTO_memcmp(left.data(), right.data(), left.size()) == 0;
}

std::int64_t nowSeconds() {
    return std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

json::object errorBody(const std::string& message) {
    return json::object{{"ok", false}, {"error", message}};
}

http::response<http::string_body> makeResponse(http::status status,
                                               unsigned version,
                                               const json::value& body) {
    http::response<http::string_body> response{status, version};
    response.set(http::field::server, "LeasingCalculatorAPI/1.0");
    response.set(http::field::content_type, "application/json; charset=utf-8");
    response.set("Access-Control-Allow-Origin", "*");
    response.set("Access-Control-Allow-Headers", "Content-Type, Authorization");
    response.set("Access-Control-Allow-Methods", "GET, POST, OPTIONS");
    response.set("X-Content-Type-Options", "nosniff");
    response.keep_alive(false);
    response.body() = json::serialize(body);
    response.prepare_payload();
    return response;
}

http::response<http::string_body> makeEmptyResponse(http::status status,
                                                    unsigned version) {
    http::response<http::string_body> response{status, version};
    response.set(http::field::server, "LeasingCalculatorAPI/1.0");
    response.set("Access-Control-Allow-Origin", "*");
    response.set("Access-Control-Allow-Headers", "Content-Type, Authorization");
    response.set("Access-Control-Allow-Methods", "GET, POST, OPTIONS");
    response.keep_alive(false);
    response.prepare_payload();
    return response;
}

const json::value& requireField(const json::object& object, const std::string& key) {
    const auto it = object.find(key);
    if (it == object.end()) throw std::invalid_argument("Отсутствует обязательное поле: " + key);
    return it->value();
}

double requireNumber(const json::object& object, const std::string& key) {
    const auto& value = requireField(object, key);
    if (!value.is_number()) throw std::invalid_argument("Поле " + key + " должно быть числом.");
    const double number = value.to_number<double>();
    if (!std::isfinite(number)) throw std::invalid_argument("Поле " + key + " должно быть конечным числом.");
    return number;
}

int requireInteger(const json::object& object, const std::string& key) {
    const double number = requireNumber(object, key);
    if (std::floor(number) != number || number < 1 || number > 600) {
        throw std::invalid_argument("Поле " + key + " должно быть целым числом от 1 до 600.");
    }
    return static_cast<int>(number);
}

std::string requireString(const json::object& object, const std::string& key) {
    const auto& value = requireField(object, key);
    if (!value.is_string()) throw std::invalid_argument("Поле " + key + " должно быть строкой.");
    return std::string(value.as_string().c_str());
}

json::object resultToJson(const LeasingResult& result) {
    json::array schedule;
    for (const double payment : result.paymentSchedule) schedule.emplace_back(payment);
    return json::object{
        {"mode", result.mode},
        {"property_price", result.propertyPrice},
        {"advance", result.advance},
        {"financed_amount", result.financedAmount},
        {"monthly_payment", result.monthlyPayment},
        {"total_payments", result.totalPayments},
        {"overpayment", result.overpayment},
        {"commission", result.commission},
        {"annual_rate", result.annualRate},
        {"term_months", result.termMonths},
        {"payment_schedule", std::move(schedule)}
    };
}

json::object userToJson(const UserInfo& user) {
    return json::object{{"id", user.id}, {"username", user.username}, {"role", user.role}};
}

std::optional<std::string> bearerToken(const http::request<http::string_body>& request) {
    const auto value = request[http::field::authorization];
    const std::string header(value.data(), value.size());
    const std::string prefix = "Bearer ";
    if (header.rfind(prefix, 0) != 0 || header.size() <= prefix.size()) return std::nullopt;
    return header.substr(prefix.size());
}

http::response<http::string_body> handleRequest(
    const http::request<http::string_body>& request, Database& database) {
    const std::string path(request.target().data(), request.target().size());
    const auto method = request.method();
    const unsigned version = request.version();

    try {
        if (method == http::verb::options) return makeEmptyResponse(http::status::no_content, version);

        if (path == "/api/health") {
            if (method != http::verb::get) return makeResponse(http::status::method_not_allowed, version, errorBody("Используйте GET."));
            return makeResponse(http::status::ok, version,
                json::object{{"ok", true}, {"service", "leasing-calculator-api"}, {"status", "available"}});
        }

        if (path == "/api/register") {
            if (method != http::verb::post) return makeResponse(http::status::method_not_allowed, version, errorBody("Используйте POST."));
            const auto body = json::parse(request.body());
            if (!body.is_object()) throw std::invalid_argument("Тело запроса должно быть JSON-объектом.");
            const auto& object = body.as_object();
            if (object.contains("role")) throw std::invalid_argument("Роль назначается сервером и не может передаваться при регистрации.");
            const std::string username = requireString(object, "username");
            const std::string password = requireString(object, "password");
            static const std::regex usernamePattern("^[A-Za-z0-9_]{3,32}$");
            if (!std::regex_match(username, usernamePattern)) {
                throw std::invalid_argument("Имя пользователя должно содержать 3-32 символа: латинские буквы, цифры или _.");
            }
            if (password.size() < 8 || password.size() > 128) {
                throw std::invalid_argument("Пароль должен содержать от 8 до 128 символов.");
            }
            if (database.usernameExists(username)) {
                return makeResponse(http::status::conflict, version, errorBody("Пользователь с таким именем уже существует."));
            }
            const std::string salt = randomHex(16);
            const std::string hash = passwordHash(password, salt);
            const auto id = database.createUser(username, salt, hash, "user");
            return makeResponse(http::status::created, version,
                json::object{{"ok", true}, {"user", json::object{{"id", id}, {"username", username}, {"role", "user"}}}});
        }

        if (path == "/api/login") {
            if (method != http::verb::post) return makeResponse(http::status::method_not_allowed, version, errorBody("Используйте POST."));
            const auto body = json::parse(request.body());
            if (!body.is_object()) throw std::invalid_argument("Тело запроса должно быть JSON-объектом.");
            const auto& object = body.as_object();
            const std::string username = requireString(object, "username");
            const std::string password = requireString(object, "password");
            const auto user = database.findUser(username);
            if (!user || !secureEqual(passwordHash(password, user->passwordSalt), user->passwordHash)) {
                return makeResponse(http::status::unauthorized, version, errorBody("Неверное имя пользователя или пароль."));
            }
            const std::string token = randomHex(32);
            database.createSession(user->info.id, sha256Hex(token), nowSeconds() + kSessionLifetimeSeconds);
            return makeResponse(http::status::ok, version,
                json::object{{"ok", true}, {"token", token}, {"token_type", "Bearer"},
                             {"expires_in", kSessionLifetimeSeconds}, {"user", userToJson(user->info)}});
        }

        const auto token = bearerToken(request);
        if (!token) return makeResponse(http::status::unauthorized, version, errorBody("Требуется токен авторизации Bearer."));
        const std::string tokenHash = sha256Hex(*token);
        const auto user = database.findSession(tokenHash, nowSeconds());
        if (!user) return makeResponse(http::status::unauthorized, version, errorBody("Токен недействителен или срок его действия истек."));

        if (path == "/api/logout") {
            if (method != http::verb::post) return makeResponse(http::status::method_not_allowed, version, errorBody("Используйте POST."));
            database.revokeSession(tokenHash);
            return makeResponse(http::status::ok, version, json::object{{"ok", true}, {"message", "Сеанс завершен."}});
        }

        if (path == "/api/calculate/direct") {
            if (method != http::verb::post) return makeResponse(http::status::method_not_allowed, version, errorBody("Используйте POST."));
            const auto body = json::parse(request.body());
            if (!body.is_object()) throw std::invalid_argument("Тело запроса должно быть JSON-объектом.");
            const auto& object = body.as_object();
            DirectRequest input;
            input.propertyPrice = requireNumber(object, "property_price");
            input.advancePercent = requireNumber(object, "advance_percent");
            input.annualRate = requireNumber(object, "annual_rate");
            input.termMonths = requireInteger(object, "term_months");
            input.commission = requireNumber(object, "commission");
            const LeasingResult result = calculateDirect(input);
            const auto resultJson = resultToJson(result);
            const auto id = database.addCalculation(user->id, "direct", json::serialize(body), json::serialize(resultJson));
            return makeResponse(http::status::ok, version,
                json::object{{"ok", true}, {"calculation_id", id}, {"result", resultJson}});
        }

        if (path == "/api/calculate/inverse") {
            if (method != http::verb::post) return makeResponse(http::status::method_not_allowed, version, errorBody("Используйте POST."));
            const auto body = json::parse(request.body());
            if (!body.is_object()) throw std::invalid_argument("Тело запроса должно быть JSON-объектом.");
            const auto& object = body.as_object();
            InverseRequest input;
            input.maxMonthlyPayment = requireNumber(object, "max_monthly_payment");
            input.advancePercent = requireNumber(object, "advance_percent");
            input.annualRate = requireNumber(object, "annual_rate");
            input.termMonths = requireInteger(object, "term_months");
            input.commission = requireNumber(object, "commission");
            const LeasingResult result = calculateInverse(input);
            const auto resultJson = resultToJson(result);
            const auto id = database.addCalculation(user->id, "inverse", json::serialize(body), json::serialize(resultJson));
            return makeResponse(http::status::ok, version,
                json::object{{"ok", true}, {"calculation_id", id}, {"result", resultJson}});
        }

        if (path == "/api/history") {
            if (method != http::verb::get) return makeResponse(http::status::method_not_allowed, version, errorBody("Используйте GET."));
            json::array entries;
            for (const auto& entry : database.historyFor(user->id)) {
                entries.emplace_back(json::object{
                    {"id", entry.id}, {"mode", entry.mode},
                    {"request", json::parse(entry.requestJson)},
                    {"result", json::parse(entry.resultJson)}, {"created_at", entry.createdAt}
                });
            }
            return makeResponse(http::status::ok, version, json::object{{"ok", true}, {"items", std::move(entries)}});
        }

        if (path == "/api/admin/users") {
            if (user->role != "admin") return makeResponse(http::status::forbidden, version, errorBody("Недостаточно прав: требуется роль admin."));
            if (method != http::verb::get) return makeResponse(http::status::method_not_allowed, version, errorBody("Используйте GET."));
            json::array users;
            for (const auto& item : database.listUsers()) users.emplace_back(userToJson(item));
            return makeResponse(http::status::ok, version, json::object{{"ok", true}, {"items", std::move(users)}});
        }

        return makeResponse(http::status::not_found, version, errorBody("Эндпоинт не найден."));
    } catch (const std::invalid_argument& error) {
        return makeResponse(http::status::bad_request, version, errorBody(error.what()));
    } catch (const json::system_error&) {
        return makeResponse(http::status::bad_request, version, errorBody("Некорректный JSON в теле запроса."));
    } catch (const std::exception& error) {
        std::cerr << "Ошибка обработки запроса: " << error.what() << '\n';
        return makeResponse(http::status::internal_server_error, version, errorBody("Внутренняя ошибка сервера."));
    }
}

} // namespace

int main() {
    try {
        const auto portText = envOr("PORT", "8080");
        const int port = std::stoi(portText);
        if (port < 1 || port > 65535) throw std::runtime_error("PORT должен быть в диапазоне 1-65535.");

        const std::string adminUsername = envOr("LEASE_ADMIN_USER", "admin");
        const std::string adminPassword = envOr("LEASE_ADMIN_PASSWORD", "");
        if (adminPassword.size() < 12) {
            throw std::runtime_error("Задайте LEASE_ADMIN_PASSWORD длиной не менее 12 символов.");
        }
        const std::string databasePath = envOr("LEASE_DB_PATH", "leasing_api.db");
        const std::string adminSalt = randomHex(16);
        const std::string adminHash = passwordHash(adminPassword, adminSalt);

        Database database(databasePath);
        database.initialize(adminUsername, adminSalt, adminHash);

        net::io_context context{1};
        tcp::acceptor acceptor{context, {net::ip::make_address("0.0.0.0"), static_cast<unsigned short>(port)}};
        std::cout << "Leasing Calculator REST API запущен на порту " << port << '\n'
                  << "База данных: " << databasePath << '\n'
                  << "Администратор: " << adminUsername << '\n'
                  << "Для остановки нажмите Ctrl+C.\n";

        for (;;) {
            tcp::socket socket{context};
            acceptor.accept(socket);
            beast::flat_buffer buffer;
            beast::error_code error;
            http::request_parser<http::string_body> parser;
            parser.body_limit(1024 * 1024);
            http::read(socket, buffer, parser, error);
            if (error) {
                if (error != http::error::end_of_stream) {
                    auto response = makeResponse(http::status::bad_request, 11, errorBody("Не удалось прочитать HTTP-запрос."));
                    http::write(socket, response, error);
                }
                socket.shutdown(tcp::socket::shutdown_both, error);
                continue;
            }
            const auto request = parser.release();
            auto response = handleRequest(request, database);
            http::write(socket, response, error);
            socket.shutdown(tcp::socket::shutdown_both, error);
        }
    } catch (const std::exception& error) {
        std::cerr << "Ошибка запуска: " << error.what() << '\n';
        return 1;
    }
}
