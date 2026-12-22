# API Reference

Все запросы с JSON должны передавать `Content-Type: application/json`. Кроме `GET /api/health`, маршруты требуют заголовок `Authorization: Bearer <token>` после входа.

| Метод | Путь | Доступ | Назначение |
|---|---|---|---|
| GET | `/api/health` | публичный | Состояние сервиса |
| POST | `/api/register` | публичный | Регистрация пользователя с ролью `user` |
| POST | `/api/login` | публичный | Проверка учётных данных и получение токена |
| POST | `/api/logout` | авторизованный | Отзыв текущего токена |
| POST | `/api/calculate/direct` | авторизованный | Прямой расчёт |
| POST | `/api/calculate/inverse` | авторизованный | Обратный расчёт |
| GET | `/api/history` | авторизованный | История расчётов текущего пользователя |
| GET | `/api/admin/users` | admin | Перечень зарегистрированных пользователей |

## Формат прямого расчёта

```json
{
  "property_price": 3600000,
  "advance_percent": 20,
  "annual_rate": 12,
  "term_months": 36,
  "commission": 15000
}
```

## Формат обратного расчёта

```json
{
  "max_monthly_payment": 95000,
  "advance_percent": 20,
  "annual_rate": 12,
  "term_months": 36,
  "commission": 15000
}
```

Ошибки возвращаются в JSON с полями `ok: false` и `error`. Основные HTTP-коды: 400 — некорректные данные; 401 — отсутствует или недействителен токен; 403 — недостаточно прав; 404 — адрес не найден; 409 — имя пользователя занято; 405 — метод не поддерживается.
