#pragma once

#include "vfy/solver.hpp"

#include <filesystem>
#include <iosfwd>

namespace vfy {

enum class Verdict { Proved, Failed, Unknown };

struct VCReportEntry {
    VerificationCondition condition;
    SolverResult result;
};

struct VerificationResult {
    Verdict verdict = Verdict::Unknown;
    std::vector<VCReportEntry> conditions;
    std::optional<std::filesystem::path> counterexample_file;
    std::vector<std::string> warnings;
};

VerificationResult process_results(const std::string& function_name, const std::filesystem::path& source_file,
                                   const std::vector<VerificationCondition>& conditions,
                                   const std::vector<SolverResult>& results, std::ostream& output,
                                   const std::filesystem::path& output_directory = "counterexamples",
                                   std::string_view source_text = {});

struct VerifierOptions {
    SolverOptions solver;
    std::filesystem::path output_directory = "counterexamples";
    std::optional<std::filesystem::path> smtlib_directory;
};

VerificationResult verify_file(const std::filesystem::path& source_file, std::ostream& output,
                               const VerifierOptions& options = {});

} // namespace vfy
