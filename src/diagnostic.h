#pragma once

#include <string>

#include "token.h"

struct Diagnostic {
    std::string phase;
    Location loc;
    std::string message;
    std::string severity = "error";
    int length = 1;
};

inline std::string formatDiagnostic(const Diagnostic& d) {
    return toString(d.loc) + ": " + d.phase + " " + d.severity + ": " + d.message;
}

inline std::string formatDiagnosticJson(const Diagnostic& d) {
    auto escape = [](const std::string& value) {
        std::string result;
        for (char c : value) {
            if (c == '"' || c == '\\') result += '\\';
            if (c == '\n') result += "\\n";
            else result += c;
        }
        return result;
    };
    return "{\"phase\":\"" + escape(d.phase) + "\",\"severity\":\"" + escape(d.severity) +
           "\",\"message\":\"" + escape(d.message) + "\",\"file\":\"" + escape(d.loc.file) +
           "\",\"line\":" + std::to_string(d.loc.line) + ",\"column\":" +
           std::to_string(d.loc.col) + ",\"length\":" + std::to_string(d.length) + "}";
}
