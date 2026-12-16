#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define CPPHTTPLIB_THREAD_POOL_COUNT 8
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif

#include <winsock2.h>
#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

#include "httplib.h"
#include "nlohmann/json.hpp"
#include "sqlite3.h"

using json = nlohmann::json;
using Statement = std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)>;

namespace {

const char* kAdminEmail = "admin@dayflow.com";
const char* kAdminPassword = "dayflowadmin404";
const char* kPreviousAdminPassword = "admin123";
const char* kPasswordScheme = "pbkdf2_sha256";
const ULONG kPasswordIterations = 120000;
const ULONG kSaltLength = 16;
const ULONG kPasswordHashLength = 32;

sqlite3* g_database = NULL;
std::mutex g_databaseMutex;
std::mutex g_sessionsMutex;

struct Session {
    sqlite3_int64 userId;
    std::string name;
    std::string email;
    std::string role;
};

std::map<std::string, Session> g_sessions;

class WindowsCrypto {
public:
    typedef LONG(WINAPI* OpenAlgorithmFn)(void**, LPCWSTR, LPCWSTR, ULONG);
    typedef LONG(WINAPI* CloseAlgorithmFn)(void*, ULONG);
    typedef LONG(WINAPI* GenerateRandomFn)(void*, unsigned char*, ULONG, ULONG);
    typedef LONG(WINAPI* DerivePbkdf2Fn)(
        void*, unsigned char*, ULONG, unsigned char*, ULONG, ULONGLONG,
        unsigned char*, ULONG, ULONG);

    WindowsCrypto()
        : library_(LoadLibraryA("bcrypt.dll")),
          open_(NULL),
          close_(NULL),
          random_(NULL),
          derive_(NULL) {
        if (library_ != NULL) {
            open_ = reinterpret_cast<OpenAlgorithmFn>(
                GetProcAddress(library_, "BCryptOpenAlgorithmProvider"));
            close_ = reinterpret_cast<CloseAlgorithmFn>(
                GetProcAddress(library_, "BCryptCloseAlgorithmProvider"));
            random_ = reinterpret_cast<GenerateRandomFn>(
                GetProcAddress(library_, "BCryptGenRandom"));
            derive_ = reinterpret_cast<DerivePbkdf2Fn>(
                GetProcAddress(library_, "BCryptDeriveKeyPBKDF2"));
        }
    }

    ~WindowsCrypto() {
        if (library_ != NULL) {
            FreeLibrary(library_);
        }
    }

    bool ready() const {
        return library_ != NULL && open_ != NULL && close_ != NULL &&
            random_ != NULL && derive_ != NULL;
    }

    bool randomBytes(unsigned char* output, ULONG length) const {
        return ready() && random_(NULL, output, length, 0x00000002) >= 0;
    }

    bool derivePassword(
        const std::string& password,
        const unsigned char* salt,
        ULONG saltLength,
        unsigned char* output,
        ULONG outputLength) const {
        if (!ready() || password.size() > 4096) {
            return false;
        }

        void* algorithm = NULL;
        if (open_(&algorithm, L"SHA256", NULL, 0x00000008) < 0) {
            return false;
        }

        LONG status = derive_(
            algorithm,
            reinterpret_cast<unsigned char*>(
                const_cast<char*>(password.data())),
            static_cast<ULONG>(password.size()),
            const_cast<unsigned char*>(salt),
            saltLength,
            kPasswordIterations,
            output,
            outputLength,
            0);
        close_(algorithm, 0);
        return status >= 0;
    }

private:
    HMODULE library_;
    OpenAlgorithmFn open_;
    CloseAlgorithmFn close_;
    GenerateRandomFn random_;
    DerivePbkdf2Fn derive_;
};

WindowsCrypto g_crypto;

std::string trim(const std::string& value) {
    std::string::size_type begin = 0;
    while (begin < value.size() &&
           std::isspace(static_cast<unsigned char>(value[begin]))) {
        ++begin;
    }

    std::string::size_type end = value.size();
    while (end > begin &&
           std::isspace(static_cast<unsigned char>(value[end - 1]))) {
        --end;
    }
    return value.substr(begin, end - begin);
}

std::string normalizeEmail(const std::string& email) {
    std::string normalized = trim(email);
    std::transform(
        normalized.begin(), normalized.end(), normalized.begin(),
        [](unsigned char character) {
            return static_cast<char>(std::tolower(character));
        });
    return normalized;
}

bool validEmail(const std::string& email) {
    if (email.empty() || email.size() > 254) {
        return false;
    }
    std::string::size_type at = email.find('@');
    return at != std::string::npos && at > 0 &&
        at + 1 < email.size() &&
        email.find('@', at + 1) == std::string::npos &&
        email.find('.', at + 1) != std::string::npos;
}

std::string hexEncode(const unsigned char* bytes, size_t length) {
    static const char digits[] = "0123456789abcdef";
    std::string output;
    output.reserve(length * 2);
    for (size_t index = 0; index < length; ++index) {
        output.push_back(digits[(bytes[index] >> 4) & 0x0f]);
        output.push_back(digits[bytes[index] & 0x0f]);
    }
    return output;
}

int hexValue(char character) {
    if (character >= '0' && character <= '9') {
        return character - '0';
    }
    if (character >= 'a' && character <= 'f') {
        return character - 'a' + 10;
    }
    if (character >= 'A' && character <= 'F') {
        return character - 'A' + 10;
    }
    return -1;
}

bool hexDecode(const std::string& value, std::vector<unsigned char>& output) {
    if (value.empty() || value.size() % 2 != 0) {
        return false;
    }
    output.clear();
    output.reserve(value.size() / 2);
    for (size_t index = 0; index < value.size(); index += 2) {
        int high = hexValue(value[index]);
        int low = hexValue(value[index + 1]);
        if (high < 0 || low < 0) {
            return false;
        }
        output.push_back(static_cast<unsigned char>((high << 4) | low));
    }
    return true;
}

bool hashPassword(const std::string& password, std::string& encoded) {
    unsigned char salt[kSaltLength];
    unsigned char derived[kPasswordHashLength];
    if (!g_crypto.randomBytes(salt, kSaltLength) ||
        !g_crypto.derivePassword(
            password, salt, kSaltLength, derived, kPasswordHashLength)) {
        return false;
    }

    std::ostringstream value;
    value << kPasswordScheme << "$" << kPasswordIterations << "$"
          << hexEncode(salt, kSaltLength) << "$"
          << hexEncode(derived, kPasswordHashLength);
    encoded = value.str();
    return true;
}

bool verifyPassword(
    const std::string& password,
    const std::string& encoded) {
    std::vector<std::string> parts;
    std::stringstream stream(encoded);
    std::string part;
    while (std::getline(stream, part, '$')) {
        parts.push_back(part);
    }
    if (parts.size() != 4 || parts[0] != kPasswordScheme ||
        parts[1] != "120000") {
        return false;
    }

    std::vector<unsigned char> salt;
    std::vector<unsigned char> expected;
    if (!hexDecode(parts[2], salt) || salt.size() != kSaltLength ||
        !hexDecode(parts[3], expected) ||
        expected.size() != kPasswordHashLength) {
        return false;
    }

    unsigned char actual[kPasswordHashLength];
    if (!g_crypto.derivePassword(
            password, salt.data(), static_cast<ULONG>(salt.size()),
            actual, kPasswordHashLength)) {
        return false;
    }

    unsigned char difference = 0;
    for (size_t index = 0; index < kPasswordHashLength; ++index) {
        difference |= actual[index] ^ expected[index];
    }
    return difference == 0;
}

std::string createToken() {
    unsigned char bytes[32];
    if (!g_crypto.randomBytes(bytes, sizeof(bytes))) {
        return "";
    }
    return hexEncode(bytes, sizeof(bytes));
}

std::string joinPath(const std::string& left, const std::string& right) {
    if (left.empty()) {
        return right;
    }
    char last = left[left.size() - 1];
    if (last == '\\' || last == '/') {
        return left + right;
    }
    return left + "\\" + right;
}

std::string parentPath(const std::string& path) {
    std::string::size_type separator = path.find_last_of("\\/");
    if (separator == std::string::npos) {
        return "";
    }
    if (separator == 0) {
        return path.substr(0, 1);
    }
    return path.substr(0, separator);
}

bool isDirectory(const std::string& path) {
    DWORD attributes = GetFileAttributesA(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES &&
        (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

std::string currentDirectory() {
    char path[MAX_PATH];
    DWORD length = GetCurrentDirectoryA(MAX_PATH, path);
    return length > 0 && length < MAX_PATH ? std::string(path, length) : ".";
}

std::string executableDirectory() {
    char path[MAX_PATH];
    DWORD length = GetModuleFileNameA(NULL, path, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) {
        return "";
    }
    return parentPath(std::string(path, length));
}

std::string findProjectRoot() {
    std::vector<std::string> candidates;
    candidates.push_back(currentDirectory());
    std::string executable = executableDirectory();
    if (!executable.empty()) {
        candidates.push_back(executable);
    }

    for (size_t candidateIndex = 0;
         candidateIndex < candidates.size();
         ++candidateIndex) {
        std::string candidate = candidates[candidateIndex];
        for (int depth = 0; depth < 8 && !candidate.empty(); ++depth) {
            if (isDirectory(joinPath(candidate, "database"))) {
                return candidate;
            }
            std::string parent = parentPath(candidate);
            if (parent == candidate) {
                break;
            }
            candidate = parent;
        }
    }
    return currentDirectory();
}

bool readFile(const std::string& path, std::string& contents) {
    std::ifstream file(path.c_str(), std::ios::in | std::ios::binary);
    if (!file) {
        return false;
    }
    std::ostringstream buffer;
    buffer << file.rdbuf();
    contents = buffer.str();
    return file.good() || file.eof();
}

Statement prepareStatement(
    sqlite3* database,
    const std::string& sql) {
    sqlite3_stmt* raw = NULL;
    int result = sqlite3_prepare_v2(
        database, sql.c_str(), -1, &raw, NULL);
    if (result != SQLITE_OK) {
        std::cerr << "SQLite prepare failed: "
                  << sqlite3_errmsg(database) << std::endl;
    }
    return Statement(raw, &sqlite3_finalize);
}

bool bindText(
    sqlite3_stmt* statement,
    int index,
    const std::string& value) {
    return sqlite3_bind_text(
        statement, index, value.c_str(),
        static_cast<int>(value.size()), SQLITE_TRANSIENT) == SQLITE_OK;
}

std::string columnText(sqlite3_stmt* statement, int column) {
    const unsigned char* value = sqlite3_column_text(statement, column);
    return value == NULL
        ? std::string()
        : std::string(reinterpret_cast<const char*>(value));
}

void sendJson(
    httplib::Response& response,
    int status,
    const json& body) {
    response.status = status;
    response.set_content(body.dump(), "application/json; charset=utf-8");
}

void sendError(
    httplib::Response& response,
    int status,
    const std::string& message) {
    sendJson(response, status, json{{"error", message}});
}

bool parseJsonBody(
    const httplib::Request& request,
    httplib::Response& response,
    json& body) {
    try {
        body = json::parse(request.body);
    } catch (const json::parse_error&) {
        sendError(response, 400, "Body harus berupa JSON yang valid.");
        return false;
    }
    if (!body.is_object()) {
        sendError(response, 400, "Body JSON harus berupa object.");
        return false;
    }
    return true;
}

bool stringField(
    const json& body,
    const char* key,
    std::string& value,
    bool required = true) {
    json::const_iterator field = body.find(key);
    if (field == body.end()) {
        return !required;
    }
    if (!field->is_string()) {
        return false;
    }
    value = field->get<std::string>();
    return true;
}

struct User {
    sqlite3_int64 id;
    std::string name;
    std::string email;
    std::string passwordHash;
    std::string role;
};

json publicUser(const User& user) {
    return json{
        {"id", user.id},
        {"nama", user.name},
        {"email", user.email},
        {"role", user.role}
    };
}

json sessionResponse(const User& user, const std::string& token) {
    return json{{"token", token}, {"user", publicUser(user)}};
}

bool createSession(
    const User& user,
    std::string& token) {
    token = createToken();
    if (token.empty()) {
        return false;
    }
    Session session = {user.id, user.name, user.email, user.role};
    std::lock_guard<std::mutex> lock(g_sessionsMutex);
    g_sessions[token] = session;
    return true;
}

std::string bearerToken(const httplib::Request& request) {
    std::string header = request.get_header_value("Authorization");
    if (header.compare(0, 7, "Bearer ") != 0 ||
        header.size() <= 7 || header.size() > 256) {
        return "";
    }
    return header.substr(7);
}

bool requireSession(
    const httplib::Request& request,
    httplib::Response& response,
    Session& session,
    const std::string& requiredRole = "") {
    std::string token = bearerToken(request);
    if (token.empty()) {
        sendError(response, 401, "Sesi login diperlukan.");
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(g_sessionsMutex);
        std::map<std::string, Session>::const_iterator found =
            g_sessions.find(token);
        if (found == g_sessions.end()) {
            sendError(response, 401, "Sesi tidak valid atau telah berakhir.");
            return false;
        }
        session = found->second;
    }

    if (!requiredRole.empty() && session.role != requiredRole) {
        sendError(response, 403, "Akses tidak diizinkan untuk role ini.");
        return false;
    }
    return true;
}

void revokeUserSessions(sqlite3_int64 userId) {
    std::lock_guard<std::mutex> lock(g_sessionsMutex);
    for (std::map<std::string, Session>::iterator session = g_sessions.begin();
         session != g_sessions.end();) {
        if (session->second.userId == userId) {
            session = g_sessions.erase(session);
        } else {
            ++session;
        }
    }
}

bool initializeDatabase(const std::string& root) {
    std::string databaseDirectory = joinPath(root, "database");
    if (!isDirectory(databaseDirectory) &&
        !CreateDirectoryA(databaseDirectory.c_str(), NULL) &&
        GetLastError() != ERROR_ALREADY_EXISTS) {
        std::cerr << "Tidak dapat membuat direktori database: "
                  << databaseDirectory << std::endl;
        return false;
    }

    std::string databasePath = joinPath(databaseDirectory, "dayflow.db");
    if (sqlite3_open(databasePath.c_str(), &g_database) != SQLITE_OK) {
        std::cerr << "Tidak dapat membuka SQLite database: "
                  << (g_database == NULL ? "unknown error"
                                         : sqlite3_errmsg(g_database))
                  << std::endl;
        return false;
    }

    sqlite3_busy_timeout(g_database, 5000);
    char* error = NULL;
    int result = sqlite3_exec(
        g_database,
        "PRAGMA foreign_keys = ON; PRAGMA journal_mode = WAL;",
        NULL, NULL, &error);
    if (result != SQLITE_OK) {
        std::cerr << "SQLite initialization failed: "
                  << (error == NULL ? sqlite3_errmsg(g_database) : error)
                  << std::endl;
        sqlite3_free(error);
        return false;
    }

    std::string schema;
    std::string schemaPath = joinPath(databaseDirectory, "schema.sql");
    if (!readFile(schemaPath, schema)) {
        std::cerr << "Tidak dapat membaca schema SQLite: "
                  << schemaPath << std::endl;
        return false;
    }
    result = sqlite3_exec(g_database, schema.c_str(), NULL, NULL, &error);
    if (result != SQLITE_OK) {
        std::cerr << "Schema SQLite gagal dijalankan: "
                  << (error == NULL ? sqlite3_errmsg(g_database) : error)
                  << std::endl;
        sqlite3_free(error);
        return false;
    }

    std::string adminHash;
    if (!hashPassword(kAdminPassword, adminHash)) {
        std::cerr << "Windows CNG password hashing is unavailable." << std::endl;
        return false;
    }

    Statement seed = prepareStatement(
        g_database,
        "INSERT OR IGNORE INTO users (nama, email, password, role) "
        "VALUES (?, ?, ?, 'admin')");
    if (!seed ||
        !bindText(seed.get(), 1, "DayFlow Administrator") ||
        !bindText(seed.get(), 2, kAdminEmail) ||
        !bindText(seed.get(), 3, adminHash) ||
        sqlite3_step(seed.get()) != SQLITE_DONE) {
        std::cerr << "Gagal membuat akun admin awal: "
                  << sqlite3_errmsg(g_database) << std::endl;
        return false;
    }

    seed.reset();
    Statement existingAdmin = prepareStatement(
        g_database,
        "SELECT id, password, role FROM users WHERE email = ? LIMIT 1");
    if (!existingAdmin ||
        !bindText(existingAdmin.get(), 1, kAdminEmail)) {
        std::cerr << "Gagal memeriksa akun admin awal: "
                  << sqlite3_errmsg(g_database) << std::endl;
        return false;
    }

    int adminStep = sqlite3_step(existingAdmin.get());
    if (adminStep == SQLITE_ROW &&
        columnText(existingAdmin.get(), 2) == "admin" &&
        verifyPassword(
            kPreviousAdminPassword,
            columnText(existingAdmin.get(), 1))) {
        sqlite3_int64 adminId =
            sqlite3_column_int64(existingAdmin.get(), 0);
        existingAdmin.reset();
        Statement migrateAdmin = prepareStatement(
            g_database, "UPDATE users SET password = ? WHERE id = ?");
        if (!migrateAdmin ||
            !bindText(migrateAdmin.get(), 1, adminHash) ||
            sqlite3_bind_int64(migrateAdmin.get(), 2, adminId) != SQLITE_OK ||
            sqlite3_step(migrateAdmin.get()) != SQLITE_DONE) {
            std::cerr << "Gagal memperbarui password admin awal: "
                      << sqlite3_errmsg(g_database) << std::endl;
            return false;
        }
    } else if (adminStep != SQLITE_ROW && adminStep != SQLITE_DONE) {
        std::cerr << "Gagal membaca akun admin awal: "
                  << sqlite3_errmsg(g_database) << std::endl;
        return false;
    }

    std::cout << "SQLite database: " << databasePath << std::endl;
    return true;
}

bool readCredentials(
    const json& body,
    httplib::Response& response,
    std::string& email,
    std::string& password) {
    if (!stringField(body, "email", email) ||
        !stringField(body, "password", password)) {
        sendError(response, 400, "Email dan password wajib berupa teks.");
        return false;
    }

    email = normalizeEmail(email);
    if (!validEmail(email) || password.empty() || password.size() > 4096) {
        sendError(response, 400, "Email atau password tidak valid.");
        return false;
    }
    return true;
}

void handleLogin(
    const httplib::Request& request,
    httplib::Response& response,
    bool adminPortal) {
    json body;
    std::string email;
    std::string password;
    if (!parseJsonBody(request, response, body) ||
        !readCredentials(body, response, email, password)) {
        return;
    }

    User user;
    bool foundUser = false;
    {
        std::lock_guard<std::mutex> lock(g_databaseMutex);
        Statement query = prepareStatement(
            g_database,
            "SELECT id, nama, email, password, role FROM users "
            "WHERE email = ? LIMIT 1");
        if (!query || !bindText(query.get(), 1, email)) {
            sendError(response, 500, "Tidak dapat memeriksa akun.");
            return;
        }
        int step = sqlite3_step(query.get());
        if (step == SQLITE_ROW) {
            user.id = sqlite3_column_int64(query.get(), 0);
            user.name = columnText(query.get(), 1);
            user.email = columnText(query.get(), 2);
            user.passwordHash = columnText(query.get(), 3);
            user.role = columnText(query.get(), 4);
            foundUser = true;
        } else if (step != SQLITE_DONE) {
            std::cerr << "Login query failed: "
                      << sqlite3_errmsg(g_database) << std::endl;
            sendError(response, 500, "Tidak dapat memeriksa akun.");
            return;
        }
    }

    if (!foundUser || !verifyPassword(password, user.passwordHash)) {
        sendError(response, 401, "Email atau password salah.");
        return;
    }

    if (adminPortal && user.role != "admin") {
        sendError(response, 403, "Portal ini hanya untuk administrator.");
        return;
    }
    if (!adminPortal && user.role == "admin") {
        sendError(
            response, 403,
            "Akun admin harus masuk melalui portal administrator.");
        return;
    }

    std::string token;
    if (!createSession(user, token)) {
        sendError(response, 500, "Tidak dapat membuat sesi login.");
        return;
    }
    user.passwordHash.clear();
    sendJson(response, 200, sessionResponse(user, token));
}

bool validDate(const std::string& value) {
    if (value.size() != 10 || value[4] != '-' || value[7] != '-') {
        return false;
    }
    for (size_t index = 0; index < value.size(); ++index) {
        if (index != 4 && index != 7 &&
            !std::isdigit(static_cast<unsigned char>(value[index]))) {
            return false;
        }
    }

    int year = std::atoi(value.substr(0, 4).c_str());
    int month = std::atoi(value.substr(5, 2).c_str());
    int day = std::atoi(value.substr(8, 2).c_str());
    if (year < 1900 || month < 1 || month > 12 || day < 1) {
        return false;
    }
    static const int monthDays[] =
        {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    int maximumDay = monthDays[month - 1];
    bool leapYear = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    if (month == 2 && leapYear) {
        maximumDay = 29;
    }
    return day <= maximumDay;
}

bool validTime(const std::string& value) {
    if (value.size() != 5 || value[2] != ':') {
        return false;
    }
    if (!std::isdigit(static_cast<unsigned char>(value[0])) ||
        !std::isdigit(static_cast<unsigned char>(value[1])) ||
        !std::isdigit(static_cast<unsigned char>(value[3])) ||
        !std::isdigit(static_cast<unsigned char>(value[4]))) {
        return false;
    }
    int hour = std::atoi(value.substr(0, 2).c_str());
    int minute = std::atoi(value.substr(3, 2).c_str());
    return hour >= 0 && hour <= 23 && minute >= 0 && minute <= 59;
}

struct ActivityInput {
    std::string title;
    std::string description;
    std::string date;
    std::string start;
    std::string end;
    int status;
};

bool readActivityInput(
    const json& body,
    httplib::Response& response,
    ActivityInput& activity) {
    if (!stringField(body, "title", activity.title) ||
        !stringField(body, "description", activity.description, false) ||
        !stringField(body, "date", activity.date) ||
        !stringField(body, "start", activity.start) ||
        !stringField(body, "end", activity.end)) {
        sendError(response, 400, "Data aktivitas tidak lengkap atau tidak valid.");
        return false;
    }

    activity.title = trim(activity.title);
    activity.description = trim(activity.description);
    if (activity.title.empty() || activity.title.size() > 200 ||
        activity.description.size() > 2000 ||
        !validDate(activity.date) ||
        !validTime(activity.start) ||
        !validTime(activity.end) ||
        activity.start >= activity.end) {
        sendError(response, 400, "Periksa nama, tanggal, dan waktu aktivitas.");
        return false;
    }

    activity.status = 0;
    json::const_iterator status = body.find("status");
    if (status != body.end()) {
        if (status->is_boolean()) {
            activity.status = status->get<bool>() ? 1 : 0;
        } else if (status->is_number_unsigned()) {
            unsigned long long value =
                status->get<unsigned long long>();
            if (value > 1) {
                sendError(response, 400, "Status aktivitas harus 0 atau 1.");
                return false;
            }
            activity.status = static_cast<int>(value);
        } else if (status->is_number_integer()) {
            long long value = status->get<long long>();
            if (value < 0 || value > 1) {
                sendError(response, 400, "Status aktivitas harus 0 atau 1.");
                return false;
            }
            activity.status = static_cast<int>(value);
        } else {
            sendError(response, 400, "Status aktivitas harus 0 atau 1.");
            return false;
        }
    }
    return true;
}

int checkOverlap(
    sqlite3_int64 userId,
    const ActivityInput& activity,
    sqlite3_int64 exceptId) {
    std::string sql =
        "SELECT id FROM activities WHERE user_id = ? AND activity_date = ? "
        "AND start_time < ? AND end_time > ?";
    if (exceptId > 0) {
        sql += " AND id <> ?";
    }
    sql += " LIMIT 1";

    Statement query = prepareStatement(g_database, sql);
    if (!query ||
        sqlite3_bind_int64(query.get(), 1, userId) != SQLITE_OK ||
        !bindText(query.get(), 2, activity.date) ||
        !bindText(query.get(), 3, activity.end) ||
        !bindText(query.get(), 4, activity.start) ||
        (exceptId > 0 &&
         sqlite3_bind_int64(query.get(), 5, exceptId) != SQLITE_OK)) {
        return -1;
    }
    int step = sqlite3_step(query.get());
    if (step == SQLITE_ROW) {
        return 1;
    }
    return step == SQLITE_DONE ? 0 : -1;
}

json activityFromRow(sqlite3_stmt* statement) {
    return json{
        {"id", sqlite3_column_int64(statement, 0)},
        {"user_id", sqlite3_column_int64(statement, 1)},
        {"title", columnText(statement, 2)},
        {"description", columnText(statement, 3)},
        {"date", columnText(statement, 4)},
        {"start", columnText(statement, 5)},
        {"end", columnText(statement, 6)},
        {"status", sqlite3_column_int(statement, 7)},
        {"created_at", columnText(statement, 8)}
    };
}

void registerRoutes(httplib::Server& server) {
    server.set_default_headers(httplib::Headers{
        {"Access-Control-Allow-Origin", "*"},
        {"Access-Control-Allow-Methods", "GET, POST, PUT, DELETE, OPTIONS"},
        {"Access-Control-Allow-Headers", "Content-Type, Authorization"},
        {"Access-Control-Max-Age", "600"}
    });
    server.set_payload_max_length(1024 * 1024);
    server.Options(R"(/.*)", [](const httplib::Request&, httplib::Response& response) {
        response.set_header("Access-Control-Allow-Origin", "*");
        response.set_header(
            "Access-Control-Allow-Methods",
            "GET, POST, PUT, DELETE, OPTIONS");
        response.set_header(
            "Access-Control-Allow-Headers",
            "Content-Type, Authorization");
        response.status = 204;
    });

    server.Get("/api/health", [](const httplib::Request&, httplib::Response& response) {
        sendJson(response, 200, json{{"status", "ok"}});
    });

    server.Post("/api/register", [](const httplib::Request& request, httplib::Response& response) {
        json body;
        std::string name;
        std::string email;
        std::string password;
        if (!parseJsonBody(request, response, body) ||
            !stringField(body, "nama", name) ||
            !stringField(body, "email", email) ||
            !stringField(body, "password", password)) {
            if (response.status == 200) {
                sendError(response, 400, "Nama, email, dan password wajib diisi.");
            }
            return;
        }

        name = trim(name);
        email = normalizeEmail(email);
        if (name.empty() || name.size() > 120 || !validEmail(email) ||
            password.size() < 8 || password.size() > 4096) {
            sendError(
                response, 400,
                "Nama atau email tidak valid; password harus 8-4096 karakter.");
            return;
        }

        std::string passwordHash;
        if (!hashPassword(password, passwordHash)) {
            sendError(response, 500, "Layanan hash password tidak tersedia.");
            return;
        }

        User user;
        {
            std::lock_guard<std::mutex> lock(g_databaseMutex);
            Statement insert = prepareStatement(
                g_database,
                "INSERT INTO users (nama, email, password, role) "
                "VALUES (?, ?, ?, 'user')");
            if (!insert ||
                !bindText(insert.get(), 1, name) ||
                !bindText(insert.get(), 2, email) ||
                !bindText(insert.get(), 3, passwordHash)) {
                sendError(response, 500, "Tidak dapat menyiapkan pendaftaran.");
                return;
            }

            int step = sqlite3_step(insert.get());
            if (step == SQLITE_CONSTRAINT ||
                step == SQLITE_CONSTRAINT_UNIQUE) {
                sendError(response, 409, "Alamat email sudah terdaftar.");
                return;
            }
            if (step != SQLITE_DONE) {
                std::cerr << "Registration insert failed: "
                          << sqlite3_errmsg(g_database) << std::endl;
                sendError(response, 500, "Pendaftaran gagal disimpan.");
                return;
            }
            user.id = sqlite3_last_insert_rowid(g_database);
            user.name = name;
            user.email = email;
            user.role = "user";
        }

        std::string token;
        if (!createSession(user, token)) {
            sendError(response, 500, "Tidak dapat membuat sesi login.");
            return;
        }
        response.set_header("Location", "/api/me");
        sendJson(response, 201, sessionResponse(user, token));
    });

    server.Post("/api/login", [](const httplib::Request& request, httplib::Response& response) {
        handleLogin(request, response, false);
    });

    server.Post("/api/admin/login", [](const httplib::Request& request, httplib::Response& response) {
        handleLogin(request, response, true);
    });

    server.Get("/api/me", [](const httplib::Request& request, httplib::Response& response) {
        Session session;
        if (!requireSession(request, response, session)) {
            return;
        }
        sendJson(response, 200, json{
            {"user", {
                {"id", session.userId},
                {"nama", session.name},
                {"email", session.email},
                {"role", session.role}
            }}
        });
    });

    server.Post("/api/logout", [](const httplib::Request& request, httplib::Response& response) {
        std::string token = bearerToken(request);
        if (token.empty()) {
            sendError(response, 401, "Sesi login diperlukan.");
            return;
        }
        {
            std::lock_guard<std::mutex> lock(g_sessionsMutex);
            g_sessions.erase(token);
        }
        sendJson(response, 200, json{{"message", "Logout berhasil."}});
    });

    server.Get("/api/activities", [](const httplib::Request& request, httplib::Response& response) {
        Session session;
        if (!requireSession(request, response, session, "user")) {
            return;
        }

        json activities = json::array();
        std::lock_guard<std::mutex> lock(g_databaseMutex);
        Statement query = prepareStatement(
            g_database,
            "SELECT id, user_id, title, description, activity_date, "
            "start_time, end_time, status, created_at "
            "FROM activities WHERE user_id = ? "
            "ORDER BY activity_date DESC, start_time DESC");
        if (!query ||
            sqlite3_bind_int64(query.get(), 1, session.userId) != SQLITE_OK) {
            sendError(response, 500, "Tidak dapat memuat aktivitas.");
            return;
        }
        int step = SQLITE_OK;
        while ((step = sqlite3_step(query.get())) == SQLITE_ROW) {
            activities.push_back(activityFromRow(query.get()));
        }
        if (step != SQLITE_DONE) {
            std::cerr << "Activity query failed: "
                      << sqlite3_errmsg(g_database) << std::endl;
            sendError(response, 500, "Tidak dapat memuat aktivitas.");
            return;
        }
        sendJson(response, 200, json{{"activities", activities}});
    });

    server.Post("/api/activities", [](const httplib::Request& request, httplib::Response& response) {
        Session session;
        if (!requireSession(request, response, session, "user")) {
            return;
        }
        json body;
        ActivityInput activity;
        if (!parseJsonBody(request, response, body) ||
            !readActivityInput(body, response, activity)) {
            return;
        }

        sqlite3_int64 id = 0;
        {
            std::lock_guard<std::mutex> lock(g_databaseMutex);
            int overlap = checkOverlap(session.userId, activity, 0);
            if (overlap == 1) {
                sendError(response, 409, "Jadwal aktivitas bertabrakan.");
                return;
            }
            if (overlap < 0) {
                sendError(response, 500, "Tidak dapat memeriksa jadwal.");
                return;
            }

            Statement insert = prepareStatement(
                g_database,
                "INSERT INTO activities "
                "(user_id, title, description, activity_date, start_time, "
                "end_time, status) VALUES (?, ?, ?, ?, ?, ?, ?)");
            if (!insert ||
                sqlite3_bind_int64(insert.get(), 1, session.userId) != SQLITE_OK ||
                !bindText(insert.get(), 2, activity.title) ||
                !bindText(insert.get(), 3, activity.description) ||
                !bindText(insert.get(), 4, activity.date) ||
                !bindText(insert.get(), 5, activity.start) ||
                !bindText(insert.get(), 6, activity.end) ||
                sqlite3_bind_int(insert.get(), 7, activity.status) != SQLITE_OK ||
                sqlite3_step(insert.get()) != SQLITE_DONE) {
                std::cerr << "Activity insert failed: "
                          << sqlite3_errmsg(g_database) << std::endl;
                sendError(response, 500, "Aktivitas gagal disimpan.");
                return;
            }
            id = sqlite3_last_insert_rowid(g_database);
        }

        sendJson(response, 201, json{{"activity", {
            {"id", id},
            {"user_id", session.userId},
            {"title", activity.title},
            {"description", activity.description},
            {"date", activity.date},
            {"start", activity.start},
            {"end", activity.end},
            {"status", activity.status}
        }}});
    });

    server.Put(R"(/api/activities/([0-9]+))",
        [](const httplib::Request& request, httplib::Response& response) {
            Session session;
            if (!requireSession(request, response, session, "user")) {
                return;
            }
            sqlite3_int64 id = std::strtoll(
                request.matches[1].str().c_str(), NULL, 10);
            json body;
            ActivityInput activity;
            if (id <= 0 || !parseJsonBody(request, response, body) ||
                !readActivityInput(body, response, activity)) {
                return;
            }

            std::lock_guard<std::mutex> lock(g_databaseMutex);
            Statement owner = prepareStatement(
                g_database,
                "SELECT id FROM activities WHERE id = ? AND user_id = ?");
            if (!owner ||
                sqlite3_bind_int64(owner.get(), 1, id) != SQLITE_OK ||
                sqlite3_bind_int64(owner.get(), 2, session.userId) != SQLITE_OK) {
                sendError(response, 500, "Tidak dapat memeriksa aktivitas.");
                return;
            }
            if (sqlite3_step(owner.get()) != SQLITE_ROW) {
                sendError(response, 404, "Aktivitas tidak ditemukan.");
                return;
            }
            owner.reset();

            int overlap = checkOverlap(session.userId, activity, id);
            if (overlap == 1) {
                sendError(response, 409, "Jadwal aktivitas bertabrakan.");
                return;
            }
            if (overlap < 0) {
                sendError(response, 500, "Tidak dapat memeriksa jadwal.");
                return;
            }

            Statement update = prepareStatement(
                g_database,
                "UPDATE activities SET title = ?, description = ?, "
                "activity_date = ?, start_time = ?, end_time = ?, status = ? "
                "WHERE id = ? AND user_id = ?");
            if (!update ||
                !bindText(update.get(), 1, activity.title) ||
                !bindText(update.get(), 2, activity.description) ||
                !bindText(update.get(), 3, activity.date) ||
                !bindText(update.get(), 4, activity.start) ||
                !bindText(update.get(), 5, activity.end) ||
                sqlite3_bind_int(update.get(), 6, activity.status) != SQLITE_OK ||
                sqlite3_bind_int64(update.get(), 7, id) != SQLITE_OK ||
                sqlite3_bind_int64(update.get(), 8, session.userId) != SQLITE_OK ||
                sqlite3_step(update.get()) != SQLITE_DONE) {
                sendError(response, 500, "Aktivitas gagal diperbarui.");
                return;
            }
            sendJson(response, 200, json{{"message", "Aktivitas diperbarui."}});
        });

    server.Delete(R"(/api/activities/([0-9]+))",
        [](const httplib::Request& request, httplib::Response& response) {
            Session session;
            if (!requireSession(request, response, session, "user")) {
                return;
            }
            sqlite3_int64 id = std::strtoll(
                request.matches[1].str().c_str(), NULL, 10);
            if (id <= 0) {
                sendError(response, 400, "ID aktivitas tidak valid.");
                return;
            }

            std::lock_guard<std::mutex> lock(g_databaseMutex);
            Statement remove = prepareStatement(
                g_database,
                "DELETE FROM activities WHERE id = ? AND user_id = ?");
            if (!remove ||
                sqlite3_bind_int64(remove.get(), 1, id) != SQLITE_OK ||
                sqlite3_bind_int64(remove.get(), 2, session.userId) != SQLITE_OK ||
                sqlite3_step(remove.get()) != SQLITE_DONE) {
                sendError(response, 500, "Aktivitas gagal dihapus.");
                return;
            }
            if (sqlite3_changes(g_database) == 0) {
                sendError(response, 404, "Aktivitas tidak ditemukan.");
                return;
            }
            sendJson(response, 200, json{{"message", "Aktivitas dihapus."}});
        });

    server.Get("/api/admin/stats",
        [](const httplib::Request& request, httplib::Response& response) {
            Session session;
            if (!requireSession(request, response, session, "admin")) {
                return;
            }

            std::lock_guard<std::mutex> lock(g_databaseMutex);
            Statement query = prepareStatement(
                g_database,
                "SELECT COUNT(*), "
                "COALESCE(SUM(CASE WHEN role = 'admin' THEN 1 ELSE 0 END), 0), "
                "(SELECT COUNT(*) FROM activities) FROM users");
            if (!query || sqlite3_step(query.get()) != SQLITE_ROW) {
                sendError(response, 500, "Tidak dapat memuat statistik.");
                return;
            }
            sendJson(response, 200, json{
                {"users", sqlite3_column_int64(query.get(), 0)},
                {"admins", sqlite3_column_int64(query.get(), 1)},
                {"activities", sqlite3_column_int64(query.get(), 2)}
            });
        });

    server.Get("/api/admin/users",
        [](const httplib::Request& request, httplib::Response& response) {
            Session session;
            if (!requireSession(request, response, session, "admin")) {
                return;
            }

            json users = json::array();
            std::lock_guard<std::mutex> lock(g_databaseMutex);
            Statement query = prepareStatement(
                g_database,
                "SELECT id, nama, email, role, created_at FROM users "
                "ORDER BY id ASC");
            if (!query) {
                sendError(response, 500, "Tidak dapat memuat pengguna.");
                return;
            }
            int step = SQLITE_OK;
            while ((step = sqlite3_step(query.get())) == SQLITE_ROW) {
                users.push_back(json{
                    {"id", sqlite3_column_int64(query.get(), 0)},
                    {"nama", columnText(query.get(), 1)},
                    {"email", columnText(query.get(), 2)},
                    {"role", columnText(query.get(), 3)},
                    {"created_at", columnText(query.get(), 4)}
                });
            }
            if (step != SQLITE_DONE) {
                sendError(response, 500, "Tidak dapat memuat pengguna.");
                return;
            }
            sendJson(response, 200, json{{"users", users}});
        });

    server.Get("/api/admin/activities",
        [](const httplib::Request& request, httplib::Response& response) {
            Session session;
            if (!requireSession(request, response, session, "admin")) {
                return;
            }

            json activities = json::array();
            std::lock_guard<std::mutex> lock(g_databaseMutex);
            Statement query = prepareStatement(
                g_database,
                "SELECT a.id, a.user_id, a.title, a.description, "
                "a.activity_date, a.start_time, a.end_time, a.status, "
                "a.created_at, u.nama, u.email FROM activities a "
                "JOIN users u ON u.id = a.user_id "
                "ORDER BY a.created_at DESC, a.id DESC");
            if (!query) {
                sendError(response, 500, "Tidak dapat memuat log aktivitas.");
                return;
            }
            int step = SQLITE_OK;
            while ((step = sqlite3_step(query.get())) == SQLITE_ROW) {
                activities.push_back(json{
                    {"id", sqlite3_column_int64(query.get(), 0)},
                    {"user_id", sqlite3_column_int64(query.get(), 1)},
                    {"title", columnText(query.get(), 2)},
                    {"description", columnText(query.get(), 3)},
                    {"date", columnText(query.get(), 4)},
                    {"start", columnText(query.get(), 5)},
                    {"end", columnText(query.get(), 6)},
                    {"status", sqlite3_column_int(query.get(), 7)},
                    {"created_at", columnText(query.get(), 8)},
                    {"nama", columnText(query.get(), 9)},
                    {"email", columnText(query.get(), 10)}
                });
            }
            if (step != SQLITE_DONE) {
                sendError(response, 500, "Tidak dapat memuat log aktivitas.");
                return;
            }
            sendJson(response, 200, json{{"activities", activities}});
        });

    server.Put(R"(/api/admin/users/([0-9]+))",
        [](const httplib::Request& request, httplib::Response& response) {
            Session session;
            if (!requireSession(request, response, session, "admin")) {
                return;
            }
            sqlite3_int64 userId = std::strtoll(
                request.matches[1].str().c_str(), NULL, 10);
            json body;
            std::string role;
            if (userId <= 0 || !parseJsonBody(request, response, body) ||
                !stringField(body, "role", role) ||
                (role != "user" && role != "admin")) {
                if (response.status == 200) {
                    sendError(response, 400, "Role harus berupa user atau admin.");
                }
                return;
            }

            std::lock_guard<std::mutex> lock(g_databaseMutex);
            Statement current = prepareStatement(
                g_database, "SELECT role FROM users WHERE id = ?");
            if (!current ||
                sqlite3_bind_int64(current.get(), 1, userId) != SQLITE_OK) {
                sendError(response, 500, "Tidak dapat memeriksa pengguna.");
                return;
            }
            if (sqlite3_step(current.get()) != SQLITE_ROW) {
                sendError(response, 404, "Pengguna tidak ditemukan.");
                return;
            }
            std::string currentRole = columnText(current.get(), 0);
            current.reset();
            if (session.userId == userId && role != "admin") {
                sendError(response, 409, "Admin tidak dapat menurunkan rolenya sendiri.");
                return;
            }
            if (currentRole == "admin" && role != "admin") {
                Statement count = prepareStatement(
                    g_database,
                    "SELECT COUNT(*) FROM users WHERE role = 'admin'");
                if (!count || sqlite3_step(count.get()) != SQLITE_ROW) {
                    sendError(response, 500, "Tidak dapat memeriksa jumlah admin.");
                    return;
                }
                if (sqlite3_column_int(count.get(), 0) <= 1) {
                    sendError(response, 409, "Admin terakhir tidak dapat diturunkan rolenya.");
                    return;
                }
            }

            Statement update = prepareStatement(
                g_database, "UPDATE users SET role = ? WHERE id = ?");
            if (!update || !bindText(update.get(), 1, role) ||
                sqlite3_bind_int64(update.get(), 2, userId) != SQLITE_OK ||
                sqlite3_step(update.get()) != SQLITE_DONE) {
                sendError(response, 500, "Role pengguna gagal diperbarui.");
                return;
            }
            if (currentRole != role) {
                revokeUserSessions(userId);
            }
            sendJson(response, 200, json{{"message", "Role pengguna diperbarui."}});
        });

    server.Delete(R"(/api/admin/users/([0-9]+))",
        [](const httplib::Request& request, httplib::Response& response) {
            Session session;
            if (!requireSession(request, response, session, "admin")) {
                return;
            }
            sqlite3_int64 userId = std::strtoll(
                request.matches[1].str().c_str(), NULL, 10);
            if (userId <= 0) {
                sendError(response, 400, "ID pengguna tidak valid.");
                return;
            }
            if (session.userId == userId) {
                sendError(response, 409, "Admin tidak dapat menghapus akunnya sendiri.");
                return;
            }

            std::lock_guard<std::mutex> lock(g_databaseMutex);
            Statement user = prepareStatement(
                g_database, "SELECT role FROM users WHERE id = ?");
            if (!user || sqlite3_bind_int64(user.get(), 1, userId) != SQLITE_OK) {
                sendError(response, 500, "Tidak dapat memeriksa pengguna.");
                return;
            }
            if (sqlite3_step(user.get()) != SQLITE_ROW) {
                sendError(response, 404, "Pengguna tidak ditemukan.");
                return;
            }
            std::string userRole = columnText(user.get(), 0);
            user.reset();
            if (userRole == "admin") {
                Statement count = prepareStatement(
                    g_database,
                    "SELECT COUNT(*) FROM users WHERE role = 'admin'");
                if (!count || sqlite3_step(count.get()) != SQLITE_ROW) {
                    sendError(response, 500, "Tidak dapat memeriksa jumlah admin.");
                    return;
                }
                if (sqlite3_column_int(count.get(), 0) <= 1) {
                    sendError(response, 409, "Admin terakhir tidak dapat dihapus.");
                    return;
                }
            }

            Statement remove = prepareStatement(
                g_database, "DELETE FROM users WHERE id = ?");
            if (!remove ||
                sqlite3_bind_int64(remove.get(), 1, userId) != SQLITE_OK ||
                sqlite3_step(remove.get()) != SQLITE_DONE) {
                sendError(response, 500, "Pengguna gagal dihapus.");
                return;
            }
            revokeUserSessions(userId);
            sendJson(response, 200, json{{"message", "Pengguna dihapus."}});
        });
}

}  // namespace

int main() {
    if (!g_crypto.ready()) {
        std::cerr << "Windows CNG (bcrypt.dll) is required for password security."
                  << std::endl;
        return 1;
    }

    std::string root = findProjectRoot();
    if (!initializeDatabase(root)) {
        if (g_database != NULL) {
            sqlite3_close(g_database);
            g_database = NULL;
        }
        return 1;
    }

    httplib::Server server;
    registerRoutes(server);
    std::cout << "DayFlow API berjalan di http://0.0.0.0:8080" << std::endl;
    if (!server.listen("0.0.0.0", 8080)) {
        std::cerr << "Gagal menjalankan server di port 8080." << std::endl;
        sqlite3_close(g_database);
        g_database = NULL;
        return 1;
    }

    sqlite3_close(g_database);
    g_database = NULL;
    return 0;
}