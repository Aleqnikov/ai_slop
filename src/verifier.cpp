#include "vfy/frontend.hpp"
#include "vfy/verifier.hpp"

#include <fstream>

namespace vfy {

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
    const auto solver_results = check_conditions(conditions, analyzed.symbols, options.solver);
    return process_results(analyzed.program.name, source_file, conditions, solver_results,
                           output, options.output_directory);
}

} // namespace vfy
