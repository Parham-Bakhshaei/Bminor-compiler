#include "semantic.h"

#include <algorithm>
#include <functional>
#include <sstream>

namespace {
std::string joinTypes(const std::vector<std::string>& values) {
    std::string result = "(";
    for (size_t i = 0; i < values.size(); ++i) {
        if (i) result += ", ";
        result += values[i];
    }
    return result + ")";
}
}

void SemanticAnalyzer::report(const Location& loc, const std::string& severity, const std::string& message, int length) {
    diagnostics_.push_back({"semantic", loc, message, severity, length});
}

int SemanticAnalyzer::createScope(int parent, const std::string& label, const Location& loc) {
    ScopeInfo scope;
    scope.id = static_cast<int>(scopes_.size());
    scope.parent = parent;
    scope.label = label;
    scope.location = loc;
    scopes_.push_back(scope);
    return scope.id;
}

std::string SemanticAnalyzer::typeOf(const Node& node) const {
    if (node.kind == NodeKind::BasicType) return node.text;
    if (node.kind == NodeKind::ArrayType) {
        if (node.children.empty()) return "array";
        return "array[" + typeOf(*node.children[0]) + "]";
    }
    if (node.kind == NodeKind::FuncType) {
        if (node.children.empty()) return "function";
        std::vector<std::string> params;
        for (size_t i = 1; i < node.children.size(); ++i) params.push_back(typeOf(*node.children[i]->children[0]));
        return "function" + joinTypes(params) + " -> " + typeOf(*node.children[0]);
    }
    return "unknown";
}

std::string SemanticAnalyzer::signatureOf(const Node& node) const {
    if (node.kind != NodeKind::FuncType || node.children.empty()) return "";
    std::vector<std::string> params;
    for (size_t i = 1; i < node.children.size(); ++i) params.push_back(typeOf(*node.children[i]->children[0]));
    return joinTypes(params) + " -> " + typeOf(*node.children[0]);
}

void SemanticAnalyzer::validateType(Node& node, int scope) {
    if (node.kind == NodeKind::ArrayType) {
        if (node.children.size() > 1) {
            std::string sizeType = analyzeExpr(*node.children[1], scope);
            if (sizeType != "integer") report(node.children[1]->loc, "error", "array size must be integer");
        }
        if (!node.children.empty()) validateType(*node.children[0], scope);
    } else if (node.kind == NodeKind::FuncType) {
        for (auto& child : node.children) validateType(*child, scope);
    } else if (node.kind == NodeKind::Param && !node.children.empty()) {
        validateType(*node.children[0], scope);
    }
}

bool SemanticAnalyzer::declare(SymbolInfo symbol, int scope) {
    auto& entries = scopes_[scope].symbols;
    auto found = entries.find(symbol.name);
    if (found != entries.end()) {
        if (found->second.kind == "function" && symbol.kind == "function" &&
            found->second.signature == symbol.signature) {
            if (symbol.initialized) found->second.initialized = true;
            return true;
        }
        report(symbol.definition, "error", "duplicate declaration of '" + symbol.name + "'", static_cast<int>(symbol.name.size()));
        return false;
    }
    symbol.scopeId = scope;
    entries.emplace(symbol.name, std::move(symbol));
    return true;
}

SymbolInfo* SemanticAnalyzer::resolve(const std::string& name, int scope) {
    for (int current = scope; current >= 0; current = scopes_[current].parent) {
        auto it = scopes_[current].symbols.find(name);
        if (it != scopes_[current].symbols.end()) return &it->second;
    }
    return nullptr;
}

void SemanticAnalyzer::declareGlobals(Node& program) {
    for (auto& child : program.children) {
        if (child->kind != NodeKind::VarDecl && child->kind != NodeKind::FuncDecl) continue;
        SymbolInfo symbol;
        symbol.name = child->text;
        symbol.kind = child->kind == NodeKind::FuncDecl ? "function" : "variable";
        symbol.type = typeOf(*child->children[0]);
        symbol.signature = child->kind == NodeKind::FuncDecl ? signatureOf(*child->children[0]) : "";
        symbol.definition = child->loc;
        symbol.initialized = child->kind == NodeKind::FuncDecl;
        declare(std::move(symbol), 0);
    }
}

bool SemanticAnalyzer::isNumeric(const std::string& type) const {
    return type == "integer";
}

bool SemanticAnalyzer::isComparable(const std::string& type) const {
    return type == "integer" || type == "boolean" || type == "char" || type == "string";
}

bool SemanticAnalyzer::compatible(const std::string& expected, const std::string& actual) const {
    return expected == actual || expected == "auto" || actual == "unknown";
}

std::string SemanticAnalyzer::analyzeExpr(Node& node, int scope, bool read) {
    std::string result = "unknown";
    if (node.kind == NodeKind::IntLiteral) result = "integer";
    else if (node.kind == NodeKind::BoolLiteral) result = "boolean";
    else if (node.kind == NodeKind::CharLiteral) result = "char";
    else if (node.kind == NodeKind::StringLiteral) result = "string";
    else if (node.kind == NodeKind::Identifier) {
        SymbolInfo* symbol = resolve(node.text, scope);
        if (!symbol) {
            report(node.loc, "error", "undefined symbol '" + node.text + "'", static_cast<int>(node.text.size()));
        } else {
            result = symbol->type;
            if (symbol->scopeId == 0 && symbol->definition.line > node.loc.line)
                report(node.loc, "error", "symbol '" + node.text + "' is used before its declaration", static_cast<int>(node.text.size()));
            if (read) {
                symbol->used = true;
                symbol->references.push_back(node.loc);
                if (!symbol->initialized) report(node.loc, "warning", "variable '" + node.text + "' may be used before initialization", static_cast<int>(node.text.size()));
            }
            resolved_[{node.loc.line, node.loc.col}] = symbol;
        }
    } else if (node.kind == NodeKind::AssignExpr) {
        std::string target = analyzeExpr(*node.children[0], scope, false);
        std::string value = analyzeExpr(*node.children[1], scope);
        if (!compatible(target, value)) report(node.loc, "error", "cannot assign " + value + " to " + target);
        Node* lhs = node.children[0].get();
        if (lhs->kind == NodeKind::Identifier) {
            if (SymbolInfo* symbol = resolve(lhs->text, scope)) {
                symbol->initialized = true;
                resolved_[{lhs->loc.line, lhs->loc.col}] = symbol;
            }
        }
        result = target;
    } else if (node.kind == NodeKind::BinaryExpr) {
        std::string left = analyzeExpr(*node.children[0], scope);
        std::string right = analyzeExpr(*node.children[1], scope);
        const std::string& op = node.text;
        if (op == "+" || op == "-" || op == "*" || op == "/" || op == "%" || op == "^") {
            if (!isNumeric(left) || !isNumeric(right)) report(node.loc, "error", "operator '" + op + "' requires integer operands");
            result = "integer";
        } else if (op == "&&" || op == "||") {
            if (left != "boolean" || right != "boolean") report(node.loc, "error", "operator '" + op + "' requires boolean operands");
            result = "boolean";
        } else {
            if (left != right || !isComparable(left)) report(node.loc, "error", "operator '" + op + "' requires matching comparable operands");
            if ((op == "<" || op == "<=" || op == ">" || op == ">=") && left != "integer" && left != "char")
                report(node.loc, "error", "ordered comparison requires integer or char operands");
            result = "boolean";
        }
    } else if (node.kind == NodeKind::UnaryExpr) {
        std::string operand = analyzeExpr(*node.children[0], scope);
        if (node.text == "-" && operand != "integer") report(node.loc, "error", "unary '-' requires an integer operand");
        if (node.text == "!" && operand != "boolean") report(node.loc, "error", "operator '!' requires a boolean operand");
        result = node.text == "!" ? "boolean" : "integer";
    } else if (node.kind == NodeKind::PostfixExpr) {
        result = analyzeExpr(*node.children[0], scope, false);
        if (node.children[0]->kind != NodeKind::Identifier && node.children[0]->kind != NodeKind::IndexExpr)
            report(node.loc, "error", "postfix operator requires an assignable expression");
        if (result != "integer") report(node.loc, "error", "operator '" + node.text + "' requires an integer variable");
    } else if (node.kind == NodeKind::IndexExpr) {
        std::string arrayType = analyzeExpr(*node.children[0], scope);
        std::string indexType = analyzeExpr(*node.children[1], scope);
        if (indexType != "integer") report(node.children[1]->loc, "error", "array index must be integer");
        if (arrayType.rfind("array[", 0) != 0) {
            report(node.loc, "error", "indexing requires an array");
        } else {
            result = arrayType.substr(6, arrayType.size() - 7);
        }
    } else if (node.kind == NodeKind::CallExpr) {
        SymbolInfo* symbol = resolve(node.text, scope);
        std::vector<std::string> actual;
        for (auto& arg : node.children) actual.push_back(analyzeExpr(*arg, scope));
        if (!symbol) {
            report(node.loc, "error", "undefined function '" + node.text + "'");
        } else if (symbol->kind != "function") {
            report(node.loc, "error", "'" + node.text + "' is not a function");
        } else {
            if (symbol->scopeId == 0 && symbol->definition.line > node.loc.line)
                report(node.loc, "error", "function '" + node.text + "' requires a prototype before this call");
            symbol->used = true;
            symbol->references.push_back(node.loc);
            resolved_[{node.loc.line, node.loc.col}] = symbol;
            const std::string& signature = symbol->signature;
            size_t arrow = signature.find(" -> ");
            std::string params = signature.substr(1, signature.find(')') - 1);
            std::vector<std::string> expected;
            std::stringstream stream(params);
            std::string item;
            while (std::getline(stream, item, ',')) {
                size_t first = item.find_first_not_of(' ');
                if (first != std::string::npos) expected.push_back(item.substr(first));
            }
            if (actual.size() != expected.size()) report(node.loc, "error", "function '" + node.text + "' expects " + std::to_string(expected.size()) + " arguments, got " + std::to_string(actual.size()));
            for (size_t i = 0; i < std::min(actual.size(), expected.size()); ++i)
                if (!compatible(expected[i], actual[i])) report(node.children[i]->loc, "error", "argument " + std::to_string(i + 1) + " has type " + actual[i] + ", expected " + expected[i]);
            result = arrow == std::string::npos ? "unknown" : signature.substr(arrow + 4);
        }
    } else if (node.kind == NodeKind::ArrayInit) {
        if (!node.children.empty()) result = analyzeExpr(*node.children[0], scope);
        for (size_t i = 1; i < node.children.size(); ++i) {
            std::string next = analyzeExpr(*node.children[i], scope);
            if (next != result) report(node.children[i]->loc, "error", "array initializer elements must have the same type");
        }
        result = "array[" + result + "]";
    }
    node.type = result;
    inferred_[{node.loc.line, node.loc.col}] = result;
    return result;
}

void SemanticAnalyzer::analyzeDeclaration(Node& node, int scope, const std::string&) {
    if (node.kind == NodeKind::FuncDecl) {
        analyzeFunction(node, scope);
        return;
    }
    Node& typeNode = *node.children[0];
    std::string declared = typeOf(typeNode);
    if (declared == "void" || declared.rfind("function", 0) == 0)
        report(node.loc, "error", "variable '" + node.text + "' cannot have type " + declared);
    validateType(typeNode, scope);
    bool initialized = node.children.size() > 1;
    SymbolInfo symbol;
    symbol.name = node.text;
    symbol.kind = "variable";
    symbol.type = declared;
    symbol.definition = node.loc;
    symbol.initialized = false;
    SymbolInfo* outer = nullptr;
    for (int p = scopes_[scope].parent; p >= 0 && !outer; p = scopes_[p].parent) {
        auto it = scopes_[p].symbols.find(node.text);
        if (it != scopes_[p].symbols.end()) outer = &it->second;
    }
    if (outer) report(node.loc, "warning", "declaration of '" + node.text + "' shadows an outer declaration", static_cast<int>(node.text.size()));
    declare(symbol, scope);
    if (initialized) {
        std::string value = analyzeExpr(*node.children[1], scope);
        if (declared == "auto") {
            scopes_[scope].symbols[node.text].type = value;
            node.children[0]->type = value;
        } else if (!compatible(declared, value)) {
            report(node.children[1]->loc, "error", "initializer has type " + value + ", expected " + declared);
        }
        scopes_[scope].symbols[node.text].initialized = true;
    }
}

void SemanticAnalyzer::analyzeBlock(Node& node, int parent, const std::string& returnType, bool create) {
    int scope = create ? createScope(parent, "block", node.loc) : parent;
    int endLine = node.loc.line;
    std::function<void(const Node&)> findEnd = [&](const Node& current) {
        endLine = std::max(endLine, current.loc.line);
        for (const auto& child : current.children) findEnd(*child);
    };
    findEnd(node);
    scopes_[scope].endLine = endLine;
    for (auto& child : node.children) analyzeNode(*child, scope, returnType);
}

void SemanticAnalyzer::analyzeFunction(Node& node, int scope) {
    if (node.children.size() < 2) return;
    Node& functionType = *node.children[0];
    int functionScope = createScope(scope, "function " + node.text, node.loc);
    scopes_[functionScope].endLine = node.children[1]->loc.line;
    for (size_t i = 1; i < functionType.children.size(); ++i) {
        Node& param = *functionType.children[i];
        SymbolInfo* outer = resolve(param.text, scope);
        if (outer) report(param.loc, "warning", "parameter '" + param.text + "' shadows an outer declaration");
        SymbolInfo symbol;
        symbol.name = param.text;
        symbol.kind = "parameter";
        symbol.type = typeOf(*param.children[0]);
        symbol.definition = param.loc;
        symbol.initialized = true;
        declare(symbol, functionScope);
    }
    int bodyScope = static_cast<int>(scopes_.size());
    analyzeBlock(*node.children[1], functionScope, typeOf(*functionType.children[0]), true);
    scopes_[functionScope].endLine = scopes_[bodyScope].endLine;
}

void SemanticAnalyzer::analyzeNode(Node& node, int scope, const std::string& returnType) {
    switch (node.kind) {
        case NodeKind::VarDecl:
        case NodeKind::FuncDecl:
            analyzeDeclaration(node, scope, returnType);
            break;
        case NodeKind::Block:
            analyzeBlock(node, scope, returnType, true);
            break;
        case NodeKind::IfStmt:
        case NodeKind::WhileStmt: {
            std::string condition = analyzeExpr(*node.children[0], scope);
            if (condition != "boolean") report(node.children[0]->loc, "error", "control-flow condition must be boolean");
            for (size_t i = 1; i < node.children.size(); ++i) analyzeNode(*node.children[i], scope, returnType);
            break;
        }
        case NodeKind::ForStmt:
            for (size_t i = 0; i < node.children.size(); ++i) {
                if (i == 1 && node.children[i]->kind != NodeKind::Empty) {
                    std::string condition = analyzeExpr(*node.children[i], scope);
                    if (condition != "boolean") report(node.children[i]->loc, "error", "for-loop condition must be boolean");
                } else if (node.children[i]->kind != NodeKind::Empty) analyzeExpr(*node.children[i], scope);
                if (i == 3) analyzeNode(*node.children[i], scope, returnType);
            }
            break;
        case NodeKind::ReturnStmt:
            if (node.children.empty()) {
                if (returnType != "void") report(node.loc, "error", "non-void function must return a value");
            } else {
                std::string value = analyzeExpr(*node.children[0], scope);
                if (returnType == "void" || !compatible(returnType, value)) report(node.loc, "error", "return type " + value + " does not match " + returnType);
            }
            break;
        case NodeKind::PrintStmt:
        case NodeKind::ExprStmt:
            for (auto& child : node.children) analyzeExpr(*child, scope);
            break;
        default:
            for (auto& child : node.children) analyzeNode(*child, scope, returnType);
            break;
    }
}

void SemanticAnalyzer::analyze(Node& program) {
    scopes_.clear();
    diagnostics_.clear();
    resolved_.clear();
    inferred_.clear();
    scopes_.reserve(256);
    createScope(-1, "global", program.loc);
    scopes_[0].endLine = 1000000000;
    declareGlobals(program);
    for (auto& child : program.children) {
        if (child->kind == NodeKind::VarDecl) validateType(*child->children[0], 0);
        if (child->kind == NodeKind::FuncDecl) validateType(*child->children[0], 0);
        if (child->kind == NodeKind::FuncDecl && child->children.size() > 1) analyzeFunction(*child, 0);
        else if (child->kind == NodeKind::VarDecl && child->children.size() > 1) {
            std::string value = analyzeExpr(*child->children[1], 0);
            std::string declared = typeOf(*child->children[0]);
            if (declared == "auto") scopes_[0].symbols[child->text].type = value;
            else if (!compatible(declared, value))
                report(child->loc, "error", "initializer has type " + value + ", expected " + declared);
            scopes_[0].symbols[child->text].initialized = true;
        }
    }
    for (auto& scope : scopes_) {
        for (auto& entry : scope.symbols) {
            SymbolInfo& symbol = entry.second;
            if (symbol.kind == "variable" && !symbol.used)
                report(symbol.definition, "info", "unused variable '" + symbol.name + "'");
        }
    }
}

const std::vector<Diagnostic>& SemanticAnalyzer::diagnostics() const { return diagnostics_; }
const std::vector<ScopeInfo>& SemanticAnalyzer::scopes() const { return scopes_; }

const SymbolInfo* SemanticAnalyzer::lookupAt(const std::string& name, int line, int) const {
    const SymbolInfo* result = nullptr;
    int bestDepth = -1;
    for (const auto& scope : scopes_) {
        if (scope.location.line > line || scope.endLine < line) continue;
        int depth = 0;
        for (int parent = scope.parent; parent >= 0; parent = scopes_[parent].parent) ++depth;
        auto it = scope.symbols.find(name);
        if (it != scope.symbols.end() && it->second.definition.line <= line && depth >= bestDepth) {
            result = &it->second;
            bestDepth = depth;
        }
    }
    return result;
}

std::vector<const SymbolInfo*> SemanticAnalyzer::visibleAt(int line, int) const {
    std::map<std::string, const SymbolInfo*> visible;
    std::map<std::string, int> depths;
    for (const auto& scope : scopes_) {
        if (scope.location.line > line || scope.endLine < line) continue;
        int depth = 0;
        for (int parent = scope.parent; parent >= 0; parent = scopes_[parent].parent) ++depth;
        for (const auto& entry : scope.symbols) {
            const SymbolInfo& symbol = entry.second;
            if (symbol.definition.line <= line && (!depths.count(entry.first) || depth >= depths[entry.first])) {
                visible[entry.first] = &symbol;
                depths[entry.first] = depth;
            }
        }
    }
    std::vector<const SymbolInfo*> result;
    for (const auto& entry : visible) result.push_back(entry.second);
    return result;
}
