#include "utils/PasswordHasher.h"
#include "validators/AuthValidator.h"

#include <drogon/drogon.h>
#include <openssl/crypto.h>
#include <trantor/utils/Logger.h>

#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

#ifdef _WIN32
#include <conio.h>
#include <io.h>
#else
#include <signal.h>
#include <termios.h>
#include <unistd.h>
#endif

namespace {

struct Secret {
    std::string value;

    Secret() { value.reserve(255); }
    Secret(const Secret&) = delete;
    Secret& operator=(const Secret&) = delete;
    ~Secret() { OPENSSL_cleanse(value.data(), value.size()); }
};

#ifndef _WIN32
void interruptPrompt(int) {}

class HiddenInput {
public:
    HiddenInput() {
        if (tcgetattr(STDIN_FILENO, &previous_) != 0) throw std::runtime_error("Terminal required");
        struct sigaction action{};
        action.sa_handler = &interruptPrompt;
        sigemptyset(&action.sa_mask);
        if (sigaction(SIGINT, &action, &previousInterrupt_) != 0) {
            throw std::runtime_error("Terminal initialization failed");
        }
        if (sigaction(SIGTERM, &action, &previousTerminate_) != 0) {
            sigaction(SIGINT, &previousInterrupt_, nullptr);
            throw std::runtime_error("Terminal initialization failed");
        }
        auto hidden = previous_;
        hidden.c_lflag &= ~(ECHO | ECHONL);
        if (tcsetattr(STDIN_FILENO, TCSANOW, &hidden) != 0) {
            restoreSignals();
            throw std::runtime_error("Cannot hide terminal input");
        }
    }

    ~HiddenInput() {
        tcsetattr(STDIN_FILENO, TCSANOW, &previous_);
        restoreSignals();
    }

private:
    void restoreSignals() const {
        sigaction(SIGINT, &previousInterrupt_, nullptr);
        sigaction(SIGTERM, &previousTerminate_, nullptr);
    }

    termios previous_{};
    struct sigaction previousInterrupt_{};
    struct sigaction previousTerminate_{};
};
#endif

void prompt(std::string_view label, Secret& secret) {
#ifdef _WIN32
    if (!_isatty(_fileno(stdin))) throw std::runtime_error("Terminal required");
#else
    if (!isatty(STDIN_FILENO)) throw std::runtime_error("Terminal required");
    const HiddenInput hidden;
#endif
    std::cerr << label << std::flush;
    for (;;) {
#ifdef _WIN32
        const auto ch = _getch();
        if (ch == '\r') break;
        if (ch == 0 || ch == 224) {
            (void)_getch();
            continue;
        }
        if (ch == '\b') {
            if (!secret.value.empty()) {
                secret.value.back() = '\0';
                secret.value.pop_back();
            }
            continue;
        }
        if (ch == 3 || ch == 26) throw std::runtime_error("Input canceled");
#else
        const auto ch = std::cin.get();
        if (ch == '\n') break;
        if (ch == EOF) throw std::runtime_error("Input canceled");
#endif
        if (secret.value.size() == 255) throw std::runtime_error("Input too long");
        secret.value.push_back(static_cast<char>(ch));
    }
    std::cerr << '\n';
}

std::string setting(const char* name, const char* fallback = "") {
    const char* value = std::getenv(name);
    return value && *value ? value : fallback;
}

bool validIdentifier(const std::string& value, std::size_t maxLength) {
    return !value.empty() && value.size() <= maxLength &&
        value.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_") == std::string::npos;
}

bool isBootstrapLogin(const drogon::orm::DbClientPtr& db, const drogon::orm::MysqlConfig& mysql) {
    const auto session = db->execSqlSync("SELECT CURRENT_USER(), CURRENT_ROLE(), @@GLOBAL.mandatory_roles");
    if (session.size() != 1 || session[0][0].as<std::string>() != mysql.username + "@%" ||
        session[0][1].as<std::string>() != "NONE" || !session[0][2].as<std::string>().empty()) {
        return false;
    }
    const auto grants = db->execSqlSync("SHOW GRANTS");
    if (grants.size() != 2) return false;
    const auto grantee = " TO `" + mysql.username + "`@`%`";
    const auto usage = "GRANT USAGE ON *.*" + grantee;
    const auto execute = "GRANT EXECUTE ON PROCEDURE `" + mysql.databaseName +
        "`.`bootstrap_first_super_admin`" + grantee;
    const auto first = grants[0][0].as<std::string>();
    const auto second = grants[1][0].as<std::string>();
    return (first == usage && second == execute) || (first == execute && second == usage);
}

int provision(drogon::orm::MysqlConfig mysql, const std::string& email, const std::string& hash) {
    // Database driver diagnostics can contain statement arguments. Report only fixed CLI messages.
    trantor::Logger::setLogLevel(trantor::Logger::kFatal);
    auto& app = drogon::app();
    app.addDbClient(mysql);
    OPENSSL_cleanse(mysql.password.data(), mysql.password.size());
    int exitCode = 1;
    std::jthread worker;
    app.registerBeginningAdvice([&] {
        worker = std::jthread([&] {
            try {
                const auto db = app.getDbClient("first-admin");
                if (!isBootstrapLogin(db, mysql)) {
                    std::cerr << "Bootstrap requires the dedicated EXECUTE-only provisioning login.\n";
                    app.quit();
                    return;
                }
                const auto logging = db->execSqlSync("SELECT @@GLOBAL.general_log, @@GLOBAL.slow_query_log");
                if (logging.size() != 1 || logging[0][0].as<bool>() || logging[0][1].as<bool>()) {
                    std::cerr << "Bootstrap refused while database statement logging is enabled.\n";
                    app.quit();
                    return;
                }
                const auto rows = db->execSqlSync("CALL bootstrap_first_super_admin(?, ?)", email, hash);
                const auto outcome = rows.size() == 1 ? rows[0]["outcome"].as<std::string>() : "";
                if (outcome == "created") {
                    std::cout << "First Super Admin created. Sign in at /admin/.\n";
                    exitCode = 0;
                } else if (outcome == "account_exists") {
                    std::cerr << "Bootstrap refused because this email already belongs to an account.\n";
                    exitCode = 3;
                } else if (outcome == "admin_exists") {
                    std::cerr << "Bootstrap refused because a Super Admin already exists or bootstrap was completed.\n";
                    exitCode = 3;
                } else {
                    std::cerr << "Bootstrap outcome could not be confirmed. Ask the database administrator to check before retrying.\n";
                }
            } catch (...) {
                std::cerr << "Bootstrap could not be confirmed. Check connectivity, migration 014 and the provisioning grant before retrying.\n";
            }
            app.quit();
        });
    });
    app.run();
    if (worker.joinable()) worker.join();
    return exitCode;
}

}  // namespace

int main(int argc, char** argv) {
    using restaurant::validators::AuthValidator;
    if (argc == 2 && std::string_view(argv[1]) == "--help") {
        std::cout << "Usage: restaurant-bootstrap-admin --email EMAIL\n"
                     "Set DB_HOST, DB_PORT, DB_NAME and DB_BOOTSTRAP_USER. Passwords are prompted on the terminal.\n";
        return 0;
    }
    if (argc != 3 || std::string_view(argv[1]) != "--email") {
        std::cerr << "Usage: restaurant-bootstrap-admin --email EMAIL\n";
        return 2;
    }

    const auto email = AuthValidator::normalizeEmail(argv[2]);
    std::string error;
    if (!AuthValidator::isValidEmail(email, error)) {
        std::cerr << "Invalid email address.\n";
        return 2;
    }

    try {
        drogon::orm::MysqlConfig mysql;
        mysql.host = setting("DB_HOST", "127.0.0.1");
        mysql.databaseName = setting("DB_NAME", "restaurant_saas");
        mysql.username = setting("DB_BOOTSTRAP_USER");
        const auto port = setting("DB_PORT", "3306");
        unsigned int parsedPort = 0;
        const auto [end, result] = std::from_chars(port.data(), port.data() + port.size(), parsedPort);
        if (!validIdentifier(mysql.username, 32) || !validIdentifier(mysql.databaseName, 64) ||
            result != std::errc{} || end != port.data() + port.size() || parsedPort == 0 || parsedPort > 65535) {
            std::cerr << "Set a valid DB_BOOTSTRAP_USER, DB_NAME and DB_PORT.\n";
            return 2;
        }
        mysql.port = static_cast<unsigned short>(parsedPort);
        mysql.connectionNumber = 1;
        mysql.name = "first-admin";
        mysql.isFast = false;
        mysql.characterSet = "utf8mb4";
        mysql.timeout = 15.0;

        Secret hash;
        {
            Secret password;
            prompt("Initial Super Admin password: ", password);
            if (password.value.size() < 16 || !AuthValidator::isValidPassword(password.value, error)) {
                std::cerr << "Use a unique password of 16–128 bytes with at least one letter and digit.\n";
                return 2;
            }
            Secret confirmation;
            prompt("Confirm Super Admin password: ", confirmation);
            if (password.value != confirmation.value) {
                std::cerr << "Passwords did not match.\n";
                return 2;
            }
            hash.value = restaurant::utils::Argon2idPasswordHasher().hash(password.value);
        }
        Secret databasePassword;
        prompt("Provisioning database password: ", databasePassword);
        if (databasePassword.value.empty()) {
            std::cerr << "A provisioning database password is required.\n";
            return 2;
        }
        mysql.password = databasePassword.value;
        return provision(std::move(mysql), email, hash.value);
    } catch (...) {
        std::cerr << "Bootstrap stopped. Use an interactive terminal and check the local configuration.\n";
        return 1;
    }
}
