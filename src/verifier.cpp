#include "vfy/frontend.hpp"
#include "vfy/verifier.hpp"

#include <fstream>

namespace vfy {

namespace {

// Сохраняет исходное отрицание каждого VC в отдельном запросе SMT-LIB.
void export_queries(const std::filesystem::path& directory, const std::string& function,
                    const std::vector<VerificationCondition>& conditions) {
    std::filesystem::create_directories(directory);
    for (const auto& condition : conditions) {
        const auto path = directory / (function + "_vc_" + std::to_string(condition.id) + ".smt2");
        std::ofstream output(path, std::ios::binary);
        output << to_smtlib(condition);
        output.close();
        if (!output) throw Diagnostic("Экспорт SMT-LIB", condition.location, "Не удалось записать " + path.string());
    }
}

} // namespace

// Считывает исходный файл целиком. Этапы вызываются только после успешного
// завершения предыдущих. Печать вердикта выполняет обработчик результатов.
VerificationResult verify_file(const std::filesystem::path& source_file, std::ostream& output,
                               const VerifierOptions& options) {
    std::ifstream input(source_file, std::ios::binary);
    if (!input) throw Diagnostic("Чтение файла", {}, "Не удалось открыть " + source_file.string());
    std::string text;
    char buffer[4096];
    while (input) {
        input.read(buffer, sizeof(buffer));
        text.append(buffer, static_cast<std::size_t>(input.gcount()));
    }
    if (input.bad() || !input.eof()) {
        throw Diagnostic("Чтение файла", {}, "Не удалось прочитать " + source_file.string());
    }
    const auto analyzed = analyze(parse(tokenize(text)));
    std::vector<VerificationCondition> conditions;
    try {
        conditions = generate_conditions(analyzed);
    } catch (const std::exception& error) {
        throw Diagnostic("Verification Engine", analyzed.program.span.begin, error.what());
    }
    if (options.smtlib_directory) {
        try {
            export_queries(*options.smtlib_directory, analyzed.program.name, conditions);
        } catch (const Diagnostic&) {
            throw;
        } catch (const std::exception& error) {
            throw Diagnostic("Экспорт SMT-LIB", analyzed.program.span.begin, error.what());
        }
    }
    const auto solver_results = check_conditions(conditions, analyzed.symbols, options.solver);
    return process_results(analyzed.program.name, source_file, conditions, solver_results,
                           output, options.output_directory, text);
}

} // namespace vfy
