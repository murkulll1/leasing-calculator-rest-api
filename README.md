# Калькулятор стоимости лизинговых платежей — REST API

Учебный проект на C++17. Сервис предоставляет REST API для прямого и обратного расчёта лизинговых платежей, хранит пользователей и результаты расчётов в SQLite и использует авторизацию по Bearer-токену.

## Возможности

- Регистрация обычного пользователя (`POST /api/register`).
- Вход и получение токена (`POST /api/login`).
- Завершение сеанса (`POST /api/logout`).
- Прямой расчёт по стоимости имущества (`POST /api/calculate/direct`).
- Обратный расчёт по лимиту ежемесячного платежа (`POST /api/calculate/inverse`).
- История собственных расчётов (`GET /api/history`).
- Просмотр списка пользователей для администратора (`GET /api/admin/users`).
- Проверка доступности сервиса (`GET /api/health`).

## Технологии

- C++17
- Boost.Beast / Boost.Asio — HTTP-сервер
- Boost.JSON — обработка JSON
- SQLite3 — постоянное хранение данных
- OpenSSL — случайные токены и хеширование паролей PBKDF2-HMAC-SHA256
- CMake — сборка
- Python 3 standard library — интеграционные тесты

## Сборка в Linux

Необходимы компилятор C++17, CMake, Boost (заголовки), SQLite3, OpenSSL и Python 3.

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

## Запуск

```bash
export PORT=8080
export LEASE_DB_PATH=leasing_api.db
export LEASE_ADMIN_USER=admin
export LEASE_ADMIN_PASSWORD='set-your-own-strong-password'
./build/leasing_api
```

При первом запуске создаются таблицы `users`, `sessions`, `calculations` и администратор, заданный переменными среды. Пароль администратора обязателен, должен содержать не менее 12 символов и не имеет значения по умолчанию. Не публикуйте реальный пароль и не помещайте его в репозиторий.

## Проверка

В другом окне терминала:

```bash
curl http://localhost:8080/api/health
```

Регистрация:

```bash
curl -X POST http://localhost:8080/api/register \
  -H 'Content-Type: application/json' \
  -d '{"username":"student1","password":"Student_123!"}'
```

Вход:

```bash
curl -X POST http://localhost:8080/api/login \
  -H 'Content-Type: application/json' \
  -d '{"username":"student1","password":"Student_123!"}'
```

В ответе будет поле `token`. Его нужно передать в заголовке `Authorization: Bearer <token>`.

Прямой расчёт:

```bash
curl -X POST http://localhost:8080/api/calculate/direct \
  -H 'Content-Type: application/json' \
  -H 'Authorization: Bearer <TOKEN>' \
  -d '{"property_price":3600000,"advance_percent":20,"annual_rate":12,"term_months":36,"commission":15000}'
```

Обратный расчёт:

```bash
curl -X POST http://localhost:8080/api/calculate/inverse \
  -H 'Content-Type: application/json' \
  -H 'Authorization: Bearer <TOKEN>' \
  -d '{"max_monthly_payment":95000,"advance_percent":20,"annual_rate":12,"term_months":36,"commission":15000}'
```

История пользователя:

```bash
curl http://localhost:8080/api/history -H 'Authorization: Bearer <TOKEN>'
```

## Автоматические тесты

После сборки выполните:

```bash
ctest --test-dir build --output-on-failure
```

Либо напрямую:

```bash
python3 tests/test_api.py ./build/leasing_api
```

Набор включает 33 интеграционных проверок: контрольные расчёты, нулевую ставку, границы параметров, неполные и некорректные данные, авторизацию, права ролей, историю, выход из сеанса и обработку неизвестных адресов.

## Модель расчёта

Месячная ставка `i = annual_rate / 1200`.

При положительной ставке аннуитетный платёж:

`L = F * i / (1 - (1 + i)^(-n))`,

где `F` — финансируемая сумма, `n` — число месяцев. При нулевой ставке используется `L = F / n`.

В прямом режиме рассчитывается платёж по известной стоимости имущества. В обратном режиме по месячному лимиту восстанавливается максимально допустимая финансируемая сумма и стоимость имущества.

Это учебная модель. НДС, страховка, выкупной платёж, налоговые последствия и специальные условия конкретного договора не моделируются.

## Структура репозитория

```text
include/
  task.hpp            # структуры входных данных и результата
  variant_mine.hpp    # расчётный модуль варианта
  database.hpp        # интерфейс SQLite
src/
  main.cpp            # REST API, маршрутизация и авторизация
  database.cpp        # работа с базой данных
 tests/
  test_api.py         # 33 интеграционных теста
CMakeLists.txt
README.md
.gitignore
```

## Учебные ограничения и безопасность

Проект предназначен для локального учебного использования. HTTP-сервер не настраивает TLS самостоятельно; при публикации в открытой сети его следует размещать за HTTPS reverse proxy. Для реального продукта дополнительно необходимы rate limiting, политика ротации и отзыва токенов, аудит действий, резервное копирование БД и конфигурация секретов через защищённое хранилище.
