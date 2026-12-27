#pragma once
#include "cyal/Source.h"
#include <memory>
#include <string>
#include <vector>
namespace cyal {
enum class Severity : std::uint8_t { error, warning };
// The numbers are stable and documented in docs/Language.fr.md. Messages may be reworded.
enum class DiagnosticCode : std::uint16_t {
    unknownCharacter = 101,
    unterminatedComment = 102,
    unterminatedString = 103,
    invalidNumber = 104,
    invalidSource = 105,
    expected = 201,
    notSupported = 202,
    tooDeep = 203,
    duplicateName = 301,
    duplicateIdentifier = 302,
    missingIdentifier = 303,
    invalidIdentifier = 304,
    unknownName = 305,
    recursiveType = 306,
    circularImport = 307,
    damagedImport = 308,
    incompatibleConnection = 401,
    channelMismatch = 402,
    precisionLoss = 403,
    integerMix = 404,
    invalidChannelCount = 405,
    invalidType = 406,
    invalidTarget = 407,
    invalidRange = 408,
    unrepresentableNumber = 409,
    invalidArguments = 410,
    wrongRate = 411,
    outOfRange = 412,
    instantaneousCycle = 501,
    inputAlreadyDriven = 502,
    wrongDirection = 503,
    parameterAlreadyDriven = 504,
    invalidBody = 505,
    outputNotWritten = 506,
    programTooLarge = 507,
    unconnected = 551 // 552 was used until version 0.4.
};
// Another place that explains the diagnostic.
struct DiagnosticNote {
    Span span;
    std::string message;
    std::uint32_t file = 0; // As below.
};
// Replaces a part of the text, or adds something there when the span is empty.
struct DiagnosticFix {
    Span span;
    std::string text;
};
struct Diagnostic {
    DiagnosticCode code = DiagnosticCode::expected;
    Severity severity = Severity::error;
    Span span;
    std::string message;
    std::vector<DiagnosticNote> notes;
    std::string suggestion; // Text the author could write; empty when there is no single fix.
    // The correction, ready to be applied all at once to the file of the diagnostic. Another
    // error may stay: compile again after each one.
    std::vector<DiagnosticFix> fixes{};
    // The one of the spans: 0 for the text compiled, otherwise a file that it imports, counted
    // from 1 in the order of Compilation::imported.
    std::uint32_t file = 0;
};
[[nodiscard]] bool hasErrors(const std::vector<Diagnostic>&) noexcept;
// "file:line:column: error CY0401: message", the source line with a marker, then the notes.
[[nodiscard]] std::string
format(const SourceFile&, const Diagnostic&,
       const std::vector<std::shared_ptr<const SourceFile>>& imported = {});
// All of them as JSON, for a tool: {"schema", "valid", "file", "imported", "diagnostics"}. Lines
// and columns are those of Position; begin and end are bytes, as in Span.
[[nodiscard]] std::string
toJson(const SourceFile&, const std::vector<Diagnostic>&,
       const std::vector<std::shared_ptr<const SourceFile>>& imported = {});
} // namespace cyal
