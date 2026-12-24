#pragma once

#include <map>
#include <memory>
#include <string>
#include <vector>

#include "ast.h"
#include "diagnostic.h"

struct SymbolInfo {
    std::string name;
    std::string kind;
    std::string type;
    std::string signature;
    Location definition;
    std::vector<Location> references;
    bool initialized = false;
    bool used = false;
    int scopeId = 0;
};

struct ScopeInfo {
    int id = 0;
    int parent = -1;
    std::string label;
    Location location;
    int endLine = 0;
    std::map<std::string, SymbolInfo> symbols;
};

class SemanticAnalyzer {
public:
    void analyze(Node& program);
    const std::vector<Diagnostic>& diagnostics() const;
    const std::vector<ScopeInfo>& scopes() const;
    const SymbolInfo* lookupAt(const std::string& name, int line, int column) const;
    std::vector<const SymbolInfo*> visibleAt(int line, int column) const;

private:
    int createScope(int parent, const std::string& label, const Location& loc);
    std::string typeOf(const Node& node) const;
    void validateType(Node& node, int scope);
    std::string signatureOf(const Node& typeNode) const;
    void declareGlobals(Node& program);
    void analyzeNode(Node& node, int scope, const std::string& returnType);
    void analyzeFunction(Node& node, int scope);
    void analyzeBlock(Node& node, int parent, const std::string& returnType, bool create);
    std::string analyzeExpr(Node& node, int scope, bool read = true);
    void analyzeDeclaration(Node& node, int scope, const std::string& returnType);
    SymbolInfo* resolve(const std::string& name, int scope);
    bool declare(SymbolInfo symbol, int scope);
    void report(const Location& loc, const std::string& severity, const std::string& message, int length = 1);
    bool compatible(const std::string& expected, const std::string& actual) const;
    bool isNumeric(const std::string& type) const;
    bool isComparable(const std::string& type) const;

    std::vector<ScopeInfo> scopes_;
    std::vector<Diagnostic> diagnostics_;
    std::map<std::pair<int, int>, SymbolInfo*> resolved_;
    std::map<std::pair<int, int>, std::string> inferred_;
    std::map<std::string, int> globalDeclarations_;
};
