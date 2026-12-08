#include "vfy/verifier.hpp"

#include <charconv>
#include <iostream>

namespace {

void usage(std::ostream& output) {
    output << "Использование: vfy [--timeout-ms N] [--output-dir КАТАЛОГ] "
              "[--cross-check] [--smtlib-dir КАТАЛОГ] [ФАЙЛ.vfy]\n";
}

} // namespace

int main(int argc, char** argv) {
    vfy::VerifierOptions options;
    std::string path;
    for (int i = 1; i < argc; ++i) {
        const std::string_view argument = argv[i];
        if (argument == "--help") {
            usage(std::cout);
            return 0;
        }
        if (argument == "--timeout-ms" && i + 1 < argc) {
            const std::string_view value = argv[++i];
            const auto parsed = std::from_chars(value.data(), value.data() + value.size(),
                                                options.solver.timeout_ms);
            if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size()) {
                std::cerr << "Таймаут должен быть целым неотрицательным числом миллисекунд.\n";
                return 1;
            }
        } else if (argument == "--output-dir" && i + 1 < argc) {
            options.output_directory = argv[++i];
        } else if (argument == "--cross-check") {
            options.solver.cross_check = true;
        } else if (argument == "--smtlib-dir" && i + 1 < argc) {
            options.smtlib_directory = argv[++i];
        } else if (!argument.starts_with("--") && path.empty()) {
            path = argument;
        } else {
            usage(std::cerr);
            return 1;
        }
    }
    if (path.empty()) {
        std::cout << "Введите путь к файлу .vfy для проверки:\n> " << std::flush;
        if (!std::getline(std::cin, path) || path.empty()) {
            std::cerr << "Путь не указан.\n";
            return 1;
        }
    }
    try {
        const auto result = vfy::verify_file(path, std::cout, options);
        switch (result.verdict) {
        case vfy::Verdict::Proved: return 0;
        case vfy::Verdict::Failed: return 2;
        case vfy::Verdict::Unknown: return 3;
        }
    } catch (const vfy::Diagnostic& error) {
        std::cerr << path << ':' << error.location.line << ':' << error.location.column
                  << " [" << error.stage << "] " << error.what() << '\n';
    } catch (const std::exception& error) {
        std::cerr << "Ошибка выполнения: " << error.what() << '\n';
    }
    return 1;
}
