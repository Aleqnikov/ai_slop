#include "vfy/verifier.hpp"

#include <cerrno>
#include <cstdio>
#include <ctime>
#include <iomanip>
#include <sstream>
#include <system_error>
#include <unordered_map>
#include <utility>

namespace vfy {
namespace {

[[noreturn]] void error(const std::string& message) {
    throw Diagnostic("Result Processor", {}, message);
}

std::string_view status_name(SolverStatus status) {
    switch (status) {
    case SolverStatus::Unsat: return "UNSAT";
    case SolverStatus::Sat: return "SAT";
    case SolverStatus::Unknown: return "UNKNOWN";
    }
    error("Некорректный статус решателя");
}

std::string_view verdict_name(Verdict verdict) {
    switch (verdict) {
    case Verdict::Proved: return "PROVED (доказано)";
    case Verdict::Failed: return "FAILED (опровергнуто)";
    case Verdict::Unknown: return "UNKNOWN (неизвестно)";
    }
    error("Некорректный вердикт");
}

std::string fraction(const RationalValue& rational) {
    return rational.numerator + "/" + rational.denominator;
}

std::string show_value(const ModelData& value) {
    if (const auto* integer = std::get_if<std::string>(&value)) return *integer;
    if (const auto* rational = std::get_if<RationalValue>(&value)) return fraction(*rational);
    const auto& coefficients = std::get<std::vector<RationalValue>>(value);
    std::string result = "[";
    for (std::size_t i = 0; i < coefficients.size(); ++i) {
        if (i != 0) result += ", ";
        result += fraction(coefficients[i]);
    }
    return result + "]";
}

// Показывает позицию VC в той же версии текста, которую прочитал Parser.
void write_source_position(std::ostream& output, std::string_view text, SourceLocation location) {
    for (std::size_t line = 1; line < location.line; ++line) {
        const auto end = text.find_first_of("\r\n");
        if (end == std::string_view::npos) return;
        const bool crlf = text[end] == '\r' && text.substr(end + 1).starts_with('\n');
        text.remove_prefix(end + (crlf ? 2 : 1));
    }
    const auto source_line = text.substr(0, text.find_first_of("\r\n"));
    if (source_line.empty()) return;
    output << "    " << source_line << "\n    ";
    for (std::size_t i = 0; i + 1 < location.column && i < source_line.size(); ++i) {
        output << (source_line[i] == '\t' ? '\t' : ' ');
    }
    output << "^\n";
}

// Формирует общий блок всех SAT-моделей в порядке исходных VC.
// Консоль и TXT получают одну и ту же строку.
std::string counterexample_text(const std::string& function, const std::filesystem::path& source,
                                const std::vector<VCReportEntry>& entries, std::string_view source_text) {
    std::ostringstream report;
    report << "КОНТРПРИМЕРЫ\nФункция: " << function << "\nФайл: " << source.string() << '\n';
    for (const auto& entry : entries) {
        if (entry.result.status != SolverStatus::Sat) continue;
        const auto& condition = entry.condition;
        const auto& example = *entry.result.counterexample;
        report << "\nVC #" << condition.id << " [" << kind_name(condition.kind) << "]\n"
               << condition.description << '\n'
               << "Строка " << condition.location.line << ", столбец " << condition.location.column << '\n';
        write_source_position(report, source_text, condition.location);
        report << "Модель отрицания VC:\n";
        for (const auto& value : example.values) {
            report << "    " << value.name << " (" << type_name(value.type) << ") = " << show_value(value.value);
            if (value.completed) report << " (часть полей дополнена Z3)";
            report << '\n';
        }
        for (const auto& name : example.unavailable) {
            report << "    " << name << ": модель не задаёт полное значение\n";
        }
        if (example.values.empty() && example.unavailable.empty()) {
            report << "    В условии нет свободных переменных.\n";
        }
        report << "Условие: " << format(*condition.formula) << '\n'
               << "----------------------------------------\n";
    }
    return report.str();
}

std::string safe_name(const std::string& input) {
    std::string result;
    for (const char ch : input) {
        const bool letter = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z');
        const bool digit = ch >= '0' && ch <= '9';
        result += letter || digit || ch == '_' ? ch : '_';
    }
    return result.empty() ? "function" : result;
}

std::string timestamp(std::time_t time) {
    std::tm local{};
#ifdef _WIN32
    if (localtime_s(&local, &time) != 0) throw std::runtime_error("Не удалось получить локальное время");
#else
    if (!localtime_r(&time, &local)) throw std::runtime_error("Не удалось получить локальное время");
#endif
    std::ostringstream result;
    result << std::put_time(&local, "%Y%m%d_%H%M%S");
    return result.str();
}

// Открывает только новый файл. Суффикс разрешает коллизию одновременных
// запусков, а при ошибке записи удаляется созданный неполный отчёт.
std::filesystem::path save_report(const std::filesystem::path& directory, const std::string& function,
                                  std::time_t time, const std::string& text) {
    std::filesystem::create_directories(directory);
    const std::string stem = safe_name(function) + "_" + timestamp(time);
    for (std::size_t attempt = 0; ; ++attempt) {
        const auto suffix = attempt == 0 ? "" : "_" + std::to_string(attempt);
        const auto path = directory / (stem + suffix + "_counterexamples.txt");
#ifdef _WIN32
        auto* file = _wfopen(path.c_str(), L"wbx");
#else
        auto* file = std::fopen(path.c_str(), "wbx");
#endif
        if (!file) {
            if (errno == EEXIST) continue;
            throw std::filesystem::filesystem_error("Не удалось открыть отчёт", path,
                                                     {errno, std::generic_category()});
        }
        const auto written = std::fwrite(text.data(), 1, text.size(), file);
        const int error_code = std::fclose(file);
        if (written == text.size() && error_code == 0) return path;
        std::error_code ignored;
        std::filesystem::remove(path, ignored);
        throw std::runtime_error("Не удалось полностью записать " + path.string());
    }
}

} // namespace

// Сопоставляет результаты с условиями по id. Приоритет вердиктов
// Failed > Unknown > Proved. Ошибка записи отчёта сохраняется как предупреждение.
VerificationResult process_results(const std::string& function_name, const std::filesystem::path& source_file,
                                   const std::vector<VerificationCondition>& conditions,
                                   const std::vector<SolverResult>& results, std::ostream& output,
                                   const std::filesystem::path& output_directory,
                                   std::string_view source_text) {
    const auto time = std::time(nullptr);
    if (conditions.empty() || results.size() != conditions.size()) {
        error("Нет полного набора результатов VC");
    }
    std::unordered_map<std::size_t, const SolverResult*> by_id;
    for (const auto& result : results) {
        if (!by_id.emplace(result.vc_id, &result).second) {
            error("Повтор результата для VC #" + std::to_string(result.vc_id));
        }
    }

    VerificationResult report;
    std::size_t proved = 0;
    std::size_t failed = 0;
    std::size_t unknown = 0;
    for (const auto& condition : conditions) {
        const auto found = by_id.find(condition.id);
        if (found == by_id.end() || !condition.formula) {
            error("Нет формулы или единственного результата для VC #" + std::to_string(condition.id));
        }
        const SolverResult& result = *found->second;
        by_id.erase(found);
        switch (result.status) {
        case SolverStatus::Unsat: ++proved; break;
        case SolverStatus::Sat:
            if (!result.counterexample) error("В результате SAT отсутствует модель");
            ++failed;
            break;
        case SolverStatus::Unknown: ++unknown; break;
        default: error("Некорректный статус решателя");
        }
        report.conditions.push_back({condition, result});
    }

    if (failed != 0) report.verdict = Verdict::Failed;
    else if (unknown != 0) report.verdict = Verdict::Unknown;
    else report.verdict = Verdict::Proved;
    output << "Функция: " << function_name << "\nФайл: " << source_file.string()
           << "\nВердикт: " << verdict_name(report.verdict) << "\nУсловий: " << conditions.size()
           << " (UNSAT: " << proved << ", SAT: " << failed << ", UNKNOWN: " << unknown << ")\n";
    for (const auto& entry : report.conditions) {
        output << "  VC #" << entry.condition.id << " [" << kind_name(entry.condition.kind) << "] "
               << status_name(entry.result.status);
        if (entry.result.propositional_status) {
            output << " (PicoSAT: " << status_name(*entry.result.propositional_status) << ')';
        }
        output << '\n';
        if (entry.result.status == SolverStatus::Unknown) {
            output << "    Причина: "
                   << (entry.result.reason.empty() ? "не указана" : entry.result.reason) << '\n';
        }
    }

    if (failed != 0) {
        const auto text = counterexample_text(function_name, source_file, report.conditions, source_text);
        output << '\n' << text;
        try {
            report.counterexample_file = save_report(output_directory, function_name, time, text);
            output << "Отчёт: " << report.counterexample_file->string() << '\n';
        } catch (const std::exception& failure) {
            report.warnings.emplace_back(failure.what());
            output << "Предупреждение: " << failure.what() << '\n';
        }
    }
    return report;
}

} // namespace vfy
