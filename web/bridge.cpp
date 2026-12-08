#include "vfy/verifier.hpp"

#include <emscripten/bind.h>
#include <fstream>
#include <sstream>

namespace {

using emscripten::val;

const char* status_name(vfy::SolverStatus status) {
    switch (status) {
    case vfy::SolverStatus::Unsat: return "UNSAT";
    case vfy::SolverStatus::Sat: return "SAT";
    case vfy::SolverStatus::Unknown: return "UNKNOWN";
    }
    throw std::logic_error("Неизвестный ответ решателя");
}

const char* verdict_name(vfy::Verdict verdict) {
    switch (verdict) {
    case vfy::Verdict::Proved: return "PROVED";
    case vfy::Verdict::Failed: return "FAILED";
    case vfy::Verdict::Unknown: return "UNKNOWN";
    }
    throw std::logic_error("Неизвестный вердикт");
}

std::string ratio(const vfy::RationalValue& value) {
    return value.numerator + "/" + value.denominator;
}

// Оставляет математические целые и дроби строками, чтобы браузер
// не округлял значения при преобразовании в JavaScript Number.
std::string model_text(const vfy::ModelData& data) {
    if (const auto* integer = std::get_if<std::string>(&data)) return *integer;
    if (const auto* rational = std::get_if<vfy::RationalValue>(&data)) return ratio(*rational);
    const auto& polynomial = std::get<std::vector<vfy::RationalValue>>(data);
    std::string text = "[";
    for (std::size_t i = 0; i < polynomial.size(); ++i) {
        if (i != 0) text += ", ";
        text += ratio(polynomial[i]);
    }
    return text + "]";
}

val serialize_condition(const vfy::VCReportEntry& entry) {
    const auto& condition = entry.condition;
    const auto& result = entry.result;
    auto data = val::object();
    data.set("id", condition.id);
    data.set("kind", std::string(vfy::kind_name(condition.kind)));
    data.set("line", condition.location.line);
    data.set("column", condition.location.column);
    data.set("description", condition.description);
    data.set("status", std::string(status_name(result.status)));
    data.set("reason", result.reason);
    if (result.propositional_status) {
        data.set("crossCheck", std::string(status_name(*result.propositional_status)));
    }
    if (result.counterexample) {
        auto values = val::array();
        for (const auto& value : result.counterexample->values) {
            auto member = val::object();
            member.set("name", value.name);
            member.set("type", vfy::type_name(value.type));
            member.set("value", model_text(value.value));
            member.set("completed", value.completed);
            values.call<void>("push", member);
        }
        auto unavailable = val::array();
        for (const auto& name : result.counterexample->unavailable) {
            unavailable.call<void>("push", name);
        }
        data.set("values", values);
        data.set("unavailable", unavailable);
    }
    return data;
}

val diagnostic(const std::string& stage, const char* message, vfy::SourceLocation location) {
    auto data = val::object();
    data.set("stage", stage);
    data.set("message", std::string(message));
    data.set("line", location.line);
    data.set("column", location.column);
    auto result = val::object();
    result.set("error", data);
    return result;
}

// Запускает тот же конвейер, что и CLI. Вход и отчёт живут только
// в виртуальной файловой системе WebAssembly внутри Web Worker.
val verify(const std::string& source, unsigned resource_limit, bool cross_check) {
    constexpr auto filename = "editor.vfy";
    try {
        std::ofstream input(filename, std::ios::binary);
        input.write(source.data(), source.size());
        input.close();
        if (!input) throw std::runtime_error("Не удалось записать исходник во временный файл");

        vfy::VerifierOptions options;
        // Лимит rlimit работает и в однопоточном Z3. Таймер Z3
        // требует отдельного системного потока.
        const unsigned budget = resource_limit == 0 ? 20'000'000u : resource_limit;
        options.solver = {0, cross_check, budget};
        std::ostringstream output;
        const auto verified = vfy::verify_file(filename, output, options);

        auto result = val::object();
        result.set("verdict", std::string(verdict_name(verified.verdict)));
        result.set("output", output.str());
        auto conditions = val::array();
        for (const auto& entry : verified.conditions) {
            conditions.call<void>("push", serialize_condition(entry));
        }
        result.set("conditions", conditions);
        if (verified.counterexample_file) {
            std::ifstream report(*verified.counterexample_file, std::ios::binary);
            if (report) {
                std::ostringstream text;
                text << report.rdbuf();
                result.set("report", text.str());
                result.set("reportName", verified.counterexample_file->filename().string());
            }
            report.close();
            std::error_code ignored;
            std::filesystem::remove(*verified.counterexample_file, ignored);
        }
        return result;
    } catch (const vfy::Diagnostic& error) {
        return diagnostic(error.stage, error.what(), error.location);
    } catch (const std::exception& error) {
        return diagnostic("Верификация", error.what(), {0, 0});
    }
}

} // namespace

EMSCRIPTEN_BINDINGS(vfy_web) {
    emscripten::function("verify", &verify);
}
