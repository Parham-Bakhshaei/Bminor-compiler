#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <string>

#include "ast.h"
#include "highlighter.h"
#include "lexer.h"
#include "parser.h"
#include "semantic.h"

namespace {

std::string escapeNewlines(const std::string& s) {
    std::string out;
    for (char c : s) {
        if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else out += c;
    }
    return out;
}

bool readFile(const std::string& path, std::string& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::stringstream buffer;
    buffer << in.rdbuf();
    out = buffer.str();
    return true;
}

void usage() {
    std::cerr <<
        "usage: bminor [options] <file.bminor>\n"
        "  --tokens            print the token stream\n"
        "  --ast               print the syntax tree\n"
        "  --check             run semantic analysis\n"
        "  --symbols           print the hierarchical symbol table\n"
        "  --complete=LINE:COL list visible completion candidates\n"
        "  --hover=LINE:COL   show symbol information at a position\n"
        "  --diagnostics=json emit structured diagnostics\n"
        "  --highlight=ansi    colored source for the terminal (default)\n"
        "  --highlight=html    standalone HTML page\n"
        "  --highlight=plain   the source without colors\n"
        "  -o <file>           write the output to a file instead of stdout\n";
}

void printTokens(const std::vector<Token>& tokens, std::ostream& out) {
    for (const Token& t : tokens) {
        if (t.type == TokenType::WHITESPACE) continue;
        out << t.loc.line << ":" << t.loc.col << "\t" << tokenTypeName(t.type)
            << "\t" << escapeNewlines(t.lexeme) << "\n";
    }
}

}  

int main(int argc, char** argv) {
    enum class Mode { Tokens, Ast, Highlight, Check, Symbols, Complete, Hover };
    Mode mode = Mode::Highlight;
    Format format = Format::Ansi;
    std::string path;
    std::string outputPath;
    std::string position;
    bool jsonDiagnostics = false;

    for (int i = 1; i < argc; i++) {
        std::string arg = argv[i];
        if (arg == "--tokens") {
            mode = Mode::Tokens;
        } else if (arg == "--ast") {
            mode = Mode::Ast;
        } else if (arg == "--check") {
            mode = Mode::Check;
        } else if (arg == "--symbols") {
            mode = Mode::Symbols;
        } else if (arg.rfind("--complete=", 0) == 0) {
            mode = Mode::Complete;
            position = arg.substr(11);
        } else if (arg.rfind("--hover=", 0) == 0) {
            mode = Mode::Hover;
            position = arg.substr(8);
        } else if (arg == "--diagnostics=json") {
            jsonDiagnostics = true;
        } else if (arg == "--highlight=ansi") {
            mode = Mode::Highlight;
            format = Format::Ansi;
        } else if (arg == "--highlight=html") {
            mode = Mode::Highlight;
            format = Format::Html;
        } else if (arg == "--highlight=plain") {
            mode = Mode::Highlight;
            format = Format::PlainText;
        } else if (arg == "-o" && i + 1 < argc) {
            outputPath = argv[++i];
        } else if (!arg.empty() && arg[0] == '-') {
            usage();
            return 2;
        } else {
            path = arg;
        }
    }
    if (path.empty()) {
        usage();
        return 2;
    }

    std::string source;
    if (!readFile(path, source)) {
        std::cerr << "bminor: cannot open '" << path << "'\n";
        return 2;
    }


    Lexer lexer(source, path);
    std::vector<Token> tokens = lexer.tokenize();
    std::vector<Diagnostic> errors = lexer.errors();

    std::ostringstream out;
    SemanticAnalyzer semantic;
    NodePtr program;
    if (mode == Mode::Tokens) {
        printTokens(tokens, out);
    } else {
        Parser parser(tokens);
        program = parser.parseProgram();
        errors.insert(errors.end(), parser.errors().begin(), parser.errors().end());
        semantic.analyze(*program);
        errors.insert(errors.end(), semantic.diagnostics().begin(), semantic.diagnostics().end());
        if (mode == Mode::Ast) {
            dumpAst(*program, out);
        } else if (mode == Mode::Highlight) {
            Highlighter highlighter;
            highlighter.analyze(*program);
            out << highlighter.render(tokens, format, path);
        } else if (mode == Mode::Symbols) {
            for (const ScopeInfo& scope : semantic.scopes()) {
                out << "Scope " << scope.id << " " << scope.label << " parent=" << scope.parent << "\n";
                for (const auto& entry : scope.symbols) {
                    const SymbolInfo& symbol = entry.second;
                    out << "  " << symbol.kind << " " << symbol.name << " : " << symbol.type
                        << " defined=" << toString(symbol.definition)
                        << " initialized=" << (symbol.initialized ? "true" : "false")
                        << " used=" << (symbol.used ? "true" : "false") << "\n";
                    if (!symbol.signature.empty()) out << "    signature=" << symbol.signature << "\n";
                    for (const Location& reference : symbol.references)
                        out << "    reference=" << toString(reference) << "\n";
                }
            }
        } else if (mode == Mode::Complete || mode == Mode::Hover) {
            {
                size_t separator = position.find(':');
                if (separator == std::string::npos) {
                    std::cerr << "position must be LINE:COL\n";
                    return 2;
                }
                int line = std::stoi(position.substr(0, separator));
                int column = std::stoi(position.substr(separator + 1));
                if (mode == Mode::Complete) {
                    std::string prefix;
                    for (const Token& token : tokens) {
                        if (token.loc.line == line && token.loc.col < column &&
                            token.type == TokenType::IDENT &&
                            token.loc.col + static_cast<int>(token.lexeme.size()) >= column)
                            prefix = token.lexeme.substr(0, static_cast<size_t>(column - token.loc.col));
                    }
                    std::string expectedType;
                    int openIndex = -1;
                    int nesting = 0;
                    int argumentIndex = 0;
                    for (size_t i = 0; i < tokens.size(); ++i) {
                        const Token& token = tokens[i];
                        if (token.loc.line > line || (token.loc.line == line && token.loc.col >= column)) break;
                        if (token.type == TokenType::LPAREN) {
                            if (nesting == 0) {
                                openIndex = static_cast<int>(i);
                                argumentIndex = 0;
                            }
                            ++nesting;
                        } else if (token.type == TokenType::RPAREN && nesting > 0) {
                            --nesting;
                            if (nesting == 0) openIndex = -1;
                        } else if (token.type == TokenType::COMMA && nesting == 1 && openIndex >= 0) {
                            ++argumentIndex;
                        }
                    }
                    if (openIndex > 0 && tokens[static_cast<size_t>(openIndex - 1)].type == TokenType::IDENT) {
                        const Token& functionToken = tokens[static_cast<size_t>(openIndex - 1)];
                        const SymbolInfo* function = semantic.lookupAt(functionToken.lexeme, line, column);
                        if (function && function->kind == "function") {
                            std::string parameters = function->signature.substr(1, function->signature.find(')') - 1);
                            std::stringstream parameterStream(parameters);
                            std::string parameter;
                            for (int i = 0; i <= argumentIndex && std::getline(parameterStream, parameter, ','); ++i) {
                                if (i == argumentIndex) {
                                    size_t first = parameter.find_first_not_of(' ');
                                    if (first != std::string::npos) expectedType = parameter.substr(first);
                                }
                            }
                        }
                    }
                    std::map<std::string, const SymbolInfo*> candidates;
                    for (const SymbolInfo* symbol : semantic.visibleAt(line, column)) {
                        if (symbol->name.rfind(prefix, 0) == 0 &&
                            (expectedType.empty() || symbol->type == expectedType))
                            candidates[symbol->name] = symbol;
                    }
                    for (const auto& candidate : candidates)
                        out << candidate.first << "\t" << candidate.second->kind << "\t" << candidate.second->type << "\n";
                    if (prefix.empty() && expectedType.empty()) out << "integer\nboolean\nchar\nstring\n";
                } else {
                    const Token* selected = nullptr;
                    for (const Token& token : tokens) {
                        if (token.loc.line == line && token.loc.col <= column &&
                            column < token.loc.col + static_cast<int>(token.lexeme.size())) {
                            selected = &token;
                            break;
                        }
                    }
                    if (selected && selected->type == TokenType::IDENT) {
                        const SymbolInfo* symbol = semantic.lookupAt(selected->lexeme, line, column);
                        if (symbol) {
                            out << symbol->name << "\n" << symbol->kind << "\n" << symbol->type << "\n";
                            if (!symbol->signature.empty()) out << symbol->signature << "\n";
                            out << toString(symbol->definition) << "\n";
                        }
                    }
                }
            }
        }
    }

    if (outputPath.empty()) {
        std::cout << out.str() << std::flush;
    } else {
        std::ofstream file(outputPath, std::ios::binary);
        if (!file) {
            std::cerr << "bminor: cannot write '" << outputPath << "'\n";
            return 2;
        }
        file << out.str();
    }

    bool hasErrors = false;
    for (const Diagnostic& d : errors) {
        if (d.severity == "error") hasErrors = true;
        if (mode != Mode::Complete && mode != Mode::Hover)
            std::cerr << (jsonDiagnostics ? formatDiagnosticJson(d) : formatDiagnostic(d)) << "\\n";
    }
    return hasErrors && mode != Mode::Complete && mode != Mode::Hover ? 1 : 0;
}
