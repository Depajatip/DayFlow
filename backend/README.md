# DayFlow Backend

The backend is an HTTP API using SQLite. It binds to `0.0.0.0:8080` so it can
accept connections forwarded by VS Code Dev Tunnels. Restrict network exposure
to trusted clients and use the tunnel's access controls.

## Vendored dependencies

- SQLite 3.46.1 amalgamation (`backend/include/sqlite3.h`,
  `backend/src/sqlite3.c`), public domain.
- cpp-httplib 0.14.3 (`backend/include/httplib.h`), MIT license.
- nlohmann/json 3.11.3 (`backend/include/nlohmann/json.hpp`), MIT license.

The two MIT license texts are in `backend/licenses/`. Password hashing and
random token generation use the Windows CNG API through `bcrypt.dll`.

## Build on Windows

Use a current MinGW-w64 toolchain with C++14, POSIX threads, and Windows
socket libraries (for example, MSYS2 UCRT64). The legacy MinGW.org GCC 6.3
toolchain does not provide the threading support required by cpp-httplib.
Run these commands from the repository root in PowerShell:

```powershell
gcc -std=c11 -O2 -DSQLITE_THREADSAFE=1 -Ibackend/include `
    -c backend/src/sqlite3.c -o backend/src/sqlite3.o
g++ -std=c++14 -O2 -pthread -Ibackend/include `
    backend/main.cpp backend/src/sqlite3.o `
    -o backend/dayflow.exe -lws2_32 -lwsock32
.\backend\dayflow.exe
```

The server creates `database/dayflow.db` if it does not exist and loads
`database/schema.sql` at startup. Its first run seeds
`admin@dayflow.com` with the default password `dayflowadmin404`. If the
previous default password is still set in an existing database, startup
updates it automatically. This account is for local development; do not expose
the service to an untrusted network.

Open `frontend/auth.html` for the user login/register page or
`frontend/admin-login.html` for the separate administrator portal. The shared
frontend API configuration selects `http://127.0.0.1:8080` on localhost and
`https://r0v84mcc-8080.asse.devtunnels.ms` on a `.devtunnels.ms` hostname.
User activities are persisted in SQLite; task-management items remain in the
browser.

## API

- `POST /api/register`, `POST /api/login`, `POST /api/admin/login`
- `POST /api/logout`
- `GET|POST /api/activities`
- `PUT|DELETE /api/activities/{id}`
- `GET /api/admin/stats`, `GET /api/admin/users`, `GET /api/admin/activities`
- `PUT|DELETE /api/admin/users/{id}`

Authenticated API calls use `Authorization: Bearer <token>`. Tokens are kept
in memory by the server, so restarting it invalidates existing sessions.
Passwords are stored as salted PBKDF2-SHA256 hashes, never as plaintext.
