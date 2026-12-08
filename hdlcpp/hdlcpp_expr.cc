    std::string widthMaskExpr(const std::string& width)
    {
        if (width.empty()) {
            return "~0ull";
        }
        if (isNumber(width)) {
            return std::stoul(width) >= 64 ? "~0ull" : "((1ull << " + width + ") - 1ull)";
        }
        return "(((uint64_t)(" + width + ") >= 64) ? ~0ull : ((1ull << (uint64_t)(" + width + ")) - 1ull))";
    }

    std::string numericBitwiseNotExpr(const std::string& value, const std::string& width)
    {
        return "((~(uint64_t)(" + value + ")) & " + widthMaskExpr(width) + ")";
    }

    bool isValueTemplateParamName(const std::string& text) const
    {
        if (!mod) {
            return false;
        }
        for (const auto& param : mod->params) {
            if (templateParamName(param) == text && !templateParamValueType(param).empty()) {
                return true;
            }
        }
        return false;
    }

    bool isSvBuiltinCastTarget(const std::string& text) const
    {
        return text == "bool" || text == "int" || text == "unsigned" || text == "uint64_t" ||
               text == "uint32_t" || text == "uint16_t" || text == "uint8_t" ||
               text == "longint" || text == "shortint";
    }

    bool isDecimalText(const std::string& text) const
    {
        return !text.empty() && std::all_of(text.begin(), text.end(), [](unsigned char ch) {
            return std::isdigit(ch);
        });
    }

    bool isSvWidthCastTarget(const std::string& rawTarget) const
    {
        auto target = stripBalancedOuterParens(trim(rawTarget));
        if (target.empty() || isSvBuiltinCastTarget(target)) {
            return false;
        }
        if (isDecimalText(target) || isValueTemplateParamName(target) || !constantType(target).empty()) {
            return true;
        }
        if (target.find('(') != std::string::npos || target.find('.') != std::string::npos) {
            return true;
        }
        for (char ch : target) {
            if (ch == '+' || ch == '*' || ch == '/' || ch == '%') {
                return true;
            }
        }
        return false;
    }

    bool isUnbasedUnsizedLiteralExpr(const ExpressionSyntax& expr, char value)
    {
        const ExpressionSyntax* e = &expr;
        while (e->kind == SyntaxKind::ParenthesizedExpression) {
            e = e->as<ParenthesizedExpressionSyntax>().expression;
        }
        if (e->kind != SyntaxKind::UnbasedUnsizedLiteralExpression) {
            return false;
        }
        auto text = trim(e->toString());
        return text.size() == 2 && text[0] == '\'' && text[1] == value;
    }

    std::string emitUnbasedUnsizedAssignmentValue(char value, const std::string& targetType)
    {
        if (value != '0' && value != '1') {
            return "";
        }
        auto type = unwrapRegType(trim(targetType));
        if (type.empty() || type == "bool" || type == "u1") {
            return value == '1' ? "true" : "false";
        }
        auto width = foldWidth(typeWidth(type));
        if (width.empty()) {
            width = foldWidth(logicWidth(type));
        }
        if (width.empty() && type.find("decltype(") != std::string::npos) {
            width = "cpphdl::type_width<" + type + ">()";
        }
        if (width.empty()) {
            return value == '1' ? "1" : "0";
        }
        if (type.rfind("cpphdl::value_type_for_ref_t<decltype(", 0) == 0) {
            return "logic<" + width + ">(" + (value == '1' ? widthMaskExpr(width) : "0") + ")";
        }
        if (value == '0') {
            if (isNumericValueType(type)) {
                return type + "(0)";
            }
            return "cpphdl::sv_cast<" + type + ">(0)";
        }
        if (isNumericValueType(type)) {
            return type + "(" + widthMaskExpr(width) + ")";
        }
        return "cpphdl::sv_cast<" + type + ">(" + widthMaskExpr(width) + ")";
    }

    std::string emitUnbasedUnsizedAssignmentValue(const ExpressionSyntax& expr, const std::string& targetType)
    {
        if (isUnbasedUnsizedLiteralExpr(expr, '0')) {
            return emitUnbasedUnsizedAssignmentValue('0', targetType);
        }
        if (isUnbasedUnsizedLiteralExpr(expr, '1')) {
            return emitUnbasedUnsizedAssignmentValue('1', targetType);
        }
        return "";
    }

    std::string emitLogicBitSelectValue(const std::string& value, const std::string& width, const std::string& index)
    {
        if (width.empty()) {
            return "";
        }
        return "logic<1>((static_cast<logic<" + width + ">>(" + value + ")) >> (unsigned)(" + index + "))";
    }

    std::string integralStringLiteral(const ExpressionSyntax& expr)
    {
        if (expr.kind == SyntaxKind::ParenthesizedExpression) {
            return integralStringLiteral(*expr.as<ParenthesizedExpressionSyntax>().expression);
        }
        if (expr.kind != SyntaxKind::StringLiteralExpression) {
            return {};
        }
        auto bytes = expr.as<LiteralExpressionSyntax>().literal.valueText();
        if (bytes.size() <= 8) {
            uint64_t value = 0;
            for (unsigned char byte : bytes) {
                value = (value << 8) | byte;
            }
            return std::to_string(value) + "ull";
        }
        std::string parts;
        for (unsigned char byte : bytes) {
            if (!parts.empty()) {
                parts += ", ";
            }
            parts += "logic<8>(" + std::to_string(byte) + ")";
        }
        return "logic<" + std::to_string(bytes.size() * 8) + ">(cat{" + parts + "})";
    }

    std::string emitTypedExpr(const ExpressionSyntax& expr, const std::string& type)
    {
        auto width = foldWidth(resolvedTypeWidth(unwrapRegType(type)));
        if (!width.empty()) {
            if (auto literal = integralStringLiteral(expr); !literal.empty()) {
                return literal;
            }
            if (expr.kind == SyntaxKind::ParenthesizedExpression) {
                return "(" + emitTypedExpr(*expr.as<ParenthesizedExpressionSyntax>().expression, type) + ")";
            }
            if (expr.kind == SyntaxKind::ConditionalExpression) {
                // SV supplies one contextual bit-vector type even when the two
                // concatenations have different C++ cat template arguments.
                return emitConditionalAsType(expr.as<ConditionalExpressionSyntax>(), "logic<" + width + ">");
            }
            auto expressionWidth = foldWidth(exprWidth(expr));
            if (!isNumber(width) || std::stoul(width) > 64 ||
                (!expressionWidth.empty() && (!isNumber(expressionWidth) || std::stoul(expressionWidth) > 64))) {
                if (BinaryExpressionSyntax::isKind(expr.kind)) {
                    auto& binary = expr.as<BinaryExpressionSyntax>();
                    const auto op = tok(binary.operatorToken);
                    if (op == "+" || op == "-" || op == "*" || op == "/" || op == "%" ||
                        op == "&" || op == "|" || op == "^") {
                        // Division/remainder require the operand/context maximum
                        // before narrowing: logic<2>(4) would zero a cache divisor.
                        // Add, multiply and bitwise operations commute with final
                        // truncation, so keep their existing destination-width form.
                        auto operationWidth = width;
                        if (op == "/" || op == "%") {
                            for (const auto& operandWidth : {
                                 foldWidth(exprWidth(*binary.left)), foldWidth(exprWidth(*binary.right))}) {
                                if (operandWidth.empty() || operationWidth == operandWidth) {
                                    continue;
                                }
                                if (isNumber(operationWidth) && isNumber(operandWidth)) {
                                    operationWidth = std::to_string(std::max(
                                        std::stoul(operationWidth), std::stoul(operandWidth)));
                                }
                                else {
                                    // Spell each dependent width once: a duplicated ternary
                                    // grows exponentially through nested arithmetic trees.
                                    operationWidth = "std::max<uint64_t>((" + operationWidth +
                                        "), (" + operandWidth + "))";
                                }
                            }
                        }
                        auto operationType = "logic<" + operationWidth + ">";
                        return "logic<" + width + ">(" + arithmeticOperand(
                            operationType + "(" + emitTypedExpr(*binary.left, operationType) + ")", operationWidth) + " " +
                            op + " " + arithmeticOperand(
                            operationType + "(" + emitTypedExpr(*binary.right, operationType) + ")", operationWidth) + ")";
                    }
                }
            }
        }
        return emitExpr(expr);
    }

    std::string scopedSelectionType(const ScopedNameSyntax& scoped, bool* bitSelect = nullptr)
    {
        if (tok(scoped.separator) != "." || scoped.right->kind != SyntaxKind::IdentifierSelectName) {
            return "";
        }
        auto& name = scoped.right->as<IdentifierSelectNameSyntax>();
        auto type = fieldTypeFor(exprType(scoped.left->as<ExpressionSyntax>()), tok(name.identifier));
        for (auto select : name.selectors) {
            type = unwrapRegType(resolveAliasValueType(type));
            if (type.empty() || !select || !select->selector) return "";
            auto args = templateArgsFor(type, "array");
            if (args.empty()) args = templateArgsFor(type, "std::array");
            if (args.size() >= 2) {
                type = args[0];
                if (RangeSelectSyntax::isKind(select->selector->kind)) {
                    type = "array<" + type + "," + selectTemplateWidth(*select) + ",true>";
                }
                if (bitSelect) *bitSelect = false;
            } else {
                const bool isBit = select->selector->kind == SyntaxKind::BitSelect;
                type = "logic<" + (isBit ? std::string("1") : selectTemplateWidth(*select)) + ">";
                if (bitSelect) *bitSelect = isBit;
            }
        }
        return type;
    }

    std::string exprType(const ExpressionSyntax& expr)
    {
        if (expr.kind == SyntaxKind::ParenthesizedExpression) {
            return exprType(*expr.as<ParenthesizedExpressionSyntax>().expression);
        }
        if (mod) {
            auto rawPath = expr.toString();
            if (rawPath.find('[') == std::string::npos) {
                auto pathResolved = pathType(rawPath);
                if (!pathResolved.empty()) {
                    return pathResolved;
                }
            }
        }
        if (expr.kind == SyntaxKind::IdentifierName) {
            auto name = tok(expr.as<IdentifierNameSyntax>().identifier);
            auto localType = lookupLocalType(name);
            if (!localType.empty()) {
                return localType;
            }
            if (mod && mod->types.count(name)) {
                return mod->types[name];
            }
            if (mod && mod->outputPortCppNames.count(name)) {
                auto type = outputStorageType(*mod, name, mod->outputPortCppNames[name]);
                if (!type.empty()) {
                    return type;
                }
            }
            if (mod) {
                auto cppIt = mod->portCppNames.find(name);
                for (const auto& port : mod->ports) {
                    if (port.name == name || (cppIt != mod->portCppNames.end() && port.name == cppIt->second)) {
                        return port.type;
                    }
                }
            }
            return "";
        }
        if (expr.kind == SyntaxKind::ScopedName) {
            if (auto type = scopedSelectionType(expr.as<ScopedNameSyntax>()); !type.empty()) {
                return type;
            }
            return pathType(expr.toString());
        }
        if (expr.kind == SyntaxKind::InvocationExpression && mod) {
            auto& i = expr.as<InvocationExpressionSyntax>();
            auto callee = trim(exprText(i.left->toString()));
            auto lookup = [&](std::string name) -> std::string {
                if (auto combIt = mod->combReturnTypes.find(name); combIt != mod->combReturnTypes.end()) {
                    return combIt->second;
                }
                static const std::string combSuffix = "_func";
                if (name.size() > combSuffix.size() && name.substr(name.size() - combSuffix.size()) == combSuffix) {
                    auto storage = name.substr(0, name.size() - combSuffix.size());
                    if (auto combIt = mod->combReturnTypes.find(storage); combIt != mod->combReturnTypes.end()) {
                        return combIt->second;
                    }
                }
                auto it = mod->functionReturnTypes.find(name);
                if (it != mod->functionReturnTypes.end()) {
                    return it->second;
                }
                auto pos = name.rfind("::");
                if (pos != std::string::npos) {
                    it = mod->functionReturnTypes.find(name.substr(pos + 2));
                    if (it != mod->functionReturnTypes.end()) {
                        return it->second;
                    }
                }
                return "";
            };
            if (auto type = lookup(callee); !type.empty()) {
                return type;
            }
        }
        if (expr.kind == SyntaxKind::MemberAccessExpression) {
            auto& e = expr.as<MemberAccessExpressionSyntax>();
            return fieldTypeFor(exprType(*e.left), tok(e.name));
        }
        if (expr.kind == SyntaxKind::ElementSelectExpression) {
            auto& e = expr.as<ElementSelectExpressionSyntax>();
            auto type = unwrapRegType(resolveAliasValueType(exprType(*e.left)));
            auto memoryArgsForType = memoryArgs(type);
            if (memoryArgsForType.size() == 3) {
                if (trim(memoryArgsForType[1]) == "1") {
                    return memoryArgsForType[0];
                }
                return "array<" + memoryArgsForType[0] + "," + memoryArgsForType[1] + ",true>";
            }
            auto args = templateArgsFor(type, "array");
            if (args.empty()) {
                args = templateArgsFor(type, "std::array");
            }
            if (args.size() >= 2) {
                return args[0];
            }
            return type;
        }
        if (expr.kind == SyntaxKind::IdentifierSelectName) {
            auto& n = expr.as<IdentifierSelectNameSyntax>();
            std::string type;
            auto baseName = tok(n.identifier);
            type = lookupLocalType(baseName);
            if (type.empty() && mod && mod->types.count(baseName)) {
                type = mod->types[baseName];
            }
            for (size_t idx = 0; idx < n.selectors.size(); ++idx) {
                type = unwrapRegType(resolveAliasValueType(type));
                auto memoryArgsForType = memoryArgs(type);
                if (memoryArgsForType.size() == 3) {
                    type = trim(memoryArgsForType[1]) == "1" ? memoryArgsForType[0] :
                        "array<" + memoryArgsForType[0] + "," + memoryArgsForType[1] + ",true>";
                    continue;
                }
                auto args = templateArgsFor(type, "array");
                if (args.empty()) {
                    args = templateArgsFor(type, "std::array");
                }
                if (args.size() >= 2) {
                    type = args[0];
                } else if (mod && mod->typeParamNames.count(type)) {
                    // The selected element, not its opaque container, determines
                    // the value width after the C++ type parameter is instantiated.
                    return "cpphdl::value_type_for_ref_t<decltype(" + emitExpr(expr) + ")>";
                }
            }
            return type;
        }
        return "";
    }

    std::string expressionPackedWidth(const ExpressionSyntax& expr)
    {
        auto resolved = foldWidth(resolvedTypeWidth(exprType(expr)));
        if (!resolved.empty()) {
            return resolved;
        }
        auto base = assignedBase(expr);
        if (mod && !base.empty()) {
            if (auto it = mod->types.find(base); it != mod->types.end()) {
                resolved = foldWidth(resolvedTypeWidth(it->second));
                if (!resolved.empty()) {
                    return resolved;
                }
            }
            auto cppIt = mod->portCppNames.find(base);
            for (const auto& port : mod->ports) {
                if (port.name == base ||
                    (cppIt != mod->portCppNames.end() && port.name == cppIt->second)) {
                    resolved = foldWidth(resolvedTypeWidth(port.type));
                    if (!resolved.empty()) {
                        return resolved;
                    }
                }
            }
        }
        return foldWidth(exprWidth(expr));
    }

    std::string resolveAliasValueType(std::string type)
    {
        type = unwrapRegType(trim(std::move(type)));
        for (size_t guard = 0; mod && guard < 32; ++guard) {
            auto lookupAlias = [&](const std::string& name) -> std::string {
                if (auto it = mod->types.find(name); it != mod->types.end()) {
                    return it->second;
                }
                if (auto scope = name.rfind("::"); scope != std::string::npos) {
                    auto packageName = name.substr(0, scope);
                    auto localName = name.substr(scope + 2);
                    if (auto* package = findModule(packageName); package && package->types.count(localName)) {
                        return package->types[localName];
                    }
                }
                if (name.find("::") == std::string::npos) {
                    for (const auto& import : mod->imports) {
                        if (auto* package = findModule(import); package && package->types.count(name)) {
                            return package->types[name];
                        }
                    }
                    std::string packageAlias;
                    bool ambiguousPackageAlias = false;
                    for (const auto& candidate : modules) {
                        if (!candidate.isPackage) {
                            continue;
                        }
                        auto it = candidate.types.find(name);
                        if (it == candidate.types.end()) {
                            continue;
                        }
                        if (packageAlias.empty()) {
                            packageAlias = it->second;
                        }
                        else if (packageAlias != it->second) {
                            ambiguousPackageAlias = true;
                            break;
                        }
                    }
                    if (!ambiguousPackageAlias && !packageAlias.empty()) {
                        return packageAlias;
                    }
                }
                return "";
            };
            auto alias = lookupAlias(type);
            if (alias.empty() || alias == type) {
                break;
            }
            type = unwrapRegType(trim(alias));
        }
        return type;
    }

    bool isAggregateValueType(const std::string& type)
    {
        auto resolvedType = resolveAliasValueType(type);
        if (resolvedType.empty()) {
            return false;
        }
        auto isArrayType = [](const std::string& t) {
            return t.rfind("array<", 0) == 0 || t.rfind("std::array<", 0) == 0;
        };
        if (isArrayType(resolvedType)) {
            return true;
        }
        if (mod) {
            if (mod->typeFields.count(resolvedType) || mod->typeFields.count(type)) {
                return true;
            }
        }
        for (auto& candidate : modules) {
            if (candidate.typeFields.count(resolvedType) || candidate.typeFields.count(type)) {
                return true;
            }
        }
        return false;
    }

    bool isPackedArrayValueType(const std::string& type)
    {
        auto resolvedType = resolveAliasValueType(type);
        auto args = templateArgsFor(resolvedType, "array");
        if (args.empty()) {
            args = templateArgsFor(resolvedType, "std::array");
        }
        return args.size() >= 3 && trim(args[2]) == "true";
    }

    bool isUnpackedArrayValueType(const std::string& type)
    {
        auto resolvedType = resolveAliasValueType(type);
        auto args = templateArgsFor(resolvedType, "array");
        if (args.empty()) {
            args = templateArgsFor(resolvedType, "std::array");
        }
        return args.size() >= 2 && (args.size() < 3 || trim(args[2]) != "true");
    }

    std::string canonicalArrayBound(std::string text)
    {
        text = trim(std::move(text));
        replaceAll(text, " ", "");
        replaceAll(text, "\t", "");
        replaceAll(text, "(uint64_t)", "");
        replaceAll(text, "(unsigned)", "");
        replaceAll(text, "(size_t)", "");
        replaceAll(text, "&((1ull<<32)-1ull)", "");
        replaceAll(text, "&((1ull<<64)-1ull)", "");
        bool changed = true;
        while (changed) {
            changed = false;
            while (text.size() >= 2 && text.front() == '(' && text.back() == ')') {
                auto close = matchingParenClose(text, 0);
                if (close != text.size() - 1) {
                    break;
                }
                text = trim(text.substr(1, text.size() - 2));
                replaceAll(text, " ", "");
                replaceAll(text, "\t", "");
                changed = true;
            }
        }
        return text;
    }

    bool sameArrayValueShape(const std::string& targetType, const std::string& sourceType)
    {
        auto target = resolveAliasValueType(targetType);
        auto source = resolveAliasValueType(sourceType);
        auto targetArgs = templateArgsFor(target, target.rfind("std::array<", 0) == 0 ? "std::array" : "array");
        auto sourceArgs = templateArgsFor(source, source.rfind("std::array<", 0) == 0 ? "std::array" : "array");
        if (targetArgs.size() < 2 || sourceArgs.size() < 2) {
            return false;
        }
        auto targetPacked = targetArgs.size() >= 3 ? trim(targetArgs[2]) : "false";
        auto sourcePacked = sourceArgs.size() >= 3 ? trim(sourceArgs[2]) : "false";
        return trim(targetArgs[0]) == trim(sourceArgs[0]) &&
            canonicalArrayBound(targetArgs[1]) == canonicalArrayBound(sourceArgs[1]) &&
            targetPacked == sourcePacked;
    }

    std::string packedValueExpr(const ExpressionSyntax& expr, const std::string& emitted = "")
    {
        auto type = exprType(expr);
        auto base = assignedBase(expr);
        if (expr.kind == SyntaxKind::IdentifierName && mod && !base.empty()) {
            auto storage = mod->types.find(base);
            if (storage != mod->types.end()) {
                type = storage->second;
            }
        }
        if (type.empty() && mod && !base.empty()) {
            auto it = mod->types.find(base);
            if (it != mod->types.end()) {
                type = it->second;
            }
        }
        if (type.empty() && !base.empty()) {
            type = lookupLocalType(base);
        }
        auto resolvedType = resolveAliasValueType(type);
        bool aggregateRegister = false;
        if (mod && !base.empty()) {
            auto storage = mod->types.find(base);
            aggregateRegister = (mod->nonblockingAssignedVars.count(base) ||
                (storage != mod->types.end() && storage->second.rfind("reg<", 0) == 0)) &&
                !resolvedType.empty() && !isNumericValueType(resolvedType);
        }
        if (resolvedType.empty() || isNumericValueType(resolvedType) ||
            (!isAggregateValueType(type) && !aggregateRegister)) {
            return "";
        }
        auto width = usableTemplateLogicWidth(exprWidth(expr));
        if (width.empty() || width == "1") {
            auto rawWidth = typeWidth(type);
            width = foldWidth(rawWidth);
            if (width.empty()) {
                width = usableTemplateLogicWidth(rawWidth);
            }
        }
        if (width.empty() || width == "1") {
            auto rawWidth = typeWidth(resolvedType);
            width = foldWidth(rawWidth);
            if (width.empty()) {
                width = usableTemplateLogicWidth(rawWidth);
            }
        }
        if (width.empty()) {
            return "";
        }
        auto value = emitted.empty() ? emitExpr(expr) : emitted;
        return "cpphdl::pack_value<" + width + ">(" + value + ")";
    }

    std::string packedNumericOperandExpr(const ExpressionSyntax& expr, const std::string& emitted = "")
    {
        auto packed = packedValueExpr(expr, emitted);
        if (packed.empty()) {
            return "";
        }
        return "(uint64_t)(" + packed + ")";
    }

    std::string logicValueExpr(const ExpressionSyntax& expr, const std::string& width, const std::string& emitted = "")
    {
        if (auto literal = integralStringLiteral(expr); !literal.empty()) {
            return "logic<" + width + ">(" + literal + ")";
        }
        if (auto packed = packedValueExpr(expr, emitted); !packed.empty()) {
            return packed;
        }
        auto value = emitted.empty() ? emitExpr(expr) : emitted;
        return "logic<" + width + ">(" + value + ")";
    }

    std::string arithmeticOperand(const std::string& value, const std::string& width)
    {
        if (isNumber(width)) {
            return std::stoul(width) <= 64 ? "uint64_t(" + value + ")" : value;
        }
        // A dependent width need not be wide. Select native arithmetic after
        // template substitution, retaining SV operand/result wrapping and keeping
        // package-constant expressions constexpr without logic<64> overloads.
        return "std::conditional_t<((" + width + ") <= 64), uint64_t, logic<" + width + ">>(" + value + ")";
    }

    std::string bitwiseExprWidth(const ExpressionSyntax& expr)
    {
        if (expr.kind == SyntaxKind::ParenthesizedExpression) {
            return bitwiseExprWidth(*expr.as<ParenthesizedExpressionSyntax>().expression);
        }

        // A bit-select is self-determined as one bit. Slang can expose the width
        // propagated from an enclosing assignment on the syntax node; accepting
        // that first changes unary complement and therefore arbitration choices.
        if (isBitSelectOperand(expr)) {
            return "1";
        }

        if (BinaryExpressionSyntax::isKind(expr.kind)) {
            auto& b = expr.as<BinaryExpressionSyntax>();
            auto op = tok(b.operatorToken);
            if (op == "|" || op == "&" || op == "^" || op == "~^" || op == "^~") {
                auto leftWidth = bitwiseExprWidth(*b.left);
                auto rightWidth = bitwiseExprWidth(*b.right);
                if (!leftWidth.empty() && leftWidth == rightWidth) {
                    return leftWidth;
                }
                if (isZeroLiteralExpr(*b.left) && !rightWidth.empty()) {
                    return rightWidth;
                }
                if (isZeroLiteralExpr(*b.right) && !leftWidth.empty()) {
                    return leftWidth;
                }
                if (isNumber(leftWidth) && isNumber(rightWidth)) {
                    return std::to_string(std::max(std::stoul(leftWidth), std::stoul(rightWidth)));
                }
                if (!leftWidth.empty()) {
                    return leftWidth;
                }
                return rightWidth;
            }
        }

        if (PrefixUnaryExpressionSyntax::isKind(expr.kind)) {
            auto& u = expr.as<PrefixUnaryExpressionSyntax>();
            if (tok(u.operatorToken) == "~") {
                return bitwiseExprWidth(*u.operand);
            }
        }

        auto width = usableTemplateLogicWidth(exprWidth(expr));
        if (!width.empty()) {
            return width;
        }

        auto type = unwrapRegType(resolveAliasValueType(exprType(expr)));
        return usableTemplateLogicWidth(typeWidth(type));
    }

    std::string usableTemplateLogicWidth(std::string width)
    {
        width = foldWidth(std::move(width));
        // Runtime selections inside decltype only identify an instantiated
        // value type; they do not make type_width<T>() a runtime width.
        const auto evaluatedWidth = stripDecltypeExpressions(width);
        if (evaluatedWidth.find(".bits(") != std::string::npos ||
            evaluatedWidth.find("'(") != std::string::npos ||
            evaluatedWidth.find('[') != std::string::npos ||
            evaluatedWidth.find(']') != std::string::npos ||
            evaluatedWidth.find(" | ") != std::string::npos) {
            return "";
        }
        return width;
    }

    std::string invocationCalleeRaw(const InvocationExpressionSyntax& call)
    {
        return call.left ? trim(call.left->toString()) : std::string();
    }

    const ExpressionSyntax* firstInvocationExpressionArg(const InvocationExpressionSyntax& call)
    {
        if (!call.arguments) {
            return nullptr;
        }
        for (auto arg : call.arguments->parameters) {
            if (arg->kind != SyntaxKind::OrderedArgument) {
                continue;
            }
            auto exprNode = arg->as<OrderedArgumentSyntax>().expr;
            if (exprNode && ExpressionSyntax::isKind(exprNode->kind)) {
                return &exprNode->as<ExpressionSyntax>();
            }
            if (exprNode && exprNode->kind == SyntaxKind::SimplePropertyExpr) {
                auto& prop = exprNode->as<SimplePropertyExprSyntax>();
                if (prop.expr && prop.expr->kind == SyntaxKind::SimpleSequenceExpr) {
                    auto& seq = prop.expr->as<SimpleSequenceExprSyntax>();
                    if (seq.expr && ExpressionSyntax::isKind(seq.expr->kind)) {
                        return &seq.expr->as<ExpressionSyntax>();
                    }
                }
            }
        }
        return nullptr;
    }

    std::string signednessCastWidth(const ExpressionSyntax& operand)
    {
        if (operand.kind == SyntaxKind::ParenthesizedExpression) {
            return signednessCastWidth(*operand.as<ParenthesizedExpressionSyntax>().expression);
        }
        if (operand.kind == SyntaxKind::IdentifierName) {
            auto name = tok(operand.as<IdentifierNameSyntax>().identifier);
            if (!name.empty() && exprType(operand).empty() && (constantType(name).empty() || loopVars.count(name))) {
                return "32";
            }
        }
        auto width = foldWidth(exprWidth(operand));
        if (width.empty()) {
            width = "64";
        }
        return width;
    }

    std::string systemFunctionReturnWidth(const std::string& callee) const
    {
        static const std::unordered_set<std::string> integerResultFunctions = {
            "$bits", "$clog2", "$countbits", "$countones", "$dimensions", "$high",
            "$increment", "$left", "$low", "$right", "$size", "$unpacked_dimensions"
        };
        if (integerResultFunctions.count(callee)) {
            return "32";
        }
        if (callee == "$isunknown" || callee == "$onehot" || callee == "$onehot0") {
            return "1";
        }
        return "";
    }

    std::string emitSystemSignednessCast(const InvocationExpressionSyntax& call, const std::string& rawCallee)
    {
        auto arg = firstInvocationExpressionArg(call);
        if (!arg) {
            return rawCallee == "$signed" ? "int64_t(0)" : "uint64_t(0)";
        }
        auto width = signednessCastWidth(*arg);
        std::string helper = rawCallee == "$signed" ? "cpphdl::sv_signed" : "cpphdl::sv_unsigned";
        return helper + "<(std::size_t)(" + width + ")>(" + emitNumericExpr(*arg) + ")";
    }

    std::string emitSystemBitsValue(const InvocationExpressionSyntax& call)
    {
        auto arg = firstInvocationExpressionArg(call);
        if (!arg) {
            return "0";
        }
        auto widthForType = [&](const std::string& type) -> std::string {
            auto width = foldWidth(resolvedTypeWidth(type));
            if (!width.empty()) {
                return width;
            }
            if (!trim(type).empty()) {
                return "cpphdl::type_width<" + trim(type) + ">()";
            }
            return "";
        };
        auto rawArg = trim(exprText(arg->toString()));
        auto scopeSeparator = rawArg.rfind("::");
        if (scopeSeparator != std::string::npos) {
            if (auto width = widthForType(rawArg); !width.empty()) {
                return width;
            }
            auto scope = trim(rawArg.substr(0, scopeSeparator));
            auto name = trim(rawArg.substr(scopeSeparator + 2));
            // A scoped typedef is a type operand to $bits, not a value expression.
            // Resolve it through package metadata before exprWidth can emit decltype(type).
            // Scoped constants still follow the ordinary expression-width path below.
            if (auto* package = findModule(scope); package && package->isPackage) {
                if (auto it = package->types.find(name); it != package->types.end()) {
                    if (auto width = widthForType(it->second); !width.empty()) {
                        return width;
                    }
                }
                if (auto it = package->typeAliases.find(name); it != package->typeAliases.end()) {
                    if (auto width = widthForType(it->second); !width.empty()) {
                        return width;
                    }
                }
                if (auto it = package->typeWidths.find(name); it != package->typeWidths.end()) {
                    auto width = foldWidth(it->second);
                    return width.empty() ? it->second : width;
                }
            }
        }
        if (auto type = exprType(*arg); !type.empty()) {
            if (auto width = widthForType(type); !width.empty()) {
                return width;
            }
        }
        auto base = assignedBase(*arg);
        if (!base.empty()) {
            if (auto localType = lookupLocalType(base); !localType.empty()) {
                if (auto width = widthForType(localType); !width.empty()) {
                    return width;
                }
            }
            if (mod && mod->types.count(base)) {
                if (auto width = widthForType(mod->types[base]); !width.empty()) {
                    return width;
                }
            }
            if (auto knownTypeWidth = typeWidth(base); !knownTypeWidth.empty()) {
                auto width = foldWidth(knownTypeWidth);
                if (width.empty()) {
                    width = knownTypeWidth;
                }
                return width;
            }
        }
        auto width = foldWidth(exprWidth(*arg));
        return width.empty() ? "0" : width;
    }

    std::string emitSystemHighValue(const InvocationExpressionSyntax& call)
    {
        auto arg = firstInvocationExpressionArg(call);
        if (!arg) {
            return "0";
        }
        auto width = emitSystemBitsValue(call);
        if (isNumber(width)) {
            auto value = std::stoull(width);
            return value == 0 ? "0" : std::to_string(value - 1);
        }
        return "((" + width + ") == 0 ? 0 : (" + width + ") - 1)";
    }

    std::string emitSystemIsUnknownValue(const InvocationExpressionSyntax&)
    {
        return "false";
    }

    std::string pathType(std::string path)
    {
        path = trim(exprText(std::move(path)));
        if (path.find("::") != std::string::npos) {
            auto separator = path.rfind("::");
            auto scope = trim(path.substr(0, separator));
            auto name = trim(path.substr(separator + 2));
            if (!scope.empty() && !name.empty() &&
                name.find_first_of(".[(") == std::string::npos) {
                if (auto* package = findModule(scope)) {
                    for (const auto& constant : package->constants) {
                        auto declaration = trim(constant.second);
                        auto equals = declaration.find('=');
                        auto constantName = trim(equals == std::string::npos ? declaration :
                                                 declaration.substr(0, equals));
                        if (constantName == name) {
                            return constant.first;
                        }
                    }
                }
            }
            return "";
        }
        std::vector<std::string> names;
        for (size_t i = 0; i < path.size();) {
            if (!(std::isalpha(static_cast<unsigned char>(path[i])) || path[i] == '_')) {
                ++i;
                continue;
            }
            auto start = i++;
            while (i < path.size() && (std::isalnum(static_cast<unsigned char>(path[i])) || path[i] == '_')) {
                ++i;
            }
            names.push_back(path.substr(start, i - start));
            while (i < path.size() && std::isspace(static_cast<unsigned char>(path[i]))) {
                ++i;
            }
            if (i + 1 < path.size() && path[i] == '(' && path[i + 1] == ')') {
                i += 2;
            }
            while (i < path.size() && path[i] == '[') {
                int depth = 1;
                ++i;
                while (i < path.size() && depth != 0) {
                    if (path[i] == '[') {
                        ++depth;
                    }
                    else if (path[i] == ']') {
                        --depth;
                    }
                    ++i;
                }
            }
            while (i < path.size() && std::isspace(static_cast<unsigned char>(path[i]))) {
                ++i;
            }
            if (i >= path.size()) {
                break;
            }
            if (path[i] != '.') {
                return "";
            }
            ++i;
        }
        if (names.empty()) {
            return "";
        }
        auto type = lookupLocalType(names.front());
        if (type.empty() && mod && mod->types.count(names.front())) {
            type = mod->types[names.front()];
        }
        if (type.empty()) {
            return "";
        }
        for (size_t i = 1; i < names.size(); ++i) {
            type = fieldTypeFor(type, names[i]);
            if (type.empty()) {
                return "";
            }
        }
        return type;
    }

    std::vector<std::string> expressionFieldLowerBounds(const ExpressionSyntax& expr)
    {
        if (expr.kind == SyntaxKind::ParenthesizedExpression) {
            return expressionFieldLowerBounds(*expr.as<ParenthesizedExpressionSyntax>().expression);
        }
        if (expr.kind == SyntaxKind::MemberAccessExpression) {
            auto& member = expr.as<MemberAccessExpressionSyntax>();
            return fieldLowerBoundsFor(exprType(*member.left), tok(member.name));
        }
        auto path = trim(exprText(expr.toString()));
        auto dot = path.rfind('.');
        if (dot == std::string::npos) {
            return {};
        }
        auto parent = trim(path.substr(0, dot));
        auto field = trim(path.substr(dot + 1));
        auto select = field.find('[');
        if (select != std::string::npos) {
            field = trim(field.substr(0, select));
        }
        if (parent.empty() || field.empty() ||
            field.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") != std::string::npos) {
            return {};
        }
        return fieldLowerBoundsFor(pathType(parent), field);
    }

    std::string pathValueExpr(std::string path)
    {
        path = trim(exprText(std::move(path)));
        if (path.find("::") != std::string::npos || path.find('(') != std::string::npos) {
            return "";
        }
        std::vector<std::pair<std::string, std::string>> segments;
        for (size_t i = 0; i < path.size();) {
            if (!(std::isalpha(static_cast<unsigned char>(path[i])) || path[i] == '_')) {
                ++i;
                continue;
            }
            auto start = i++;
            while (i < path.size() && (std::isalnum(static_cast<unsigned char>(path[i])) || path[i] == '_')) {
                ++i;
            }
            auto name = path.substr(start, i - start);
            std::string selects;
            while (i < path.size() && path[i] == '[') {
                auto selStart = i;
                int depth = 1;
                ++i;
                while (i < path.size() && depth != 0) {
                    if (path[i] == '[') {
                        ++depth;
                    }
                    else if (path[i] == ']') {
                        --depth;
                    }
                    ++i;
                }
                selects += path.substr(selStart, i - selStart);
            }
            segments.push_back({name, selects});
            if (i >= path.size()) {
                break;
            }
            if (path[i] != '.') {
                return "";
            }
            ++i;
        }
        if (segments.empty()) {
            return "";
        }
        auto base = segments.front().first;
        std::string out;
        if (mod && mod->outputPortCppNames.count(base)) {
            auto field = segments.size() > 1 ? cppIdent(segments[1].first) : std::string();
            out = isAssignOnlyOutput(*mod, base) ? mod->outputPortCppNames[base] + "()" : emitCombOutputRead(*mod, base, field);
        }
        else if (mod && mod->portCppNames.count(base)) {
            out = mod->portCppNames[base] + "()";
        }
        else if (mod && isAssignDrivenVar(*mod, base)) {
            out = base + "()";
        }
        else {
            out = base;
        }
        out += replaceKeywordMemberAccess(segments.front().second);
        if (mod && segments.size() > 1 && !segments.front().second.empty()) {
            auto typeIt = mod->types.find(base);
            if (typeIt != mod->types.end() && scheduledMemoryType(typeIt->second) &&
                scalarMemory(typeIt->second)) {
                size_t selectorCount = 0;
                int depth = 0;
                for (char ch : segments.front().second) {
                    if (ch == '[') {
                        if (depth++ == 0) {
                            ++selectorCount;
                        }
                    }
                    else if (ch == ']' && depth > 0) {
                        --depth;
                    }
                }
                if (selectorCount == 1) {
                    out += "[0]";
                }
            }
        }
        for (size_t i = 1; i < segments.size(); ++i) {
            out += "." + cppIdent(segments[i].first);
            out += replaceKeywordMemberAccess(segments[i].second);
        }
        return out;
    }

    bool isOneBitOperatorResult(const ExpressionSyntax& expr)
    {
        if (expr.kind == SyntaxKind::ParenthesizedExpression) {
            return isOneBitOperatorResult(*expr.as<ParenthesizedExpressionSyntax>().expression);
        }
        if (BinaryExpressionSyntax::isKind(expr.kind)) {
            auto op = tok(expr.as<BinaryExpressionSyntax>().operatorToken);
            return op == "==" || op == "!=" || op == "<" || op == "<=" || op == ">" ||
                   op == ">=" || op == "&&" || op == "||";
        }
        if (PrefixUnaryExpressionSyntax::isKind(expr.kind)) {
            auto op = tok(expr.as<PrefixUnaryExpressionSyntax>().operatorToken);
            return op == "!" || op == "&" || op == "|" || op == "^" || op == "~&" ||
                   op == "~|" || op == "~^" || op == "^~";
        }
        return expr.kind == SyntaxKind::InsideExpression;
    }

    std::string exprWidth(const ExpressionSyntax& expr)
    {
        if (expr.kind == SyntaxKind::StringLiteralExpression) {
            auto bytes = expr.as<LiteralExpressionSyntax>().literal.valueText();
            return std::to_string(std::max<size_t>(1, bytes.size()) * 8);
        }
        if (expr.kind == SyntaxKind::ParenthesizedExpression) {
            return exprWidth(*expr.as<ParenthesizedExpressionSyntax>().expression);
        }
        if (isOneBitOperatorResult(expr)) {
            return "1";
        }
        auto text = trim(expr.toString());
        auto quote = text.find('\'');
        if (quote != std::string::npos) {
            if (quote > 0) {
                auto width = text.substr(0, quote);
                if (std::all_of(width.begin(), width.end(), [](char c) { return std::isdigit((unsigned char)c); })) {
                    return foldWidth(width);
                }
            }
            else {
                auto literal = trim(exprText(text));
                if (literal.rfind("0x", 0) == 0 || literal.rfind("0X", 0) == 0) {
                    return std::to_string(std::max<unsigned>(32, (literal.size() > 2 ? unsigned(literal.size() - 2) * 4u : 1u)));
                }
                if (literal.rfind("0b", 0) == 0 || literal.rfind("0B", 0) == 0) {
                    return std::to_string(std::max<unsigned>(32, (literal.size() > 2 ? unsigned(literal.size() - 2) : 1u)));
                }
            }
        }
        if (quote == std::string::npos) {
            auto literal = trim(text);
            if (!literal.empty() && (std::isdigit((unsigned char)literal[0]) || literal[0] == '.')) {
                auto clean = literal;
                clean.erase(std::remove(clean.begin(), clean.end(), '_'), clean.end());
                if (clean.rfind("0x", 0) == 0 || clean.rfind("0X", 0) == 0) {
                    return std::to_string(std::max<unsigned>(32, (clean.size() > 2 ? unsigned(clean.size() - 2) * 4u : 1u)));
                }
                if (clean.rfind("0b", 0) == 0 || clean.rfind("0B", 0) == 0) {
                    return std::to_string(std::max<unsigned>(32, (clean.size() > 2 ? unsigned(clean.size() - 2) : 1u)));
                }
                if (std::all_of(clean.begin(), clean.end(), [](char c) { return std::isdigit((unsigned char)c); })) {
                    return "32";
                }
            }
        }
        auto simple = trim(exprText(text));
        if (mod && expr.kind == SyntaxKind::IdentifierName) {
            if (auto it = mod->valueWidths.find(simple); it != mod->valueWidths.end()) {
                auto width = foldWidth(it->second);
                return width.empty() ? it->second : width;
            }
        }
        if (expr.kind == SyntaxKind::IdentifierName) {
            auto localType = lookupLocalType(simple);
            if (!localType.empty()) {
                auto width = foldWidth(resolvedTypeWidth(unwrapRegType(localType)));
                if (!width.empty()) {
                    return width;
                }
            }
            if (loopVars.count(simple)) {
                return "32";
            }
        }
        for (const auto& [prefix, defaultWidth] : configuredTextMap("HDLCPP_ENUM_WIDTH_PREFIXES")) {
            if (simple.rfind(prefix, 0) == 0) {
                auto name = simple.substr(prefix.size());
                if (name == "C0" || name == "C1" || name == "C2") {
                    return "2";
                }
                if (name.rfind("C0", 0) == 0 || name.rfind("C1", 0) == 0 || name.rfind("C2", 0) == 0) {
                    return "3";
                }
                return defaultWidth;
            }
        }
        if (auto literalWidth = numericLiteralWidth(simple); !literalWidth.empty()) {
            return literalWidth;
        }
        auto sizedCastWidthFromText = [&](const std::string& text) -> std::string {
            auto tick = text.find("'(");
            if (tick == std::string::npos || tick == 0) {
                return "";
            }
            auto open = tick + 1;
            auto close = matchingParenClose(text, open);
            if (close == std::string::npos || !trim(text.substr(close + 1)).empty()) {
                return "";
            }
            auto target = stripBalancedOuterParens(trim(text.substr(0, tick)));
            if (target.empty()) {
                return "";
            }
            if (!isSvWidthCastTarget(target)) {
                return "";
            }
            return foldWidth(replaceKeywordMemberAccess(exprText(target)));
        };
        // Only a cast node supplies a width target. A binary expression ending
        // in W'(value), or a call containing it, must not turn its preceding
        // value expression (possibly a runtime slice) into a template width.
        if (expr.kind == SyntaxKind::CastExpression) {
            if (auto castWidth = sizedCastWidthFromText(simple); !castWidth.empty()) {
                return castWidth;
            }
        }
        if (expr.kind == SyntaxKind::CastExpression) {
            auto& c = expr.as<CastExpressionSyntax>();
            auto rawTarget = trim(exprText(c.left->toString()));
            auto rawTargetValue = stripBalancedOuterParens(rawTarget);
            if (isSvWidthCastTarget(rawTargetValue)) {
                auto width = foldWidth(emitUntypedNumericExpr(*c.left));
                if (!width.empty()) {
                    return width;
                }
            }
            auto targetType = trim(cppTypeFromSvText(c.left->toString()));
            if (targetType.empty()) {
                targetType = replaceKeywordMemberAccess(rawTargetValue);
            }
            auto targetWidth = foldWidth(resolvedTypeWidth(targetType));
            if (targetWidth.empty()) {
                targetWidth = foldWidth(typeWidth(targetType));
            }
            if (targetWidth.empty()) {
                auto resolvedTarget = resolveAliasValueType(targetType);
                if (resolvedTarget != targetType) {
                    targetWidth = foldWidth(resolvedTypeWidth(resolvedTarget));
                    if (targetWidth.empty()) {
                        targetWidth = foldWidth(typeWidth(resolvedTarget));
                    }
                }
            }
            if (!targetWidth.empty()) {
                return targetWidth;
            }
        }
        if (expr.kind == SyntaxKind::ScopedName) {
            auto& scoped = expr.as<ScopedNameSyntax>();
            if (auto type = scopedSelectionType(scoped); !type.empty()) {
                return foldWidth(resolvedTypeWidth(type));
            }
            auto selectorWidth = [&]() -> std::string {
                if (scoped.right->kind == SyntaxKind::IdentifierSelectName) {
                    auto& n = scoped.right->as<IdentifierSelectNameSyntax>();
                    if (!n.selectors.empty()) {
                        auto last = n.selectors.back();
                        if (last && last->selector) {
                            return selectWidth(*last);
                        }
                    }
                }
                return "";
            }();
            if (!selectorWidth.empty()) {
                return foldWidth(selectorWidth);
            }
            auto width = foldWidth(resolvedTypeWidth(pathType(simple)));
            if (!width.empty()) {
                return width;
            }
            auto scopedValue = replaceKeywordMemberAccess(cppExprText(expr.toString()));
            if (!scopedValue.empty() && scopedValue.find("::") != std::string::npos) {
                return "cpphdl::type_width<std::remove_cvref_t<decltype(" + scopedValue + ")>>()";
            }
        }
        auto finalDottedSegmentHasSelect = [](const std::string& path) {
            auto dot = path.rfind('.');
            if (dot == std::string::npos) {
                return false;
            }
            return path.find('[', dot + 1) != std::string::npos;
        };
        if (!BinaryExpressionSyntax::isKind(expr.kind) &&
            simple.find('.') != std::string::npos && !finalDottedSegmentHasSelect(simple)) {
            auto width = foldWidth(resolvedTypeWidth(pathType(simple)));
            if (!width.empty()) {
                return width;
            }
            if (mod) {
                auto dot = simple.find('.');
                auto base = trim(simple.substr(0, dot));
                auto field = trim(simple.substr(dot + 1));
                if (!base.empty() && !field.empty() && field.find('.') == std::string::npos) {
                    auto baseType = lookupLocalType(base);
                    if (baseType.empty()) {
                        auto typeIt = mod->types.find(base);
                        if (typeIt != mod->types.end()) {
                            baseType = typeIt->second;
                        }
                    }
                    baseType = unwrappedValueType(baseType);
                    if (!baseType.empty()) {
                        auto accessor = isInterfaceSignalAccess(expr) ? "()" : "";
                        return "cpphdl::type_width<std::remove_cvref_t<decltype(std::declval<" + baseType + ">()." + field + accessor + ")>>()";
                    }
                }
            }
            auto emitted = pathValueExpr(simple);
            if (emitted.find('.') != std::string::npos) {
                return "cpphdl::type_width<std::remove_cvref_t<decltype(" + emitted + ")>>()";
            }
        }
        if (mod && expr.kind == SyntaxKind::IdentifierName && mod->types.count(simple)) {
            auto w = resolvedTypeWidth(mod->types[simple]);
            if (!w.empty()) {
                return foldWidth(w);
            }
        }
        if (expr.kind == SyntaxKind::IdentifierSelectName) {
            auto& n = expr.as<IdentifierSelectNameSyntax>();
            if (mod) {
                auto baseName = tok(n.identifier);
                auto selectedType = lookupLocalType(baseName);
                if (selectedType.empty()) {
                    auto it = mod->types.find(baseName);
                    if (it != mod->types.end()) {
                        selectedType = it->second;
                    }
                }
                if (selectedType.empty() && mod->outputPortCppNames.count(baseName)) {
                    selectedType = outputStorageType(*mod, baseName, mod->outputPortCppNames[baseName]);
                }
                if (!selectedType.empty()) {
                    selectedType = unwrapRegType(selectedType);
                    bool consumedArraySelect = false;
                    for (auto s : n.selectors) {
                        if (selectedType.rfind("array<", 0) == 0 || selectedType.rfind("std::array<", 0) == 0) {
                            auto args = templateArgsFor(selectedType, "array");
                            if (args.empty()) {
                                args = templateArgsFor(selectedType, "std::array");
                            }
                            if (args.size() >= 2) {
                                auto elemWidth = foldWidth(resolvedTypeWidth(args[0]));
                                if (!elemWidth.empty() && s->selector && RangeSelectSyntax::isKind(s->selector->kind)) {
                                    auto count = foldWidth(selectTemplateWidth(*s));
                                    if (!count.empty()) {
                                        return foldWidth("(" + elemWidth + ") * (" + count + ")");
                                    }
                                }
                                selectedType = args[0];
                                consumedArraySelect = true;
                                continue;
                            }
                        }
                        if (s->selector && RangeSelectSyntax::isKind(s->selector->kind)) {
                            auto raw = selectTemplateWidth(*s);
                            auto folded = foldWidth(raw);
                            if (!folded.empty()) {
                                return folded;
                            }
                            if (!raw.empty()) {
                                return raw;
                            }
                        }
                        else if (s->selector && s->selector->kind == SyntaxKind::BitSelect &&
                                 mod->typeParamNames.count(selectedType)) {
                            auto emitted = emitExpr(expr);
                            if (!emitted.empty()) {
                                return "cpphdl::type_width<cpphdl::value_type_for_ref_t<decltype(" + emitted + ")>>()";
                            }
                        }
                        else {
                            auto w = foldWidth(selectWidth(*s));
                            if (!w.empty()) {
                                return w;
                            }
                        }
                    }
                    if (consumedArraySelect) {
                        selectedType = resolveAliasValueType(selectedType);
                        auto w = foldWidth(resolvedTypeWidth(selectedType));
                        return w;
                    }
                }
            }
            if (n.selectors.size() >= 2) {
                auto last = n.selectors.back();
                if (last && last->selector && last->selector->kind == SyntaxKind::BitSelect) {
                    auto width = foldWidth(selectWidth(*last));
                    if (!width.empty()) {
                        return width;
                    }
                }
            }
            auto width = foldWidth(selectsWidth(n.selectors));
            if (!width.empty()) {
                return width;
            }
        }
        if (expr.kind == SyntaxKind::MemberAccessExpression) {
            auto& member = expr.as<MemberAccessExpressionSyntax>();
            auto width = foldWidth(resolvedTypeWidth(exprType(expr)));
            if (!width.empty()) {
                return width;
            }
            auto selectedBase = assignedBase(*member.left);
            if (mod && !selectedBase.empty()) {
                auto selectedType = mod->types.find(selectedBase);
                if (selectedType != mod->types.end() && scheduledMemoryType(selectedType->second) &&
                    scalarMemory(selectedType->second)) {
                    bool directElementSelect = false;
                    if (member.left->kind == SyntaxKind::IdentifierSelectName) {
                        directElementSelect = member.left->as<IdentifierSelectNameSyntax>().selectors.size() == 1;
                    }
                    else if (member.left->kind == SyntaxKind::ElementSelectExpression) {
                        auto& element = member.left->as<ElementSelectExpressionSyntax>();
                        directElementSelect = element.left &&
                            element.left->kind == SyntaxKind::IdentifierName;
                    }
                    if (directElementSelect) {
                        auto addressable = emitMemberBaseExpr(*member.left) + "[0]." + cppIdent(tok(member.name));
                        return "cpphdl::type_width<cpphdl::value_type_for_ref_t<decltype(" + addressable + ")>>()";
                    }
                }
            }
            auto baseType = unwrappedValueType(exprType(*member.left));
            auto field = tok(member.name);
            if (!baseType.empty() && !field.empty()) {
                auto accessor = isInterfaceSignalMemberAccess(member) ? "()" : "";
                return "cpphdl::type_width<std::remove_cvref_t<decltype(std::declval<" + baseType + ">()." + field + accessor + ")>>()";
            }
            auto emitted = pathValueExpr(expr.toString());
            if (emitted.find('.') != std::string::npos) {
                return "cpphdl::type_width<std::remove_cvref_t<decltype(" + emitted + ")>>()";
            }
        }
        if (expr.kind == SyntaxKind::ElementSelectExpression) {
            auto& e = expr.as<ElementSelectExpressionSyntax>();
            if (e.select) {
                if (e.left->kind == SyntaxKind::ElementSelectExpression && e.select->selector &&
                    e.select->selector->kind == SyntaxKind::BitSelect) {
                    auto width = foldWidth(selectWidth(*e.select));
                    if (!width.empty()) {
                        return width;
                    }
                }
                auto leftType = unwrapRegType(resolveAliasValueType(exprType(*e.left)));
                auto arrayArgs = templateArgsFor(leftType, "array");
                if (arrayArgs.empty()) {
                    arrayArgs = templateArgsFor(leftType, "std::array");
                }
                if (arrayArgs.size() >= 2 && e.select->selector) {
                    auto elemWidth = foldWidth(resolvedTypeWidth(arrayArgs[0]));
                    if (elemWidth.empty()) {
                        elemWidth = foldWidth(resolvedTypeWidth(resolveAliasValueType(arrayArgs[0])));
                    }
                    if (elemWidth.empty() && !trim(arrayArgs[0]).empty()) {
                        elemWidth = "cpphdl::type_width<" + trim(arrayArgs[0]) + ">()";
                    }
                    if (!elemWidth.empty()) {
                        if (e.select->selector->kind == SyntaxKind::BitSelect) {
                            return elemWidth;
                        }
                        if (RangeSelectSyntax::isKind(e.select->selector->kind)) {
                            auto count = foldWidth(selectTemplateWidth(*e.select));
                            if (!count.empty()) {
                                return foldWidth("(" + elemWidth + ") * (" + count + ")");
                            }
                        }
                    }
                }
                if (e.left->kind == SyntaxKind::IdentifierName) {
                    auto baseName = tok(e.left->as<IdentifierNameSyntax>().identifier);
                    if (loopVars.count(baseName)) {
                        auto w = foldWidth(selectWidth(*e.select));
                        if (!w.empty()) {
                            return w;
                        }
                    }
                }
                auto rawSelect = e.select->toString();
                if ((loopVars.count("i") && rawSelect.find("i") != std::string::npos) ||
                    (loopVars.count("j") && rawSelect.find("j") != std::string::npos) ||
                    (loopVars.count("k") && rawSelect.find("k") != std::string::npos) ||
                    (loopVars.count("z_gen") && rawSelect.find("z_gen") != std::string::npos) ||
                    (loopVars.count("w_gen") && rawSelect.find("w_gen") != std::string::npos)) {
                    return "64";
                }
                auto rawWidth = selectWidth(*e.select);
                if (rawWidth.find("(i") != std::string::npos ||
                    rawWidth.find("(j") != std::string::npos ||
                    rawWidth.find("(k") != std::string::npos ||
                    rawWidth.find("(uint64_t)(i)") != std::string::npos ||
                    rawWidth.find("(uint64_t)(j)") != std::string::npos ||
                    rawWidth.find("(uint64_t)(k)") != std::string::npos ||
                    rawWidth.find("(uint64_t)((uint64_t)(i))") != std::string::npos ||
                    rawWidth.find("(uint64_t)((uint64_t)(j))") != std::string::npos ||
                    rawWidth.find("(uint64_t)((uint64_t)(k))") != std::string::npos ||
                    rawWidth.find("* i") != std::string::npos ||
                    rawWidth.find("* j") != std::string::npos ||
                    rawWidth.find("* k") != std::string::npos ||
                    rawWidth.find(" i ") != std::string::npos ||
                    rawWidth.find(" j ") != std::string::npos ||
                    rawWidth.find(" k ") != std::string::npos) {
                    return "64";
                }
                auto width = foldWidth(rawWidth);
                if (!width.empty()) {
                    return width;
                }
                if (!rawWidth.empty()) {
                    return rawWidth;
                }
            }
        }
        if (expr.kind == SyntaxKind::ElementSelectExpression) {
            auto& e = expr.as<ElementSelectExpressionSyntax>();
            if (e.select) {
                auto width = foldWidth(selectWidth(*e.select));
                if (!width.empty()) {
                    return width;
                }
            }
        }
        if (expr.kind == SyntaxKind::InvocationExpression) {
            auto& i = expr.as<InvocationExpressionSyntax>();
            auto rawCallee = invocationCalleeRaw(i);
            if (rawCallee == "$signed" || rawCallee == "$unsigned") {
                if (auto arg = firstInvocationExpressionArg(i)) {
                    return exprWidth(*arg);
                }
                return "64";
            }
            if (auto width = systemFunctionReturnWidth(rawCallee); !width.empty()) {
                return width;
            }
            auto width = knownFunctionReturnWidth(exprText(i.left->toString()));
            if (!width.empty()) {
                return width;
            }
            if (mod) {
                auto callee = trim(exprText(i.left->toString()));
                auto lookup = [&](std::string name) -> std::string {
                    auto it = mod->functionReturnTypes.find(name);
                    if (it != mod->functionReturnTypes.end()) {
                        return it->second;
                    }
                    auto pos = name.rfind("::");
                    if (pos != std::string::npos) {
                        it = mod->functionReturnTypes.find(name.substr(pos + 2));
                        if (it != mod->functionReturnTypes.end()) {
                            return it->second;
                        }
                    }
                    return "";
                };
                auto retType = lookup(callee);
                auto retWidth = foldWidth(typeWidth(retType));
                if (retWidth.empty()) {
                    retWidth = foldWidth(logicWidth(retType));
                }
                if (!retWidth.empty()) {
                    return retWidth;
                }
            }
        }
        if (PrefixUnaryExpressionSyntax::isKind(expr.kind)) {
            auto& u = expr.as<PrefixUnaryExpressionSyntax>();
            auto op = tok(u.operatorToken);
            // Unary bitwise complement is self-determined from its operand in SV.
            // Slang can report the width propagated by the enclosing assignment,
            // which must not widen a bit-select used as a concatenation operand.
            if (op == "~") {
                auto operand = bitwiseExprWidth(*u.operand);
                if (!operand.empty()) {
                    return operand;
                }
            }
            auto operand = foldWidth(exprWidth(*u.operand));
            if (!operand.empty()) {
                return operand;
            }
        }
        if (expr.kind == SyntaxKind::ConcatenationExpression) {
            size_t total = 0;
            bool allConst = true;
            std::vector<std::string> widths;
            for (auto e : expr.as<ConcatenationExpressionSyntax>().expressions) {
                auto rawWidth = bitwiseExprWidth(*e);
                auto w = foldWidth(rawWidth);
                if (w.empty() && !rawWidth.empty()) {
                    w = rawWidth;
                }
                if (w.empty() || w == "1") {
                    auto valueType = resolveAliasValueType(exprType(*e));
                    auto primitive = valueType.empty() || valueType == "bool" || valueType == "unsigned" ||
                        valueType == "u8" || valueType == "u16" || valueType == "u32" || valueType == "u64" ||
                        valueType == "uint8_t" || valueType == "uint16_t" || valueType == "uint32_t" ||
                        valueType == "uint64_t" || valueType.rfind("logic<", 0) == 0 || valueType.rfind("u<", 0) == 0;
                    if (!primitive) {
                        auto typeW = foldWidth(resolvedTypeWidth(valueType));
                        if (!typeW.empty()) {
                            w = typeW;
                        }
                    }
                }
                if (!w.empty()) {
                    widths.push_back(w);
                }
                if (w.empty() || !isNumber(w)) {
                    allConst = false;
                    continue;
                }
                total += std::stoul(w);
            }
            if (allConst) {
                return std::to_string(total);
            }
            if (!widths.empty()) {
                std::string out;
                for (auto& w : widths) {
                    if (!out.empty()) {
                        out += "+";
                    }
                    out += "(" + w + ")";
                }
                return out;
            }
        }
        if (expr.kind == SyntaxKind::MultipleConcatenationExpression) {
            auto& m = expr.as<MultipleConcatenationExpressionSyntax>();
            auto count = replaceKeywordMemberAccess(exprText(m.expression->toString()));
            if (count.size() >= 2 && count.front() == '{' && count.back() == '}') {
                count = trim(count.substr(1, count.size() - 2));
            }
            auto rawInnerWidth = exprWidth(*m.concatenation);
            auto innerWidth = foldWidth(rawInnerWidth);
            if (innerWidth.empty() && !rawInnerWidth.empty()) {
                innerWidth = rawInnerWidth;
            }
            if (!count.empty() && !innerWidth.empty() &&
                isNumber(count) && isNumber(innerWidth)) {
                return std::to_string(std::stoul(count) * std::stoul(innerWidth));
            }
            if (!count.empty() && !innerWidth.empty()) {
                return "(" + count + ")*(" + innerWidth + ")";
            }
        }
        auto selectedArrayWidth = [&]() -> std::string {
            if (!mod) {
                return "";
            }
            std::string base;
            const ElementSelectSyntax* select = nullptr;
            if (expr.kind == SyntaxKind::IdentifierSelectName) {
                auto& n = expr.as<IdentifierSelectNameSyntax>();
                if (n.selectors.empty()) {
                    return "";
                }
                base = tok(n.identifier);
                select = n.selectors.back();
            }
            else if (expr.kind == SyntaxKind::ElementSelectExpression) {
                auto& e = expr.as<ElementSelectExpressionSyntax>();
                base = assignedBase(*e.left);
                select = e.select;
            }
            if (base.empty() || !select || !select->selector) {
                return "";
            }
            auto storageType = mod->types.count(base) ? mod->types[base] : std::string();
            if (storageType.empty() && mod->outputPortCppNames.count(base)) {
                storageType = outputStorageType(*mod, base, mod->outputPortCppNames[base]);
            }
            if (storageType.empty()) {
                return "";
            }
            auto type = resolveAliasValueType(unwrapRegType(storageType));
            auto args = templateArgsFor(type, "array");
            if (args.empty()) {
                args = templateArgsFor(type, "std::array");
            }
            if (args.size() < 2) {
                return "";
            }
            auto elemWidth = foldWidth(resolvedTypeWidth(args[0]));
            if (elemWidth.empty()) {
                elemWidth = foldWidth(resolvedTypeWidth(resolveAliasValueType(args[0])));
            }
            if (elemWidth.empty() && !trim(args[0]).empty()) {
                elemWidth = "cpphdl::type_width<" + trim(args[0]) + ">()";
            }
            if (elemWidth.empty()) {
                return "";
            }
            if (select->selector->kind == SyntaxKind::BitSelect) {
                return elemWidth;
            }
            if (RangeSelectSyntax::isKind(select->selector->kind)) {
                auto count = foldWidth(selectTemplateWidth(*select));
                if (!count.empty()) {
                    return foldWidth("(" + elemWidth + ") * (" + count + ")");
                }
            }
            return "";
        }();
        if (!selectedArrayWidth.empty()) {
            return selectedArrayWidth;
        }
        if (mod) {
            auto directType = exprType(expr);
            auto directWidth = foldWidth(typeWidth(directType));
            if (!directWidth.empty()) {
                return directWidth;
            }
        }
        auto base = assignedBase(expr);
        if (mod->types.count(base)) {
            auto w = typeWidth(mod->types[base]);
            if (!w.empty()) {
                return foldWidth(w);
            }
        }
        if (expr.kind == SyntaxKind::ConditionalExpression) {
            auto& c = expr.as<ConditionalExpressionSyntax>();
            auto left = foldWidth(exprWidth(*c.left));
            auto right = foldWidth(exprWidth(*c.right));
            if (isNumber(left) && isNumber(right)) {
                return std::to_string(std::max(std::stoul(left), std::stoul(right)));
            }
            if (!left.empty() && left == right) {
                return left;
            }
            if (left.rfind("cpphdl::type_width<", 0) == 0 && right == "1") {
                return left;
            }
            if (right.rfind("cpphdl::type_width<", 0) == 0 && left == "1") {
                return right;
            }
            if (isZeroLiteralExpr(*c.left) && !right.empty()) {
                return right;
            }
            if (isZeroLiteralExpr(*c.right) && !left.empty()) {
                return left;
            }
            if (!left.empty() || !right.empty()) {
                return "64";
            }
        }
        if (BinaryExpressionSyntax::isKind(expr.kind)) {
            auto& b = expr.as<BinaryExpressionSyntax>();
            auto op = tok(b.operatorToken);
            auto usableWidth = [](std::string width) {
                width = foldWidth(std::move(width));
                if (width.find(".bits(") != std::string::npos ||
                    width.find("'(") != std::string::npos ||
                    width.find('[') != std::string::npos ||
                    width.find(']') != std::string::npos) {
                    return std::string();
                }
                return width;
            };
            auto left = usableWidth(exprWidth(*b.left));
            auto right = usableWidth(exprWidth(*b.right));
            if (op == "<<" || op == ">>" || op == "<<<" || op == ">>>") {
                return left.empty() ? "32" : left;
            }
            if (isNumber(left) && isNumber(right)) {
                return std::to_string(std::max(std::stoul(left), std::stoul(right)));
            }
            if (!left.empty()) {
                return left;
            }
            if (!right.empty()) {
                return right;
            }
        }
        if (PrefixUnaryExpressionSyntax::isKind(expr.kind)) {
            auto& u = expr.as<PrefixUnaryExpressionSyntax>();
            auto op = tok(u.operatorToken);
            if (op == "!" || op == "&" || op == "|" || op == "^" || op == "~&" || op == "~|" || op == "~^" || op == "^~") {
                return "1";
            }
            auto operand = foldWidth(exprWidth(*u.operand));
            if (!operand.empty()) {
                return operand;
            }
        }
        return "1";
    }

    std::string emittedBitsCallWidth(const std::string& expr)
    {
        auto pos = expr.rfind(".bits(");
        if (pos == std::string::npos) {
            return "";
        }
        auto start = pos + 6;
        int depth = 1;
        size_t comma = std::string::npos;
        size_t end = std::string::npos;
        for (size_t i = start; i < expr.size(); ++i) {
            if (expr[i] == '(') {
                ++depth;
            }
            else if (expr[i] == ')') {
                if (--depth == 0) {
                    end = i;
                    break;
                }
            }
            else if (expr[i] == ',' && depth == 1) {
                comma = i;
            }
        }
        if (comma == std::string::npos || end == std::string::npos || comma <= start || comma >= end) {
            return "";
        }
        auto left = foldWidth(expr.substr(start, comma - start));
        auto right = foldWidth(expr.substr(comma + 1, end - comma - 1));
        auto zeroBound = [](std::string value) {
            value = trim(value);
            if (isZeroLiteralText(value)) {
                return true;
            }
            auto compact = value;
            compact.erase(std::remove_if(compact.begin(), compact.end(), [](unsigned char c) {
                return std::isspace(c);
            }), compact.end());
            return compact.find("(0)&") != std::string::npos ||
                   compact.find("(0))&") != std::string::npos ||
                   compact.find("(uint64_t)(0)") != std::string::npos;
        };
        if (isNumber(left) && isNumber(right)) {
            auto lv = std::stoul(left);
            auto rv = std::stoul(right);
            return std::to_string((lv > rv ? lv - rv : rv - lv) + 1);
        }
        if (zeroBound(right)) {
            return "(" + left + ")+1";
        }
        return "";
    }

    std::string emittedLogicCastWidth(const std::string& expr)
    {
        auto pos = expr.find("logic<");
        if (pos == std::string::npos) {
            return "";
        }
        auto start = pos + 6;
        int depth = 1;
        for (size_t i = start; i < expr.size(); ++i) {
            if (i + 1 < expr.size() && expr[i] == '<' && expr[i + 1] == '<') {
                ++i;
                continue;
            }
            if (i + 1 < expr.size() && expr[i] == '>' && expr[i + 1] == '>') {
                ++i;
                continue;
            }
            if (expr[i] == '<') {
                ++depth;
            }
            else if (expr[i] == '>') {
                if (--depth == 0) {
                    return trim(expr.substr(start, i - start));
                }
            }
        }
        return "";
    }

    std::string emittedConcatOperandCastWidth(const std::string& expr)
    {
        std::string first;
        size_t pos = 0;
        while ((pos = expr.find("logic<", pos)) != std::string::npos) {
            auto start = pos + 6;
            int depth = 1;
            std::string width;
            for (size_t i = start; i < expr.size(); ++i) {
                if (i + 1 < expr.size() && expr[i] == '<' && expr[i + 1] == '<') {
                    ++i;
                    continue;
                }
                if (i + 1 < expr.size() && expr[i] == '>' && expr[i + 1] == '>') {
                    ++i;
                    continue;
                }
                if (expr[i] == '<') {
                    ++depth;
                }
                else if (expr[i] == '>') {
                    if (--depth == 0) {
                        width = trim(expr.substr(start, i - start));
                        pos = i + 1;
                        break;
                    }
                }
            }
            if (width.empty()) {
                break;
            }
            if (first.empty()) {
                first = width;
            }
            auto folded = foldWidth(width);
            if (folded != "64") {
                return width;
            }
        }
        return first;
    }

    bool emittedOneBitValueExpr(const std::string& expr)
    {
        auto s = stripBalancedOuterParens(trim(expr));
        return s.rfind("logic<1>(", 0) == 0 ||
               s.rfind("(uint64_t)(logic<1>(", 0) == 0 ||
               s.rfind("uint64_t(logic<1>(", 0) == 0;
    }

    bool isBitSelectOperand(const ExpressionSyntax& expr)
    {
        const ExpressionSyntax* e = &expr;
        while (e->kind == SyntaxKind::ParenthesizedExpression) {
            e = e->as<ParenthesizedExpressionSyntax>().expression;
        }
        if (e->kind == SyntaxKind::ElementSelectExpression) {
            auto& sel = e->as<ElementSelectExpressionSyntax>();
            auto baseType = unwrapRegType(resolveAliasValueType(exprType(*sel.left)));
            if (templateArgsFor(baseType, "array").size() >= 2 ||
                templateArgsFor(baseType, "std::array").size() >= 2 ||
                memoryArgs(baseType).size() == 3) {
                // An array element select is not a one-bit vector select.
                // In particular packed struct fields may contain multi-bit lanes.
                return false;
            }
            return sel.select && sel.select->selector &&
                   sel.select->selector->kind == SyntaxKind::BitSelect;
        }
        if (e->kind == SyntaxKind::IdentifierSelectName) {
            auto& n = e->as<IdentifierSelectNameSyntax>();
            if (n.selectors.empty()) {
                return false;
            }
            auto selectedType = lookupLocalType(tok(n.identifier));
            if (selectedType.empty() && mod) {
                auto it = mod->types.find(tok(n.identifier));
                if (it != mod->types.end()) {
                    selectedType = it->second;
                }
            }
            selectedType = unwrapRegType(resolveAliasValueType(selectedType));
            for (size_t index = 0; index < n.selectors.size(); ++index) {
                auto selector = n.selectors[index];
                auto arrayArgs = templateArgsFor(selectedType, "array");
                if (arrayArgs.empty()) {
                    arrayArgs = templateArgsFor(selectedType, "std::array");
                }
                if (arrayArgs.size() >= 2) {
                    selectedType = unwrapRegType(resolveAliasValueType(arrayArgs[0]));
                    continue;
                }
                if (mod && mod->typeParamNames.count(selectedType)) {
                    // This can be a multi-bit array element. Its instantiated
                    // C++ value type resolves the width; do not force one bit.
                    return false;
                }
                return index + 1 == n.selectors.size() && selector && selector->selector &&
                       selector->selector->kind == SyntaxKind::BitSelect;
            }
            if (!selectedType.empty()) {
                return false;
            }
            auto last = n.selectors.back();
            return last && last->selector &&
                   last->selector->kind == SyntaxKind::BitSelect;
        }
        if (e->kind == SyntaxKind::ScopedName) {
            auto& scoped = e->as<ScopedNameSyntax>();
            bool bitSelect = false;
            if (!scopedSelectionType(scoped, &bitSelect).empty()) return bitSelect;
            if (scoped.right && scoped.right->kind == SyntaxKind::IdentifierSelectName) {
                return isBitSelectOperand(*scoped.right);
            }
        }
        return false;
    }

    std::string runtimeRangeSelectWidth(const ElementSelectSyntax& select)
    {
        if (!select.selector || !RangeSelectSyntax::isKind(select.selector->kind)) {
            return "";
        }
        auto bounds = indexedRangeBounds(select.selector->as<RangeSelectSyntax>());
        if (!textMentionsRuntimeIndex(bounds.first) && !textMentionsRuntimeIndex(bounds.second)) {
            return "";
        }
        return "(" + bounds.first + ")-(" + bounds.second + ")+1";
    }

    std::string rangeSelectOperandWidth(const ExpressionSyntax& expr)
    {
        const ExpressionSyntax* e = &expr;
        while (e->kind == SyntaxKind::ParenthesizedExpression) {
            e = e->as<ParenthesizedExpressionSyntax>().expression;
        }
        auto widthForSelect = [&](const ElementSelectSyntax& select) -> std::string {
            if (!select.selector || !RangeSelectSyntax::isKind(select.selector->kind)) {
                return "";
            }
            auto runtimeWidth = runtimeRangeSelectWidth(select);
            if (!runtimeWidth.empty()) {
                return runtimeWidth;
            }
            auto width = foldWidth(selectTemplateWidth(select));
            if (width.empty()) {
                width = selectTemplateWidth(select);
            }
            return width;
        };
        if (e->kind == SyntaxKind::ElementSelectExpression) {
            auto& sel = e->as<ElementSelectExpressionSyntax>();
            auto leftType = unwrapRegType(resolveAliasValueType(exprType(*sel.left)));
            if (leftType.empty() && mod) {
                auto leftBase = assignedBase(*sel.left);
                auto it = mod->types.find(leftBase);
                if (it != mod->types.end()) {
                    leftType = unwrapRegType(resolveAliasValueType(it->second));
                }
                else if (mod->outputPortCppNames.count(leftBase)) {
                    leftType = unwrapRegType(resolveAliasValueType(outputStorageType(*mod, leftBase, mod->outputPortCppNames[leftBase])));
                }
            }
            auto arrayArgs = templateArgsFor(leftType, "array");
            if (arrayArgs.empty()) {
                arrayArgs = templateArgsFor(leftType, "std::array");
            }
            if (!arrayArgs.empty()) {
                auto elemWidth = foldWidth(resolvedTypeWidth(arrayArgs[0]));
                if (elemWidth.empty()) {
                    elemWidth = foldWidth(resolvedTypeWidth(resolveAliasValueType(arrayArgs[0])));
                }
                if (elemWidth.empty() && !trim(arrayArgs[0]).empty()) {
                    elemWidth = "cpphdl::type_width<" + trim(arrayArgs[0]) + ">()";
                }
                if (!elemWidth.empty() && sel.select && RangeSelectSyntax::isKind(sel.select->selector->kind)) {
                    auto count = widthForSelect(*sel.select);
                    if (count.empty()) {
                        count = selectTemplateWidth(*sel.select);
                    }
                    if (!count.empty()) {
                        return foldWidth("(" + elemWidth + ") * (" + count + ")");
                    }
                }
                return elemWidth;
            }
            return sel.select ? widthForSelect(*sel.select) : std::string();
        }
        if (e->kind == SyntaxKind::IdentifierSelectName) {
            auto& n = e->as<IdentifierSelectNameSyntax>();
            if (n.selectors.empty()) {
                return "";
            }
            auto last = n.selectors.back();
            if (!last) return "";
            auto count = widthForSelect(*last);
            if (count.empty()) return "";
            auto type = resolveSelectType(pathType(tok(n.identifier)));
            for (size_t index = 0; index + 1 < n.selectors.size(); ++index) {
                auto args = selectArrayArgs(type);
                if (args.size() < 2) return count;
                if (n.selectors[index]->selector->kind == SyntaxKind::BitSelect) {
                    type = resolveSelectType(args.front());
                }
            }
            auto args = selectArrayArgs(type);
            if (args.size() < 2) return count;
            auto elementType = resolveSelectType(args.front());
            auto elementWidth = foldWidth(resolvedTypeWidth(elementType));
            if (elementWidth.empty()) elementWidth = "cpphdl::type_width<" + elementType + ">()";
            return foldWidth("(" + elementWidth + ") * (" + count + ")");
        }
        if (e->kind == SyntaxKind::ScopedName) {
            auto& scoped = e->as<ScopedNameSyntax>();
            if (scoped.right && scoped.right->kind == SyntaxKind::IdentifierSelectName) {
                return rangeSelectOperandWidth(*scoped.right);
            }
        }
        return "";
    }

    std::string emitConcatOperand(const ExpressionSyntax& expr, const std::string& width,
                                  bool runtimeWidth = false)
    {
        // The result of a comparison, logical operator, or reduction has one
        // bit even when numeric emission contains casts of wider arguments.
        if (isOneBitOperatorResult(expr)) {
            return "logic<1>(" + emitNumericExpr(expr) + ")";
        }
        // The numeric emitter returns a uint64_t for packed reads. Keep the
        // structured value when the operand can span more than one word,
        // including widths that are only known after template substitution.
        if (!runtimeWidth && !width.empty() && (!isNumber(width) || std::stoul(width) > 64)) {
            return emitExpr(expr);
        }
        return emitNumericExpr(expr);
    }

    std::string emitConcat(const ConcatenationExpressionSyntax& c)
    {
        std::vector<std::pair<std::string, std::string>> parts;
        size_t total = 0;
        bool numeric = true;
        bool runtimeWidth = false;
        auto isRuntimeWidth = [&](const std::string& width) {
            // Names inside decltype determine an instantiated type, not a
            // runtime width. Keep fixed-size array element concatenations fast.
            const auto valueWidth = stripDecltypeExpressions(width);
            if (textMentionsRuntimeIndex(valueWidth)) {
                return true;
            }
            return std::any_of(loopVars.begin(), loopVars.end(), [&](const std::string& name) {
                return isIdentifierUsed(valueWidth, name);
            });
        };
        for (auto e : c.expressions) {
            auto rawWidth = bitwiseExprWidth(*e);
            auto width = foldWidth(rawWidth);
            if (width.empty() && !rawWidth.empty()) {
                width = rawWidth;
            }
            // A statically empty replication contributes no concatenation bits.
            // Keep symbolic widths: parameter overrides can make them nonzero.
            if (width == "0") {
                continue;
            }
            // Imported package functions may be declared in a separately converted source.
            // Preserve their generated C++ result type instead of borrowing a cast width
            // from an argument or defaulting the concatenation operand to 64 bits.
            if (e->kind == SyntaxKind::InvocationExpression) {
                auto& invocation = e->as<InvocationExpressionSyntax>();
                auto callee = trim(exprText(invocation.left->toString()));
                auto knownLocally = mod && (mod->functionReturnTypes.count(callee) ||
                    (callee.find("::") != std::string::npos &&
                     mod->functionReturnTypes.count(callee.substr(callee.rfind("::") + 2))));
                if (callee.rfind("$", 0) != 0 && !knownLocally &&
                    knownFunctionReturnWidth(callee).empty()) {
                    width = "cpphdl::type_width<std::remove_cvref_t<decltype(" + emitExpr(*e) + ")>>()";
                }
            }
            if (isBitSelectOperand(*e)) {
                width = "1";
            }
            auto rangeSelectWidth = rangeSelectOperandWidth(*e);
            if (!rangeSelectWidth.empty()) {
                width = rangeSelectWidth;
            }
            auto operandRuntimeWidth = isRuntimeWidth(width);
            runtimeWidth = runtimeWidth || operandRuntimeWidth;
            auto valueType = unwrappedValueType(exprType(*e));
            auto primitive = valueType.empty() || valueType == "bool" || valueType == "unsigned" ||
                valueType == "u8" || valueType == "u16" || valueType == "u32" || valueType == "u64" ||
                valueType == "uint8_t" || valueType == "uint16_t" || valueType == "uint32_t" || valueType == "uint64_t" ||
                valueType.rfind("logic<", 0) == 0 || valueType.rfind("u<", 0) == 0;
            auto numericEmitted = emitConcatOperand(*e, width, operandRuntimeWidth);
            const bool numericIsOneBit = emittedOneBitValueExpr(numericEmitted) &&
                (width.empty() || width == "1");
            if (numericIsOneBit) {
                width = "1";
            }
            // A bit-select is self-determined at one bit even when slang reports
            // its enclosing unpacked array as the expression type. Do not let the
            // aggregate fallback widen that selected bit to the container width.
            if ((width.empty() || width == "1") && !primitive &&
                !isBitSelectOperand(*e) && !numericIsOneBit) {
                auto resolvedValueWidth = foldWidth(resolvedTypeWidth(resolveAliasValueType(exprType(*e))));
                if (!resolvedValueWidth.empty()) {
                    width = resolvedValueWidth;
                }
            }
            const bool widthDescribesValueType = width.find("type_width<") != std::string::npos;
            auto emitted = (!numericIsOneBit && !operandRuntimeWidth &&
                            (!primitive || widthDescribesValueType) && !width.empty())
                ? "cpphdl::pack_value<" + width + ">(" + emitExpr(*e) + ")"
                : numericEmitted;
            auto bitsWidth = emittedBitsCallWidth(emitted);
            if (!bitsWidth.empty() && emitted.find("cat{") == std::string::npos) {
                width = bitsWidth;
            }
            if (emittedOneBitValueExpr(emitted)) {
                width = "1";
            }
            auto castWidth = emittedConcatOperandCastWidth(emitted);
            if (!castWidth.empty() && emitted.find("cat{") == std::string::npos &&
                (rangeSelectWidth.empty() || emitted.find("__cpphdl_slice_out") != std::string::npos) &&
                (width.empty() ||
                 (width == "1" && !isBitSelectOperand(*e) && !emittedOneBitValueExpr(emitted)) ||
                 emitted.find("__cpphdl_slice_out") != std::string::npos)) {
                width = castWidth;
            }
            if (width.empty()) {
                auto base = assignedBase(*e);
                if (mod && !base.empty() && mod->types.count(base)) {
                    width = foldWidth(resolvedTypeWidth(mod->types[base]));
                }
            }
            if (width.empty()) {
                width = "64";
            }
            parts.push_back({width, emitted});
            if (width.empty() || !isNumber(width)) {
                numeric = false;
            }
            else {
                total += std::stoul(width);
            }
        }
        if (runtimeWidth) {
            // Keep producer reads at the call site: hiding a partial self-read
            // inside a member helper would bind it to its own comb getter.
            // The initializer list also preserves operand evaluation order.
            const auto name = "__hdlcpp_concat_" + std::to_string(parts.size());
            std::string arguments;
            for (const auto& part : parts) {
                if (!arguments.empty()) arguments += ", ";
                arguments += "(uint64_t)(" + part.second + "), (uint64_t)(" + part.first + ")";
            }
            mod->helperDefinitions[name] = "    static logic<64> " + name +
                "(const std::array<uint64_t, " + std::to_string(parts.size() * 2) + ">& parts)\n    {\n"
                "        uint64_t __cpphdl_cat_value = 0;\n"
                "        for (unsigned part = 0; part < " + std::to_string(parts.size() * 2) + "; part += 2) {\n"
                "            uint64_t __cpphdl_cat_part_value = parts[part];\n"
                "            uint64_t __cpphdl_cat_part_width = parts[part + 1];\n"
                "            if (__cpphdl_cat_part_width >= 64) {\n"
                "                __cpphdl_cat_value = __cpphdl_cat_part_value;\n"
                "            } else if (__cpphdl_cat_part_width != 0) {\n"
                "                __cpphdl_cat_value = (__cpphdl_cat_value << __cpphdl_cat_part_width) | (__cpphdl_cat_part_value & ((1ull << __cpphdl_cat_part_width) - 1ull));\n"
                "            }\n        }\n        return logic<64>(__cpphdl_cat_value);\n    }\n";
            return name + "({" + arguments + "})";
        }
        std::string args;
        for (auto& p : parts) {
            if (!args.empty()) {
                args += ", ";
            }
            args += "logic<" + p.first + ">(" + p.second + ")";
        }
        return "cat{" + args + "}";
    }

    std::string emitNumericReplication(const MultipleConcatenationExpressionSyntax& m)
    {
        auto count = emitUntypedNumericExpr(*m.expression);
        const ExpressionSyntax* item = m.concatenation.get();
        if (m.concatenation->kind == SyntaxKind::ConcatenationExpression) {
            auto& c = m.concatenation->as<ConcatenationExpressionSyntax>();
            if (c.expressions.size() == 1) {
                item = c.expressions[0];
            }
        }

        auto width = foldWidth(exprWidth(*item));
        if (width.empty()) {
            width = exprWidth(*item);
        }
        uint64_t value = 0;
        auto parseLiteral = [&](std::string text) -> bool {
            text = trim(std::move(text));
            text.erase(std::remove(text.begin(), text.end(), '_'), text.end());
            auto quote = text.find('\'');
            if (quote != std::string::npos) {
                if (quote > 0 && isNumber(text.substr(0, quote))) {
                    width = text.substr(0, quote);
                }
                auto digits = text.substr(quote + 1);
                if (!digits.empty() && (digits[0] == 's' || digits[0] == 'S')) {
                    digits.erase(digits.begin());
                }
                int base = 10;
                if (!digits.empty()) {
                    char b = digits[0];
                    if (b == 'b' || b == 'B') {
                        base = 2;
                        digits.erase(digits.begin());
                    }
                    else if (b == 'h' || b == 'H') {
                        base = 16;
                        digits.erase(digits.begin());
                    }
                    else if (b == 'o' || b == 'O') {
                        base = 8;
                        digits.erase(digits.begin());
                    }
                    else if (b == 'd' || b == 'D') {
                        base = 10;
                        digits.erase(digits.begin());
                    }
                }
                if (digits.empty()) {
                    return false;
                }
                uint64_t parsed = 0;
                for (char ch : digits) {
                    unsigned digit = 0;
                    if (ch >= '0' && ch <= '9') digit = unsigned(ch - '0');
                    else if (ch >= 'a' && ch <= 'f') digit = unsigned(ch - 'a' + 10);
                    else if (ch >= 'A' && ch <= 'F') digit = unsigned(ch - 'A' + 10);
                    else return false;
                    if (digit >= unsigned(base)) {
                        return false;
                    }
                    parsed = parsed * unsigned(base) + digit;
                }
                value = parsed;
                return true;
            }
            return parseCppIntegralLiteral(text, value);
        };

        if (!parseLiteral(item->toString()) || width.empty()) {
            return "";
        }
        auto maskForWidth = [](const std::string& w) {
            return "(((uint64_t)(" + w + ") >= 64) ? ~0ull : ((1ull << (uint64_t)(" + w + ")) - 1ull))";
        };
        if (value == 0) {
            return "0ull";
        }
        auto valueText = std::to_string(value) + "ull";
        if (width == "1" && (value & 1ull) == 1ull) {
            return maskForWidth(count);
        }
        // Keep replication typed and constexpr. An integer-returning lambda
        // loses its bit width inside a wider concatenation and defeats lowering.
        return "(uint64_t)(cpphdl::repeat<(std::size_t)(" + count + "), (std::size_t)(" +
            width + ")>(logic<" + width + ">(" + valueText + ")))";
    }

    std::string emitNumericConcat(const ConcatenationExpressionSyntax& c)
    {
        std::vector<std::pair<std::string, std::string>> parts;
        bool numericWidths = true;
        size_t total = 0;
        for (auto e : c.expressions) {
            auto rawWidth = exprWidth(*e);
            auto width = foldWidth(rawWidth);
            if (width.empty() && !rawWidth.empty()) {
                width = rawWidth;
            }
            if (width == "0") {
                continue;
            }
            if (e->kind == SyntaxKind::InvocationExpression) {
                auto& invocation = e->as<InvocationExpressionSyntax>();
                auto callee = trim(exprText(invocation.left->toString()));
                auto knownLocally = mod && (mod->functionReturnTypes.count(callee) ||
                    (callee.find("::") != std::string::npos &&
                     mod->functionReturnTypes.count(callee.substr(callee.rfind("::") + 2))));
                if (callee.rfind("$", 0) != 0 && !knownLocally &&
                    knownFunctionReturnWidth(callee).empty()) {
                    width = "cpphdl::type_width<std::remove_cvref_t<decltype(" + emitExpr(*e) + ")>>()";
                }
            }
            if (auto rangeWidth = rangeSelectOperandWidth(*e); !rangeWidth.empty()) {
                width = rangeWidth;
            }
            auto emitted = emitConcatOperand(*e, width, textMentionsRuntimeIndex(width));
            if (!width.empty() && width.find("type_width<") != std::string::npos) {
                emitted = "cpphdl::pack_value<" + width + ">(" + emitExpr(*e) + ")";
            }
            auto bitsWidth = emittedBitsCallWidth(emitted);
            if (!bitsWidth.empty() && emitted.find("cat{") == std::string::npos) {
                width = bitsWidth;
            }
            if (emittedOneBitValueExpr(emitted)) {
                width = "1";
            }
            auto castWidth = emittedConcatOperandCastWidth(emitted);
            if (!castWidth.empty() && emitted.find("cat{") == std::string::npos &&
                (width.empty() ||
                 (width == "1" && !isBitSelectOperand(*e) && !emittedOneBitValueExpr(emitted)) ||
                 emitted.find("__cpphdl_slice_out") != std::string::npos)) {
                width = castWidth;
            }
            if (width.empty()) {
                width = "64";
            }
            parts.push_back({width, emitted});
            if (!isNumber(width)) {
                numericWidths = false;
            }
            else {
                total += std::stoul(width);
            }
        }
        std::string args;
        for (const auto& part : parts) {
            if (!args.empty()) {
                args += ", ";
            }
            args += "logic<" + part.first + ">(" + part.second + ")";
        }
        return "cat{" + args + "}";
    }

    std::string emitCaseLabelExpr(const ExpressionSyntax& expr)
    {
        if (expr.kind == SyntaxKind::ConcatenationExpression) {
            auto& c = expr.as<ConcatenationExpressionSyntax>();
            uint64_t value = 0;
            size_t total = 0;
            for (auto e : c.expressions) {
                auto width = foldWidth(exprWidth(*e));
                if (!isNumber(width)) {
                    return emitNumericExpr(expr);
                }
                auto w = std::stoul(width);
                if (w == 0 || w >= 64 || total + w >= 64) {
                    return emitNumericExpr(expr);
                }
                uint64_t part = 0;
                if (!parseCppIntegralLiteral(exprText(e->toString()), part)) {
                    return emitNumericExpr(expr);
                }
                value = (value << w) | (part & ((1ull << w) - 1ull));
                total += w;
            }
            return std::to_string(value) + "ull";
        }
        return emitNumericExpr(expr);
    }

    std::optional<SVInt> wildcardCaseValue(const ExpressionSyntax& expr)
    {
        // Read the original tokens: exprText deliberately maps ordinary X/Z
        // values to zero, which would destroy wildcard positions in case labels.
        if (expr.kind == SyntaxKind::IntegerVectorExpression) {
            const auto& literal = expr.as<IntegerVectorExpressionSyntax>();
            auto size = std::string(literal.size.rawText());
            if (size.empty()) size = "32";
            return SVInt::fromString(size + std::string(literal.base.rawText()) + std::string(literal.value.rawText()));
        }
        if (expr.kind == SyntaxKind::IntegerLiteralExpression)
            return SVInt::fromString(expr.as<LiteralExpressionSyntax>().literal.rawText());
        if (expr.kind == SyntaxKind::UnbasedUnsizedLiteralExpression) {
            auto text = expr.as<LiteralExpressionSyntax>().literal.rawText();
            char digit = std::tolower(static_cast<unsigned char>(text.back()));
            auto value = SVInt::fromString(std::string("1'b") + digit);
            value.setSigned(true); // Unbased literals fill the case context.
            return value;
        }
        if (expr.kind == SyntaxKind::ParenthesizedExpression)
            return wildcardCaseValue(*expr.as<ParenthesizedExpressionSyntax>().expression);
        if (expr.kind == SyntaxKind::ConcatenationExpression) {
            std::vector<SVInt> values;
            for (auto child : expr.as<ConcatenationExpressionSyntax>().expressions) {
                auto value = wildcardCaseValue(*child);
                if (!value) return {};
                values.push_back(std::move(*value));
            }
            return SVInt::concat(values);
        }
        if (expr.kind == SyntaxKind::MultipleConcatenationExpression) {
            const auto& repeated = expr.as<MultipleConcatenationExpressionSyntax>();
            auto value = wildcardCaseValue(*repeated.concatenation);
            auto count = wildcardCaseValue(*repeated.expression);
            if (value && count && !count->hasUnknown()) return value->replicate(*count);
        }
        return {};
    }

    std::string caseBitConstant(const std::string& bits)
    {
        std::string result;
        for (size_t end = bits.size(); end;) {
            auto count = std::min<size_t>(64, end);
            auto begin = end - count;
            uint64_t word = 0;
            for (size_t i = 0; i < count; ++i) if (bits[begin + i] == '1') word |= uint64_t(1) << i;
            if (!result.empty()) result += ", ";
            result += "logic<" + std::to_string(count) + ">(" + std::to_string(word) + "ull)";
            end = begin;
        }
        return bits.size() <= 64 ? result : "cat{" + result + "}";
    }

    struct WildcardCaseMask {
        std::string value, ignored;
        bool impossible = false;
    };

    WildcardCaseMask wildcardCaseMask(const ExpressionSyntax& expr, bool casex)
    {
        if (auto value = wildcardCaseValue(expr)) {
            std::string bits, ignored;
            bool impossible = false;
            for (unsigned i = 0; i < value->getBitWidth(); ++i) {
                auto bit = (*value)[int32_t(i)];
                bits += bit.value == 1 ? '1' : '0';
                ignored += bit.value == logic_t::Z_VALUE || (casex && bit.value == logic_t::X_VALUE) ? '1' : '0';
                impossible |= bit.value == logic_t::X_VALUE && !casex;
            }
            return {caseBitConstant(bits), caseBitConstant(ignored), impossible};
        }
        if (expr.kind == SyntaxKind::ParenthesizedExpression)
            return wildcardCaseMask(*expr.as<ParenthesizedExpressionSyntax>().expression, casex);
        if (expr.kind == SyntaxKind::ConcatenationExpression) {
            WildcardCaseMask result{"cat{", "cat{"};
            bool first = true;
            for (auto child : expr.as<ConcatenationExpressionSyntax>().expressions) {
                auto part = wildcardCaseMask(*child, casex);
                auto width = foldWidth(exprWidth(*child));
                if (width.empty()) throw std::runtime_error("unknown wildcard concatenation operand width");
                if (!first) { result.value += ", "; result.ignored += ", "; }
                result.value += "logic<" + width + ">(" + part.value + ")";
                result.ignored += "logic<" + width + ">(" + part.ignored + ")";
                result.impossible |= part.impossible;
                first = false;
            }
            result.value += "}"; result.ignored += "}";
            return result;
        }
        if (expr.kind == SyntaxKind::MultipleConcatenationExpression) {
            const auto& repeated = expr.as<MultipleConcatenationExpressionSyntax>();
            auto part = wildcardCaseMask(*repeated.concatenation, casex);
            auto repeat = "cpphdl::repeat<" + emitNumericExpr(*repeated.expression) + ">(";
            return {repeat + part.value + ")", repeat + part.ignored + ")", part.impossible};
        }
        // Keep parameters as C++ expressions, so template overrides still select
        // the right pattern. Only literal positions contribute wildcard bits.
        auto text = expr.toString();
        static const std::regex wildcardLiteral("'[sS]?[bBoOhHdD][0-9a-fA-F_xXzZ?]*[xXzZ?]|'[xXzZ?]");
        if (std::regex_search(text, wildcardLiteral))
            throw std::runtime_error("unsupported wildcard case label: " + text);
        auto width = foldWidth(exprWidth(expr));
        if (width.empty()) throw std::runtime_error("unknown wildcard case operand width");
        return {"logic<" + width + ">(" + emitExpr(expr) + ")", "logic<" + width + ">(0)"};
    }

    void emitWildcardCase(const CaseStatementSyntax& cases, std::vector<std::string>& out, bool comb, int indent)
    {
        const auto selectorWidth = foldWidth(exprWidth(*cases.expr));
        if (selectorWidth.empty()) throw std::runtime_error("unknown wildcard case selector width");
        unsigned knownWidth = isNumber(selectorWidth) ? std::stoul(selectorWidth) : 0;
        const bool casex = tok(cases.caseKeyword) == "casex";
        auto unbased = [](const ExpressionSyntax* expr) {
            while (expr->kind == SyntaxKind::ParenthesizedExpression)
                expr = expr->as<ParenthesizedExpressionSyntax>().expression;
            return expr->kind == SyntaxKind::UnbasedUnsizedLiteralExpression;
        };
        // All case operands share one comparison width. For example, an '1
        // label fills eight bits if any other label is eight bits, even when
        // the selector is only four bits. It must not then match 4'b1111.
        std::set<std::string> widths{selectorWidth};
        for (auto item : cases.items) if (item->kind == SyntaxKind::StandardCaseItem)
            for (auto label : item->as<StandardCaseItemSyntax>().expressions) {
                if (unbased(label)) continue;
                auto value = wildcardCaseValue(*label);
                auto width = value ? std::to_string(value->getBitWidth()) : foldWidth(exprWidth(*label));
                if (width.empty()) throw std::runtime_error("unknown wildcard case label width");
                widths.insert(width);
            }
        unsigned knownCaseWidth = 0;
        bool numericWidths = true;
        std::string contextWidth = "std::max<uint64_t>({";
        for (const auto& width : widths) {
            contextWidth += "(" + width + "),";
            if (isNumber(width)) knownCaseWidth = std::max(knownCaseWidth, unsigned(std::stoul(width)));
            else numericWidths = false;
        }
        contextWidth += "})";
        if (numericWidths) contextWidth = std::to_string(knownCaseWidth);
        else knownCaseWidth = 0;
        // Subtract each literal's matching cube from the uncovered input space.
        // Only proven exhaustive chains get a terminal else; incomplete cases
        // retain their original hold/default behavior. Bound proof work rather
        // than enumerating 2^width possible values.
        std::vector<std::string> uncovered;
        bool proving = knownWidth > 0 && knownWidth <= 4096;
        if (proving) uncovered.emplace_back(knownWidth, '?');
        auto cover = [&](const std::string& pattern) {
            if (!proving) return;
            for (size_t i = knownWidth; i < pattern.size(); ++i) if (pattern[i] == '1') return;
            auto projected = pattern.substr(0, knownWidth);
            projected.resize(knownWidth, '0');
            std::vector<std::string> remaining;
            for (auto cube : uncovered) {
                bool disjoint = false;
                for (unsigned i = 0; i < knownWidth; ++i)
                    disjoint |= cube[i] != '?' && projected[i] != '?' && cube[i] != projected[i];
                if (disjoint) remaining.push_back(std::move(cube));
                else for (unsigned i = 0; i < knownWidth; ++i) if (cube[i] == '?' && projected[i] != '?') {
                    auto outside = cube;
                    outside[i] = projected[i] == '0' ? '1' : '0';
                    remaining.push_back(std::move(outside));
                    cube[i] = projected[i];
                }
                if (remaining.size() > 4096) { proving = false; uncovered.clear(); return; }
            }
            uncovered = std::move(remaining);
        };
        const auto selector = emitExpr(*cases.expr);
        const auto pre = std::string(indent * 4, ' ');
        const DefaultCaseItemSyntax* fallback = nullptr;
        bool emitted = false, complete = false;
        for (auto item : cases.items) {
            if (item->kind == SyntaxKind::DefaultCaseItem) {
                fallback = &item->as<DefaultCaseItemSyntax>();
                continue;
            }
            if (item->kind != SyntaxKind::StandardCaseItem) continue;
            const auto& clause = item->as<StandardCaseItemSyntax>();
            std::string condition;
            for (auto label : clause.expressions) {
                if (!condition.empty()) condition += " || ";
                auto value = wildcardCaseValue(*label);
                if (!value) {
                    auto masked = wildcardCaseMask(*label, casex);
                    condition += masked.impossible ? "false" : "((logic<" + contextWidth + ">(" + selector +
                        ") & ~logic<" + contextWidth + ">(" + masked.ignored + ")) == logic<" + contextWidth + ">(" + masked.value + "))";
                    continue;
                }
                if (unbased(label)) {
                    if (!knownCaseWidth) throw std::runtime_error("unbased wildcard case label requires a known comparison width");
                    *value = value->resize(knownCaseWidth);
                }
                std::string pattern, wild, bits;
                bool impossible = false;
                for (unsigned i = 0; i < value->getBitWidth(); ++i) {
                    auto bit = (*value)[int32_t(i)];
                    bool ignored = bit.value == logic_t::Z_VALUE || (casex && bit.value == logic_t::X_VALUE);
                    impossible |= bit.value == logic_t::X_VALUE && !casex;
                    pattern += ignored ? '?' : bit.value == 1 ? '1' : '0';
                    wild += ignored ? '1' : '0';
                    bits += bit.value == 1 ? '1' : '0';
                }
                if (impossible) { condition += "false"; continue; }
                cover(pattern);
                condition += "((logic<" + contextWidth + ">(" + selector + ") & ~logic<" + contextWidth + ">(" +
                    caseBitConstant(wild) + ")) == logic<" + contextWidth + ">(" + caseBitConstant(bits) + "))";
            }
            complete = proving && uncovered.empty();
            out.push_back(pre + (complete ? std::string(emitted ? "else {" : "{") :
                std::string(emitted ? "else if (" : "if (") + (condition.empty() ? "false" : condition) + ") {"));
            emitCaseClause(*clause.clause, out, comb, indent + 1);
            out.push_back(pre + "}");
            emitted = true;
            if (complete) break;
        }
        if (fallback && !complete) {
            out.push_back(pre + std::string(emitted ? "else {" : "{"));
            emitCaseClause(*fallback->clause, out, comb, indent + 1);
            out.push_back(pre + "}");
        }
    }

    bool isNativeCaseLabelExpr(const ExpressionSyntax& expr)
    {
        if (expr.kind == SyntaxKind::IntegerLiteralExpression ||
            expr.kind == SyntaxKind::IntegerVectorExpression ||
            expr.kind == SyntaxKind::UnbasedUnsizedLiteralExpression) {
            return true;
        }
        uint64_t literal = 0;
        if (parseCppIntegralLiteral(exprText(expr.toString()), literal)) {
            return true;
        }
        if (expr.kind == SyntaxKind::ParenthesizedExpression) {
            return isNativeCaseLabelExpr(*expr.as<ParenthesizedExpressionSyntax>().expression);
        }
        if (expr.kind == SyntaxKind::IdentifierName) {
            auto name = tok(expr.as<IdentifierNameSyntax>().identifier);
            if (mod && (mod->valueNames.count(name) || !constantType(name).empty())) {
                return true;
            }
            if (isValueTemplateParamName(name)) {
                return true;
            }
            return qualifyImportedValueName(name) != name;
        }
        if (expr.kind == SyntaxKind::ScopedName) {
            auto& scoped = expr.as<ScopedNameSyntax>();
            return tok(scoped.separator) == "::" && !pathType(expr.toString()).empty();
        }
        if (expr.kind == SyntaxKind::ConcatenationExpression) {
            for (auto item : expr.as<ConcatenationExpressionSyntax>().expressions) {
                if (!isNativeCaseLabelExpr(*item)) {
                    return false;
                }
            }
            return true;
        }
        if (expr.kind == SyntaxKind::MultipleConcatenationExpression) {
            auto& repeated = expr.as<MultipleConcatenationExpressionSyntax>();
            return isNativeCaseLabelExpr(*repeated.expression) &&
                   isNativeCaseLabelExpr(*repeated.concatenation);
        }
        if (BinaryExpressionSyntax::isKind(expr.kind)) {
            auto& binary = expr.as<BinaryExpressionSyntax>();
            return isNativeCaseLabelExpr(*binary.left) &&
                   isNativeCaseLabelExpr(*binary.right);
        }
        if (PrefixUnaryExpressionSyntax::isKind(expr.kind)) {
            return isNativeCaseLabelExpr(*expr.as<PrefixUnaryExpressionSyntax>().operand);
        }
        return false;
    }

    bool statementCallsWork(const StatementSyntax& st)
    {
        if (st.kind == SyntaxKind::TimingControlStatement) {
            return statementCallsWork(*st.as<TimingControlStatementSyntax>().statement);
        }
        if (st.kind == SyntaxKind::SequentialBlockStatement || st.kind == SyntaxKind::ParallelBlockStatement) {
            for (auto item : st.as<BlockStatementSyntax>().items) {
                if (StatementSyntax::isKind(item->kind) && statementCallsWork(item->as<StatementSyntax>())) {
                    return true;
                }
            }
        }
        if (st.kind == SyntaxKind::ExpressionStatement) {
            auto& e = st.as<ExpressionStatementSyntax>();
            return exprText(e.expr->toString()).rfind("_work(", 0) == 0;
        }
        return false;
    }

    void collectLoopVars(const SyntaxNode& node)
    {
        if (node.kind == SyntaxKind::ForLoopStatement) {
            auto& f = node.as<ForLoopStatementSyntax>();
            for (auto init : f.initializers) {
                if (init->kind == SyntaxKind::ForVariableDeclaration) {
                    loopVars.insert(tok(init->as<ForVariableDeclarationSyntax>().declarator->name));
                }
                else if (ExpressionSyntax::isKind(init->kind)) {
                    auto& e = init->as<ExpressionSyntax>();
                    if (BinaryExpressionSyntax::isKind(e.kind)) {
                        loopVars.insert(assignedBase(*e.as<BinaryExpressionSyntax>().left));
                    }
                    else {
                        loopVars.insert(assignedBase(e));
                    }
                }
            }
            for (auto step : f.steps) {
                if (BinaryExpressionSyntax::isKind(step->kind)) {
                    loopVars.insert(assignedBase(*step->as<BinaryExpressionSyntax>().left));
                }
                else if (PostfixUnaryExpressionSyntax::isKind(step->kind)) {
                    loopVars.insert(assignedBase(*step->as<PostfixUnaryExpressionSyntax>().operand));
                }
                else if (PrefixUnaryExpressionSyntax::isKind(step->kind)) {
                    loopVars.insert(assignedBase(*step->as<PrefixUnaryExpressionSyntax>().operand));
                }
                else {
                    loopVars.insert(assignedBase(*step));
                }
            }
            collectLoopVars(*f.statement);
        }
        else if (node.kind == SyntaxKind::TimingControlStatement) {
            collectLoopVars(*node.as<TimingControlStatementSyntax>().statement);
        }
        else if (node.kind == SyntaxKind::ConditionalStatement) {
            auto& c = node.as<ConditionalStatementSyntax>();
            collectLoopVars(*c.statement);
            if (c.elseClause) {
                collectLoopVars(*c.elseClause->clause);
            }
        }
        else if (node.kind == SyntaxKind::SequentialBlockStatement || node.kind == SyntaxKind::ParallelBlockStatement) {
            for (auto item : node.as<BlockStatementSyntax>().items) {
                collectLoopVars(*item);
            }
        }
    }

    void emitNode(const SyntaxNode& node, std::vector<std::string>& out, bool comb, int indent)
    {
        if (StatementSyntax::isKind(node.kind)) {
            emitStatement(node.as<StatementSyntax>(), out, comb, indent);
        }
        else if (node.kind == SyntaxKind::DataDeclaration) {
            emitDataDeclaration(node.as<DataDeclarationSyntax>(), out, indent);
        }
        else if (node.kind == SyntaxKind::ParameterDeclarationStatement) {
            emitParameterDeclarationStatement(node.as<ParameterDeclarationStatementSyntax>(), out, indent);
        }
    }

    void emitStatement(const StatementSyntax& st, std::vector<std::string>& out, bool comb, int indent)
    {
        auto pre = std::string(indent * 4, ' ');
        if (st.kind == SyntaxKind::TimingControlStatement) {
            emitStatement(*st.as<TimingControlStatementSyntax>().statement, out, comb, indent);
        }
        else if (st.kind == SyntaxKind::SequentialBlockStatement || st.kind == SyntaxKind::ParallelBlockStatement) {
            auto& block = st.as<BlockStatementSyntax>();
            if (blockNeedsScope(block)) {
                out.push_back(pre + "{");
                for (auto item : block.items) {
                    emitNode(*item, out, comb, indent + 1);
                }
                out.push_back(pre + "}");
            }
            else {
                for (auto item : block.items) {
                    emitNode(*item, out, comb, indent);
                }
            }
        }
        else if (st.kind == SyntaxKind::ConditionalStatement) {
            auto& c = st.as<ConditionalStatementSyntax>();
            out.push_back(pre + "if (" + repairMalformedEquality(emitPredicate(*c.predicate)) + ") {");
            emitStatementBody(*c.statement, out, comb, indent + 1);
            out.push_back(pre + "}");
            if (c.elseClause) {
                out.push_back(pre + "else {");
                if (StatementSyntax::isKind(c.elseClause->clause->kind)) {
                    emitStatementBody(c.elseClause->clause->as<StatementSyntax>(), out, comb, indent + 1);
                }
                out.push_back(pre + "}");
            }
        }
        else if (st.kind == SyntaxKind::ForLoopStatement) {
            auto& f = st.as<ForLoopStatementSyntax>();
            auto savedLoopVars = loopVars;
            for (auto init : f.initializers) {
                if (init->kind == SyntaxKind::ForVariableDeclaration) {
                    loopVars.insert(tok(init->as<ForVariableDeclarationSyntax>().declarator->name));
                }
                else if (ExpressionSyntax::isKind(init->kind)) {
                    auto& e = init->as<ExpressionSyntax>();
                    if (BinaryExpressionSyntax::isKind(e.kind)) {
                        auto name = assignedBase(*e.as<BinaryExpressionSyntax>().left);
                        if (!name.empty()) {
                            loopVars.insert(name);
                        }
                    }
                    else {
                        auto name = assignedBase(e);
                        if (!name.empty()) {
                            loopVars.insert(name);
                        }
                    }
                }
            }
            for (auto step : f.steps) {
                std::string name;
                if (BinaryExpressionSyntax::isKind(step->kind)) {
                    name = assignedBase(*step->as<BinaryExpressionSyntax>().left);
                }
                else if (PostfixUnaryExpressionSyntax::isKind(step->kind)) {
                    name = assignedBase(*step->as<PostfixUnaryExpressionSyntax>().operand);
                }
                else if (PrefixUnaryExpressionSyntax::isKind(step->kind)) {
                    name = assignedBase(*step->as<PrefixUnaryExpressionSyntax>().operand);
                }
                else {
                    name = assignedBase(*step);
                }
                if (!name.empty()) {
                    loopVars.insert(name);
                }
            }
            auto initText = emitForInit(f);
            auto stopText = f.stopExpr ? emitExpr(*f.stopExpr) : std::string();
            auto stepText = emitForStepList(f.steps);
            std::string decrementLoopVar;
            if (f.steps.size() == 1) {
                auto* step = f.steps[0];
                if (PostfixUnaryExpressionSyntax::isKind(step->kind) &&
                    tok(step->as<PostfixUnaryExpressionSyntax>().operatorToken) == "--") {
                    decrementLoopVar = emitLValue(*step->as<PostfixUnaryExpressionSyntax>().operand);
                }
                else if (PrefixUnaryExpressionSyntax::isKind(step->kind) &&
                         tok(step->as<PrefixUnaryExpressionSyntax>().operatorToken) == "--") {
                    decrementLoopVar = emitLValue(*step->as<PrefixUnaryExpressionSyntax>().operand);
                }
            }
            if (!decrementLoopVar.empty() && stopText.find(">=") != std::string::npos) {
                out.push_back(pre + "for (" + initText + ";;) {");
                out.push_back(pre + "    if (!(" + stopText + ")) break;");
                emitStatementBody(*f.statement, out, comb, indent + 1);
                out.push_back(pre + "    if ((uint64_t)(" + decrementLoopVar + ") == 0) break;");
                out.push_back(pre + "    " + stepText + ";");
                out.push_back(pre + "}");
            }
            else {
                out.push_back(pre + "for (" + initText + ";" + stopText + ";" + stepText + ") {");
                emitStatementBody(*f.statement, out, comb, indent + 1);
                out.push_back(pre + "}");
            }
            loopVars = savedLoopVars;
        }
        else if (st.kind == SyntaxKind::CaseStatement) {
            auto& c = st.as<CaseStatementSyntax>();
            if (tok(c.caseKeyword) == "casez" || tok(c.caseKeyword) == "casex") {
                emitWildcardCase(c, out, comb, indent);
                return;
            }
            if (tok(c.matchesOrInside) == "inside") {
                bool emittedAny = false;
                for (auto item : c.items) {
                    if (item->kind == SyntaxKind::StandardCaseItem) {
                        auto& sci = item->as<StandardCaseItemSyntax>();
                        std::string cond;
                        for (auto expr : sci.expressions) {
                            if (!cond.empty()) {
                                cond += " || ";
                            }
                            cond += emitInsideMember(emitNumericExpr(*c.expr), *expr);
                        }
                        out.push_back(pre + std::string(emittedAny ? "else if (" : "if (") + (cond.empty() ? "false" : cond) + ") {");
                        emitCaseClause(*sci.clause, out, comb, indent + 1);
                        out.push_back(pre + "}");
                        emittedAny = true;
                    }
                    else if (item->kind == SyntaxKind::DefaultCaseItem) {
                        auto& dci = item->as<DefaultCaseItemSyntax>();
                        out.push_back(pre + std::string(emittedAny ? "else " : "") + "{");
                        emitCaseClause(*dci.clause, out, comb, indent + 1);
                        out.push_back(pre + "}");
                        emittedAny = true;
                    }
                }
                return;
            }
            auto switchExpr = emitExpr(*c.expr);
            auto switchWidth = foldWidth(exprWidth(*c.expr));
            bool nativeSwitch = tok(c.caseKeyword) == "case" &&
                                isNumber(switchWidth) &&
                                std::stoul(switchWidth) > 0 &&
                                std::stoul(switchWidth) <= 64;
            std::unordered_set<std::string> nativeLabels;
            if (nativeSwitch) {
                for (auto item : c.items) {
                    if (item->kind != SyntaxKind::StandardCaseItem) {
                        continue;
                    }
                    for (auto expr : item->as<StandardCaseItemSyntax>().expressions) {
                        auto source = exprText(expr->toString());
                        std::transform(source.begin(), source.end(), source.begin(),
                                       [](unsigned char ch) {
                                           return static_cast<char>(std::tolower(ch));
                                       });
                        const auto label = emitCaseLabelExpr(*expr);
                        if (source.find("'x") != std::string::npos ||
                            source.find("'z") != std::string::npos ||
                            source.find('?') != std::string::npos ||
                            !isNativeCaseLabelExpr(*expr) ||
                            !nativeLabels.insert(label).second) {
                            nativeSwitch = false;
                            break;
                        }
                    }
                    if (!nativeSwitch) {
                        break;
                    }
                }
            }
            if (isNumber(switchWidth)) {
                auto width = std::stoul(switchWidth);
                if (width > 0 && width < 64) {
                    switchExpr = "(((uint64_t)(" + switchExpr + ")) & ((1ull << " + switchWidth + ") - 1ull))";
                }
                else {
                    switchExpr = "((uint64_t)(" + switchExpr + "))";
                }
            }
            else {
                switchExpr = "((uint64_t)(" + switchExpr + "))";
            }
            bool emittedCase = false;
            const DefaultCaseItemSyntax* defaultCase = nullptr;
            if (nativeSwitch) {
                // Plain two-state cases map directly to C++ integral dispatch.
                // This evaluates the selector once and lets the compiler choose
                // a jump table or decision tree instead of a forced linear chain.
                out.push_back(pre + "switch (" + switchExpr + ") {");
                for (auto item : c.items) {
                    if (item->kind == SyntaxKind::StandardCaseItem) {
                        auto& sci = item->as<StandardCaseItemSyntax>();
                        std::string labels = pre;
                        for (auto expr : sci.expressions) {
                            labels += "case static_cast<uint64_t>(" +
                                      emitCaseLabelExpr(*expr) + "): ";
                        }
                        out.push_back(labels + "{");
                        emitCaseClause(*sci.clause, out, comb, indent + 1);
                        out.push_back(pre + "    break;");
                        out.push_back(pre + "}");
                    }
                    else if (item->kind == SyntaxKind::DefaultCaseItem) {
                        auto& dci = item->as<DefaultCaseItemSyntax>();
                        out.push_back(pre + "default: {");
                        emitCaseClause(*dci.clause, out, comb, indent + 1);
                        out.push_back(pre + "    break;");
                        out.push_back(pre + "}");
                    }
                }
                out.push_back(pre + "}");
                return;
            }
            for (auto item : c.items) {
                if (item->kind == SyntaxKind::StandardCaseItem) {
                    auto& sci = item->as<StandardCaseItemSyntax>();
                    std::string cond;
                    for (auto expr : sci.expressions) {
                        if (!cond.empty()) {
                            cond += " || ";
                        }
                        cond += "(" + switchExpr + ") == (" + emitCaseLabelExpr(*expr) + ")";
                    }
                    out.push_back(pre + std::string(emittedCase ? "else if (" : "if (") + (cond.empty() ? "false" : cond) + ") {");
                    emitCaseClause(*sci.clause, out, comb, indent + 1);
                    out.push_back(pre + "}");
                    emittedCase = true;
                }
                else if (item->kind == SyntaxKind::DefaultCaseItem) {
                    defaultCase = &item->as<DefaultCaseItemSyntax>();
                }
            }
            if (defaultCase) {
                out.push_back(pre + std::string(emittedCase ? "else " : "") + "{");
                emitCaseClause(*defaultCase->clause, out, comb, indent + 1);
                out.push_back(pre + "}");
            }
        }
        else if (st.kind == SyntaxKind::ExpressionStatement) {
            auto& e = st.as<ExpressionStatementSyntax>();
            if (e.expr->kind == SyntaxKind::InvocationExpression &&
                e.expr->as<InvocationExpressionSyntax>().left->kind == SyntaxKind::SystemName) {
                out.push_back(pre + "// " + exprText(e.expr->toString()) + ";");
            }
            else {
                auto statement = emitStatementExpr(*e.expr, comb);
                if (statement.rfind("{\n", 0) == 0) {
                    std::istringstream lines(statement);
                    std::string line;
                    while (std::getline(lines, line)) {
                        out.push_back(pre + line);
                    }
                }
                else {
                    out.push_back(pre + statement + ";");
                }
            }
        }
        else if (st.kind == SyntaxKind::ReturnStatement) {
            auto& ret = st.as<ReturnStatementSyntax>();
            out.push_back(pre + std::string("return") + (ret.returnValue ? " " + emitExpr(*ret.returnValue) : "") + ";");
        }
        else if (st.kind == SyntaxKind::JumpStatement) {
            out.push_back(pre + tok(st.as<JumpStatementSyntax>().breakOrContinue) + ";");
        }
    }

    void emitCaseClause(const SyntaxNode& clause, std::vector<std::string>& out, bool comb, int indent)
    {
        if (StatementSyntax::isKind(clause.kind)) {
            emitStatementBody(clause.as<StatementSyntax>(), out, comb, indent);
        }
        else if (clause.kind == SyntaxKind::DataDeclaration) {
            emitDataDeclaration(clause.as<DataDeclarationSyntax>(), out, indent);
        }
    }

    bool blockNeedsScope(const BlockStatementSyntax& block)
    {
        for (auto item : block.items) {
            if (item->kind == SyntaxKind::DataDeclaration) {
                return true;
            }
            if (StatementSyntax::isKind(item->kind)) {
                auto& st = item->as<StatementSyntax>();
                if ((st.kind == SyntaxKind::SequentialBlockStatement || st.kind == SyntaxKind::ParallelBlockStatement) &&
                    blockNeedsScope(st.as<BlockStatementSyntax>())) {
                    return true;
                }
            }
        }
        return false;
    }

    void emitStatementBody(const StatementSyntax& st, std::vector<std::string>& out, bool comb, int indent)
    {
        if (st.kind == SyntaxKind::SequentialBlockStatement || st.kind == SyntaxKind::ParallelBlockStatement) {
            localTypeScopes.push_back({});
            for (auto item : st.as<BlockStatementSyntax>().items) {
                emitNode(*item, out, comb, indent);
            }
            localTypeScopes.pop_back();
        }
        else {
            emitStatement(st, out, comb, indent);
        }
    }

    void emitDataDeclaration(const DataDeclarationSyntax& node, std::vector<std::string>& out, int indent)
    {
        auto pre = std::string(indent * 4, ' ');
        for (auto d : node.declarators) {
            auto name = tok(d->name);
            auto type = loopVars.count(name) ? "unsigned" : typeText(*node.type);
            if (type == "bool") {
                type = "u1";
            }
            if (!localTypeScopes.empty()) {
                localTypeScopes.back()[name] = type;
            }
            auto line = pre + type + " " + name;
            if (d->initializer) {
                auto& init = *d->initializer;
                if (init.expr) {
                    auto rhs = emitTypedExpr(*init.expr, type);
                    auto ctype = constexprType(type);
                    if (type == "bool") {
                        rhs = "static_cast<bool>(" + rhs + ")";
                    }
                    else if (ctype == "unsigned" || ctype == "uint64_t") {
                        rhs = "static_cast<" + ctype + ">(" + emitNumericExpr(*init.expr, rhs) + ")";
                    }
                    else if (type.find("::") != std::string::npos && !foldWidth(exprWidth(*init.expr)).empty()) {
                        rhs = "static_cast<" + type + ">(" + emitNumericExpr(*init.expr, rhs) + ")";
                    }
                    line += " = " + rhs;
                }
                else {
                    auto s = init.toString();
                    s = trim(s);
                    if (!s.empty() && s.front() == '=') {
                        s.erase(s.begin());
                    }
                    s = trim(s);
                    auto rhs = translateExpr(s);
                    if (type == "bool") {
                        rhs = "static_cast<bool>(" + rhs + ")";
                    }
                    line += " = " + rhs;
                }
            }
            out.push_back(line + ";");
        }
    }

    void emitParameterDeclarationStatement(const ParameterDeclarationStatementSyntax& node, std::vector<std::string>& out, int indent)
    {
        if (node.parameter->kind != SyntaxKind::ParameterDeclaration) {
            return;
        }
        auto pre = std::string(indent * 4, ' ');
        auto& pd = node.parameter->as<ParameterDeclarationSyntax>();
        for (auto d : pd.declarators) {
            auto name = tok(d->name);
            auto type = constexprType(varType(*pd.type, *d));
            if (type == "bool") {
                type = "u1";
            }
            if (!localTypeScopes.empty()) {
                localTypeScopes.back()[name] = type;
            }
            auto line = pre + "static constexpr " + type + " " + name;
            if (d->initializer && d->initializer->expr) {
                auto init = emitUntypedNumericExpr(*d->initializer->expr);
                if (type == "bool") {
                    init = "static_cast<bool>(" + init + ")";
                }
                else if (type == "u1") {
                    init = "logic<1>(" + init + ")";
                }
                line += " = " + init;
            }
            else {
                line += " = " + type + "{}";
            }
            out.push_back(line + ";");
        }
    }

    std::string emitForInit(const ForLoopStatementSyntax& f)
    {
        std::string s;
        for (auto init : f.initializers) {
            if (!s.empty()) {
                s += ",";
            }
            if (init->kind == SyntaxKind::ForVariableDeclaration) {
                auto& d = init->as<ForVariableDeclarationSyntax>();
                auto name = tok(d.declarator->name);
                s += (d.type ? (loopVars.count(name) ? "unsigned" : typeText(*d.type)) : "auto") + " " + name;
                if (d.declarator->initializer) {
                    auto t = d.declarator->initializer->toString();
                    t = trim(t);
                    if (!t.empty() && t.front() == '=') {
                        t.erase(t.begin());
                    }
                    t = trim(t);
                    s += " = " + (loopVars.count(name) && d.declarator->initializer->expr
                        ? emitUntypedNumericExpr(*d.declarator->initializer->expr) : translateExpr(t));
                }
            }
            else if (ExpressionSyntax::isKind(init->kind)) {
                // Loop counters are native integral values. Use the same
                // numeric assignment lowering as the iteration expression,
                // including sized SV literals such as count = 32'd0.
                s += emitForStep(init->as<ExpressionSyntax>());
            }
            else {
                s += exprText(init->toString());
            }
        }
        return s;
    }

    template<typename T>
    std::string emitExprList(const T& list)
    {
        std::string s;
        for (auto e : list) {
            if (!s.empty()) {
                s += ",";
            }
            s += emitExpr(*e);
        }
        return s;
    }

    std::string emitForStep(const ExpressionSyntax& expr)
    {
        if (BinaryExpressionSyntax::isKind(expr.kind)) {
            auto& b = expr.as<BinaryExpressionSyntax>();
            auto base = assignedBase(*b.left);
            if (!base.empty() && loopVars.count(base) &&
                (isBlockingAssignmentKind(expr.kind) || isCompoundAssignmentKind(expr.kind))) {
                auto lhs = emitLValue(*b.left);
                auto op = isCompoundAssignmentKind(expr.kind) ? compoundOperatorForKind(expr.kind, tok(b.operatorToken)) : "=";
                if (op == "<<=" || op == ">>=") {
                    auto shiftOp = op == "<<=" ? "<<" : ">>";
                    return lhs + " = " + emitUntypedNumericExpr(*b.left) + " " + shiftOp + " (unsigned)(" + emitUntypedNumericExpr(*b.right) + ")";
                }
                if (op == "=") {
                    return lhs + " = " + emitUntypedNumericExpr(*b.right);
                }
                return lhs + " " + op + " " + emitUntypedNumericExpr(*b.right);
            }
        }
        if (PostfixUnaryExpressionSyntax::isKind(expr.kind)) {
            auto& u = expr.as<PostfixUnaryExpressionSyntax>();
            auto base = assignedBase(*u.operand);
            if (!base.empty() && loopVars.count(base)) {
                return emitLValue(*u.operand) + tok(u.operatorToken);
            }
        }
        if (PrefixUnaryExpressionSyntax::isKind(expr.kind)) {
            auto& u = expr.as<PrefixUnaryExpressionSyntax>();
            auto base = assignedBase(*u.operand);
            if (!base.empty() && loopVars.count(base)) {
                return tok(u.operatorToken) + emitLValue(*u.operand);
            }
        }
        return emitExpr(expr);
    }

    template<typename T>
    std::string emitForStepList(const T& list)
    {
        std::string s;
        for (auto e : list) {
            if (!s.empty()) {
                s += ",";
            }
            s += emitForStep(*e);
        }
        return s;
    }

    std::string emitArgument(const ArgumentSyntax& arg, bool numericArg = false, bool lvalueArg = false)
    {
        auto emitArgumentLValue = [&](const ExpressionSyntax& expr) {
            auto emitted = emitLValue(expr);
            if (sequentialProceduralDepth == 0 || !mod) {
                return emitted;
            }
            auto base = assignedBase(expr);
            auto type = mod->types.count(base) ? mod->types[base] : lookupLocalType(base);
            // Function, task, and DPI output arguments use blocking copy-out semantics.
            // Even in a clocked process they update the current object immediately;
            // only an explicit SystemVerilog nonblocking assignment targets _next.
            return emitted;
        };
        if (arg.kind == SyntaxKind::OrderedArgument) {
            auto& ordered = arg.as<OrderedArgumentSyntax>();
            if (ordered.expr && ExpressionSyntax::isKind(ordered.expr->kind)) {
                auto& expr = ordered.expr->as<ExpressionSyntax>();
                if (lvalueArg) {
                    return emitArgumentLValue(expr);
                }
                auto emitted = emitExpr(expr);
                return numericArg ? emitNumericExpr(expr, emitted) : emitted;
            }
            if (ordered.expr->kind == SyntaxKind::SimplePropertyExpr) {
                auto& prop = ordered.expr->as<SimplePropertyExprSyntax>();
                if (prop.expr->kind == SyntaxKind::SimpleSequenceExpr) {
                    auto& expr = *prop.expr->as<SimpleSequenceExprSyntax>().expr;
                    if (lvalueArg) {
                        return emitArgumentLValue(expr);
                    }
                    auto emitted = emitExpr(expr);
                    return numericArg ? emitNumericExpr(expr, emitted) : emitted;
                }
            }
            return cppExprText(ordered.expr->toString());
        }
        return cppExprText(arg.toString());
    }

    std::string emitArgumentList(const ArgumentListSyntax& args, bool numericArgs = false, const std::string& callee = "")
    {
        std::string s = "(";
        size_t index = 0;
        auto directions = functionArgumentDirections(callee);
        for (auto arg : args.parameters) {
            if (s.size() > 1) {
                s += ", ";
            }
            const bool lvalueArg = directions && index < directions->size() &&
                ((*directions)[index] == "output" || (*directions)[index] == "inout" ||
                 (*directions)[index] == "ref");
            s += emitArgument(*arg, wantsNumericFunctionArg(callee, index, numericArgs), lvalueArg);
            ++index;
        }
        s += ")";
        return s;
    }

    std::string emitUntypedNumericArgumentList(const ArgumentListSyntax& args)
    {
        std::string s = "(";
        for (auto arg : args.parameters) {
            if (s.size() > 1) {
                s += ", ";
            }
            if (arg->kind == SyntaxKind::OrderedArgument) {
                auto& ordered = arg->as<OrderedArgumentSyntax>();
                if (ordered.expr && ExpressionSyntax::isKind(ordered.expr->kind)) {
                    auto& expr = ordered.expr->as<ExpressionSyntax>();
                    auto argType = trim(resolveAliasValueType(exprType(expr)));
                    if (!argType.empty() && !isNumericValueType(argType) &&
                        expr.kind != SyntaxKind::ScopedName) {
                        s += emitExpr(expr);
                    }
                    else {
                        s += emitUntypedNumericExpr(expr);
                    }
                    continue;
                }
                if (ordered.expr && ordered.expr->kind == SyntaxKind::SimplePropertyExpr) {
                    auto& prop = ordered.expr->as<SimplePropertyExprSyntax>();
                    if (prop.expr && prop.expr->kind == SyntaxKind::SimpleSequenceExpr) {
                        auto& expr = *prop.expr->as<SimpleSequenceExprSyntax>().expr;
                        auto argType = trim(resolveAliasValueType(exprType(expr)));
                        if (!argType.empty() && !isNumericValueType(argType) &&
                            expr.kind != SyntaxKind::ScopedName) {
                            s += emitExpr(expr);
                        }
                        else {
                            s += emitUntypedNumericExpr(expr);
                        }
                        continue;
                    }
                }
            }
            s += cppExprText(arg->toString());
        }
        s += ")";
        return s;
    }

    std::string emitPredicate(const ConditionalPredicateSyntax& p)
    {
        std::string s;
        for (auto c : p.conditions) {
            if (!s.empty()) {
                s += " && ";
            }
            s += repairMalformedEquality(emitExpr(*c->expr));
        }
        return s;
    }

    bool isBlockingAssignmentKind(SyntaxKind kind) const
    {
        return kind == SyntaxKind::AssignmentExpression;
    }

    bool isNonblockingAssignmentKind(SyntaxKind kind) const
    {
        return kind == SyntaxKind::NonblockingAssignmentExpression;
    }

    bool isCompoundAssignmentKind(SyntaxKind kind) const
    {
        return kind == SyntaxKind::AddAssignmentExpression ||
               kind == SyntaxKind::SubtractAssignmentExpression ||
               kind == SyntaxKind::AndAssignmentExpression ||
               kind == SyntaxKind::OrAssignmentExpression ||
               kind == SyntaxKind::XorAssignmentExpression ||
               kind == SyntaxKind::LogicalLeftShiftAssignmentExpression ||
               kind == SyntaxKind::LogicalRightShiftAssignmentExpression ||
               kind == SyntaxKind::ArithmeticLeftShiftAssignmentExpression ||
               kind == SyntaxKind::ArithmeticRightShiftAssignmentExpression ||
               kind == SyntaxKind::MultiplyAssignmentExpression ||
               kind == SyntaxKind::DivideAssignmentExpression ||
               kind == SyntaxKind::ModAssignmentExpression;
    }

    bool isAssignmentLikeKind(SyntaxKind kind) const
    {
        return isBlockingAssignmentKind(kind) || isNonblockingAssignmentKind(kind) || isCompoundAssignmentKind(kind);
    }

    std::string compoundOperatorForKind(SyntaxKind kind, const std::string& tokenText) const
    {
        if (!tokenText.empty()) {
            return tokenText;
        }
        switch (kind) {
            case SyntaxKind::AddAssignmentExpression: return "+=";
            case SyntaxKind::SubtractAssignmentExpression: return "-=";
            case SyntaxKind::AndAssignmentExpression: return "&=";
            case SyntaxKind::OrAssignmentExpression: return "|=";
            case SyntaxKind::XorAssignmentExpression: return "^=";
            case SyntaxKind::LogicalLeftShiftAssignmentExpression:
            case SyntaxKind::ArithmeticLeftShiftAssignmentExpression: return "<<=";
            case SyntaxKind::LogicalRightShiftAssignmentExpression:
            case SyntaxKind::ArithmeticRightShiftAssignmentExpression: return ">>=";
            case SyntaxKind::MultiplyAssignmentExpression: return "*=";
            case SyntaxKind::DivideAssignmentExpression: return "/=";
            case SyntaxKind::ModAssignmentExpression: return "%=";
            default: return tokenText;
        }
    }

    std::string emitCompoundAssignment(const BinaryExpressionSyntax& b, const std::string& op)
    {
        auto lhs = emitLValue(*b.left);
        auto rhs = emitExpr(*b.right);
        auto base = assignedBase(*b.left);
        if (!base.empty() && !mod->types.count(base) && (op == "&=" || op == "|=" || op == "^=")) {
            auto boolOp = op == "&=" ? "&&" : (op == "|=" ? "||" : "!=");
            if (op == "^=") {
                return lhs + " = ((bool)(" + lhs + ") != " + truthyExpr(rhs, exprWidth(*b.right)) + ")";
            }
            return lhs + " = ((bool)(" + lhs + ") " + boolOp + " " + truthyExpr(rhs, exprWidth(*b.right)) + ")";
        }
        if ((op == "&=" || op == "|=" || op == "^=") &&
            b.right->kind == SyntaxKind::ConditionalExpression) {
            rhs = emitConditionalForLValue(b.right->as<ConditionalExpressionSyntax>(), *b.left, lhs);
        }
        if (op == "<<=" || op == ">>=") {
            auto shiftOp = op == "<<=" ? "<<" : ">>";
            auto lhsWidth = foldWidth(exprWidth(*b.left));
            if (isNumber(lhsWidth)) {
                return lhs + " = logic<" + lhsWidth + ">(" + emitNumericExpr(*b.left) + " " + shiftOp + " (unsigned)(" + emitNumericExpr(*b.right, rhs) + "))";
            }
            return lhs + " = " + lhs + " " + shiftOp + " (unsigned)(" + emitNumericExpr(*b.right, rhs) + ")";
        }
        auto lhsWidth = usableTemplateLogicWidth(exprWidth(*b.left));
        if (op == "+=" || op == "-=" || op == "|=" || op == "&=" || op == "^=") {
            std::string binop = op.substr(0, 1);
            if (lhsWidth == "1" || lhs.find("logic<1>") != std::string::npos) {
                if (binop == "|") {
                    return lhs + " = logic<1>(" + truthyExpr(lhs, "1") + " || " + truthyExpr(rhs, exprWidth(*b.right)) + ")";
                }
                if (binop == "&") {
                    return lhs + " = logic<1>(" + truthyExpr(lhs, "1") + " && " + truthyExpr(rhs, exprWidth(*b.right)) + ")";
                }
                if (binop == "^") {
                    return lhs + " = logic<1>((uint64_t)(" + lhs + ") ^ (" + emitNumericExpr(*b.right, rhs) + " & 1ull))";
                }
            }
            if (!lhsWidth.empty()) {
                if (binop == "|" || binop == "&" || binop == "^") {
                    if (isNumber(lhsWidth) && std::stoul(lhsWidth) <= 64) {
                        return lhs + " = logic<" + lhsWidth + ">(" + emitNumericExpr(*b.left) + " " + binop + " " + emitNumericExpr(*b.right, rhs) + ")";
                    }
                    return lhs + " = logic<" + lhsWidth + ">(" + logicValueExpr(*b.left, lhsWidth, lhs) + " " + binop + " " + logicValueExpr(*b.right, lhsWidth, rhs) + ")";
                }
                return lhs + " = logic<" + lhsWidth + ">(" + emitNumericExpr(*b.left) + " " + binop + " " + emitNumericExpr(*b.right, rhs) + ")";
            }
        }
        return lhs + " " + op + " " + rhs;
    }

    struct PackedArrayElementWrite {
        std::string target;
        std::string leafType;
    };

    struct PackedArrayFieldWrite {
        std::string target;
        std::string elementType;
        std::string field;
    };

    std::optional<PackedArrayElementWrite> packedArrayElementWriteTarget(const ExpressionSyntax& lhsExpr, bool nextValue)
    {
        if (!mod) {
            return std::nullopt;
        }
        std::string base;
        std::vector<const ElementSelectSyntax*> selectors;
        std::function<bool(const ExpressionSyntax&)> collect = [&](const ExpressionSyntax& expr) -> bool {
            if (expr.kind == SyntaxKind::IdentifierName) {
                base = tok(expr.as<IdentifierNameSyntax>().identifier);
                return true;
            }
            if (expr.kind == SyntaxKind::IdentifierSelectName) {
                auto& n = expr.as<IdentifierSelectNameSyntax>();
                base = tok(n.identifier);
                for (auto sel : n.selectors) {
                    selectors.push_back(sel);
                }
                return true;
            }
            if (expr.kind == SyntaxKind::ElementSelectExpression) {
                auto& e = expr.as<ElementSelectExpressionSyntax>();
                if (!collect(*e.left)) {
                    return false;
                }
                selectors.push_back(e.select);
                return true;
            }
            return false;
        };
        if (!collect(lhsExpr) || selectors.size() < 2 || base.empty()) {
            return std::nullopt;
        }
        std::string currentType;
        if (mod->types.count(base)) {
            currentType = mod->types[base];
        }
        else if (mod->outputPortCppNames.count(base)) {
            currentType = outputStorageType(*mod, base, mod->outputPortCppNames[base]);
        }
        else if (mod->portCppNames.count(base)) {
            for (const auto& port : mod->ports) {
                if (port.name == base || port.name == mod->portCppNames[base]) {
                    currentType = port.type;
                    break;
                }
            }
        }
        else {
            currentType = lookupLocalType(base);
        }
        currentType = unwrapRegType(resolveAliasValueType(currentType));
        if (currentType.empty()) {
            return std::nullopt;
        }

        auto baseExpr = mod->outputPortCppNames.count(base) ? base :
            (mod->portCppNames.count(base) ? mod->portCppNames[base] : base);
        if (nextValue) {
            baseExpr += "._next";
        }

        struct Dimension {
            std::string index;
            std::string count;
        };
        std::vector<Dimension> dimensions;
        std::string leafType;
        for (auto sel : selectors) {
            if (!sel || !sel->selector || sel->selector->kind != SyntaxKind::BitSelect) {
                return std::nullopt;
            }
            auto args = templateArgsFor(currentType, "array");
            if (args.empty()) {
                args = templateArgsFor(currentType, "std::array");
            }
            if (args.size() < 3 || trim(args[2]) != "true") {
                return std::nullopt;
            }
            auto index = arrayIndexExpr(base, dimensions.size(), *sel->selector->as<BitSelectSyntax>().expr);
            dimensions.push_back({index, trim(args[1])});
            leafType = trim(args[0]);
            currentType = unwrapRegType(resolveAliasValueType(leafType));
        }
        if (dimensions.size() < 2 || leafType.empty()) {
            return std::nullopt;
        }

        auto flat = "(uint64_t)(" + dimensions.front().index + ")";
        for (size_t i = 1; i < dimensions.size(); ++i) {
            flat = "((" + flat + ") * (uint64_t)(" + dimensions[i].count + ") + (uint64_t)(" + dimensions[i].index + "))";
        }
        auto width = foldWidth(resolvedTypeWidth(leafType));
        if (width.empty()) {
            width = "cpphdl::type_width<" + leafType + ">()";
        }
        auto first = "((" + flat + ") * (uint64_t)(" + width + "))";
        auto last = "(" + first + " + (uint64_t)(" + width + ") - 1)";
        return PackedArrayElementWrite{baseExpr + ".bits(" + last + "," + first + ")", leafType};
    }

    std::optional<PackedArrayFieldWrite> packedArrayFieldWriteTarget(const ExpressionSyntax& lhsExpr, bool nextValue)
    {
        if (!mod) {
            return std::nullopt;
        }
        auto lhsText = emitLValue(lhsExpr);
        auto dot = lhsText.rfind('.');
        if (dot != std::string::npos) {
            auto target = trim(lhsText.substr(0, dot));
            auto field = trim(lhsText.substr(dot + 1));
            if (!target.empty() && target.find('[') != std::string::npos && !field.empty() &&
                field.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") == std::string::npos) {
                auto base = assignedBase(lhsExpr);
                if (base.empty()) {
                    base = baseFromLValueText(lhsText);
                }
                std::string currentType;
                if (mod->types.count(base)) {
                    currentType = mod->types[base];
                }
                else if (mod->outputPortCppNames.count(base)) {
                    currentType = outputStorageType(*mod, base, mod->outputPortCppNames[base]);
                }
                else {
                    currentType = lookupLocalType(base);
                }
                currentType = unwrapRegType(resolveAliasValueType(currentType));
                auto args = templateArgsFor(currentType, "array");
                if (args.empty()) {
                    args = templateArgsFor(currentType, "std::array");
                }
                if (args.size() >= 3 && trim(args[2]) == "true") {
                    if (nextValue && target.rfind(base, 0) == 0) {
                        target = base + "._next" + target.substr(base.size());
                    }
                    return PackedArrayFieldWrite{target, trim(args[0]), field};
                }
            }
        }

        if (lhsExpr.kind != SyntaxKind::MemberAccessExpression) {
            return std::nullopt;
        }
        auto& member = lhsExpr.as<MemberAccessExpressionSyntax>();
        auto field = cppIdent(tok(member.name));
        if (field.empty()) {
            return std::nullopt;
        }

        std::string base;
        std::vector<const ElementSelectSyntax*> selectors;
        std::function<bool(const ExpressionSyntax&)> collect = [&](const ExpressionSyntax& expr) -> bool {
            if (expr.kind == SyntaxKind::IdentifierName) {
                base = tok(expr.as<IdentifierNameSyntax>().identifier);
                return true;
            }
            if (expr.kind == SyntaxKind::IdentifierSelectName) {
                auto& n = expr.as<IdentifierSelectNameSyntax>();
                base = tok(n.identifier);
                for (auto sel : n.selectors) {
                    selectors.push_back(sel);
                }
                return true;
            }
            if (expr.kind == SyntaxKind::ElementSelectExpression) {
                auto& e = expr.as<ElementSelectExpressionSyntax>();
                if (!collect(*e.left)) {
                    return false;
                }
                selectors.push_back(e.select);
                return true;
            }
            return false;
        };
        if (!collect(*member.left) || selectors.empty() || base.empty()) {
            return std::nullopt;
        }

        std::string currentType;
        if (mod->types.count(base)) {
            currentType = mod->types[base];
        }
        else if (mod->outputPortCppNames.count(base)) {
            currentType = outputStorageType(*mod, base, mod->outputPortCppNames[base]);
        }
        else if (mod->portCppNames.count(base)) {
            for (const auto& port : mod->ports) {
                if (port.name == base || port.name == mod->portCppNames[base]) {
                    currentType = port.type;
                    break;
                }
            }
        }
        else {
            currentType = lookupLocalType(base);
        }
        currentType = unwrapRegType(resolveAliasValueType(currentType));
        if (currentType.empty()) {
            return std::nullopt;
        }

        bool selectedPackedElement = false;
        std::string elementType;
        for (auto sel : selectors) {
            if (!sel || !sel->selector || sel->selector->kind != SyntaxKind::BitSelect) {
                return std::nullopt;
            }
            auto args = templateArgsFor(currentType, "array");
            if (args.empty()) {
                args = templateArgsFor(currentType, "std::array");
            }
            if (args.size() < 2) {
                return std::nullopt;
            }
            selectedPackedElement = args.size() >= 3 && trim(args[2]) == "true";
            elementType = trim(args[0]);
            currentType = unwrapRegType(resolveAliasValueType(elementType));
        }
        if (!selectedPackedElement || elementType.empty()) {
            return std::nullopt;
        }

        auto target = emitLValue(*member.left);
        if (nextValue && target.rfind(base, 0) == 0) {
            target = base + "._next" + target.substr(base.size());
        }
        return PackedArrayFieldWrite{target, elementType, field};
    }

    struct ArraySliceAssignmentTarget {
        std::string container;
        std::string first;
        std::string count;
        std::string base;
    };

    std::optional<ArraySliceAssignmentTarget> arraySliceAssignmentTarget(const ExpressionSyntax& expr)
    {
        auto arrayArgsForType = [&](std::string type) {
            type = unwrapRegType(resolveAliasValueType(std::move(type)));
            auto args = templateArgsFor(type, "array");
            if (args.empty()) {
                args = templateArgsFor(type, "std::array");
            }
            return args;
        };
        auto storageType = [&](const std::string& base) {
            auto type = lookupLocalType(base);
            if (type.empty() && mod && mod->types.count(base)) {
                type = mod->types[base];
            }
            if (type.empty() && mod && mod->outputPortCppNames.count(base)) {
                type = outputStorageType(*mod, base, mod->outputPortCppNames[base]);
            }
            return unwrapRegType(resolveAliasValueType(std::move(type)));
        };

        if (expr.kind == SyntaxKind::IdentifierSelectName) {
            auto& selected = expr.as<IdentifierSelectNameSyntax>();
            if (selected.selectors.empty()) {
                return std::nullopt;
            }
            auto finalSelect = selected.selectors.back();
            if (!finalSelect || !finalSelect->selector ||
                !RangeSelectSyntax::isKind(finalSelect->selector->kind)) {
                return std::nullopt;
            }

            auto base = tok(selected.identifier);
            auto container = mod && mod->outputPortCppNames.count(base) ? base :
                (mod && mod->portCppNames.count(base) ? mod->portCppNames[base] : base);
            auto currentType = storageType(base);
            size_t arrayLevel = 0;
            for (size_t index = 0; index + 1 < selected.selectors.size(); ++index) {
                auto select = selected.selectors[index];
                auto args = arrayArgsForType(currentType);
                if (args.size() < 2 || !select || !select->selector ||
                    select->selector->kind != SyntaxKind::BitSelect) {
                    return std::nullopt;
                }
                auto item = arrayIndexExpr(base, arrayLevel,
                    *select->selector->as<BitSelectSyntax>().expr);
                container += "[(unsigned)(" + item + ")]";
                currentType = args[0];
                ++arrayLevel;
            }
            if (arrayArgsForType(currentType).size() < 2) {
                return std::nullopt;
            }
            auto& range = finalSelect->selector->as<RangeSelectSyntax>();
            return ArraySliceAssignmentTarget{
                container,
                arrayIndexExpr(base, arrayLevel, emitIndexExpr(*range.right)),
                selectTemplateWidth(*finalSelect),
                base
            };
        }

        if (expr.kind == SyntaxKind::ElementSelectExpression) {
            auto& selected = expr.as<ElementSelectExpressionSyntax>();
            if (!selected.select || !selected.select->selector ||
                !RangeSelectSyntax::isKind(selected.select->selector->kind)) {
                return std::nullopt;
            }
            auto parentType = unwrapRegType(resolveAliasValueType(exprType(*selected.left)));
            auto base = assignedBase(*selected.left);
            if (arrayArgsForType(parentType).size() < 2 &&
                (base.empty() || arrayArgsForType(storageType(base)).size() < 2)) {
                return std::nullopt;
            }
            auto& range = selected.select->selector->as<RangeSelectSyntax>();
            return ArraySliceAssignmentTarget{
                emitLValue(*selected.left),
                arrayIndexExpr(base, 0, emitIndexExpr(*range.right)),
                selectTemplateWidth(*selected.select),
                base
            };
        }
        return std::nullopt;
    }

    std::string emitArraySliceAssignment(const ArraySliceAssignmentTarget& target,
                                         const std::string& rhs, bool writeNextValue)
    {
        auto container = target.container;
        if (writeNextValue && !target.base.empty() && container.rfind(target.base, 0) == 0) {
            container.replace(0, target.base.size(), target.base + "._next");
        }
        return "([&]() { using __cpphdl_slice_array_t = std::remove_cvref_t<decltype(" + container +
            ")>; using __cpphdl_slice_elem_t = cpphdl::value_type_for_ref_t<decltype((" +
            container + ")[0])>; array<__cpphdl_slice_elem_t," + target.count +
            ",__cpphdl_slice_array_t::PACKED> __cpphdl_slice_rhs{}; __cpphdl_slice_rhs = " + rhs +
            "; for (uint64_t __cpphdl_slice_i = 0; __cpphdl_slice_i < (uint64_t)(" +
            target.count + "); ++__cpphdl_slice_i) { (" + container + ")[((uint64_t)(" +
            target.first + ")) + __cpphdl_slice_i] = __cpphdl_slice_rhs[__cpphdl_slice_i]; } }())";
    }

    void collectLValueIndices(const ExpressionSyntax& expression,
                              std::vector<const ExpressionSyntax*>& indices)
    {
        auto append = [&](const ElementSelectSyntax* select) {
            if (select && select->selector && select->selector->kind == SyntaxKind::BitSelect) {
                indices.push_back(select->selector->as<BitSelectSyntax>().expr);
            }
        };
        if (expression.kind == SyntaxKind::IdentifierSelectName) {
            for (auto select : expression.as<IdentifierSelectNameSyntax>().selectors) append(select);
        }
        else if (expression.kind == SyntaxKind::ElementSelectExpression) {
            auto& selected = expression.as<ElementSelectExpressionSyntax>();
            collectLValueIndices(*selected.left, indices);
            append(selected.select);
        }
        else if (expression.kind == SyntaxKind::MemberAccessExpression) {
            collectLValueIndices(*expression.as<MemberAccessExpressionSyntax>().left, indices);
        }
        else if (expression.kind == SyntaxKind::ScopedName) {
            auto& scoped = expression.as<ScopedNameSyntax>();
            if (tok(scoped.separator) == ".") {
                collectLValueIndices(scoped.left->as<ExpressionSyntax>(), indices);
                collectLValueIndices(scoped.right->as<ExpressionSyntax>(), indices);
            }
        }
        else if (expression.kind == SyntaxKind::ParenthesizedExpression) {
            collectLValueIndices(*expression.as<ParenthesizedExpressionSyntax>().expression, indices);
        }
    }

    std::string emitCheckedArrayAssignment(const std::string& lhs, const std::string& rhs,
                                           const ExpressionSyntax& source)
    {
        // SV ignores an out-of-range array write; a C++ reference cannot represent it.
        // Evaluate the RHS and each normalized index once, before forming the lvalue.
        if (lhs.find('[') == std::string::npos) return lhs + " = " + rhs;
        std::vector<const ExpressionSyntax*> indices;
        collectLValueIndices(source, indices);
        std::string target;
        std::string typeTarget;
        std::string declarations;
        std::string condition;
        size_t copied = 0;
        size_t typeCopied = 0;
        size_t ordinal = 0;
        size_t coordinate = 0;
        for (size_t open = lhs.find('['); open != std::string::npos;) {
            size_t close = open + 1;
            unsigned depth = 1;
            for (; close < lhs.size() && depth; ++close) {
                if (lhs[close] == '[') ++depth;
                else if (lhs[close] == ']') --depth;
            }
            if (depth) break;
            --close;
            auto container = lhs.substr(0, open);
            if (auto next = container.find("._next"); next != std::string::npos) {
                container.erase(next, 6);
            }
            auto type = mod ? expressionStorageType(*mod, container) : std::string();
            if (type.empty()) type = lookupLocalType(container);
            type = unwrapRegType(resolveAliasValueType(type));
            auto args = templateArgsFor(type, "array");
            if (args.empty()) args = templateArgsFor(type, "std::array");
            if (!typeTarget.empty()) {
                typeTarget += lhs.substr(typeCopied, open + 1 - typeCopied) + "0]";
                typeCopied = close + 1;
            }
            if (args.size() >= 2) {
                if (typeTarget.empty()) {
                    typeTarget = "std::declval<" + type + ">()[0]";
                    typeCopied = close + 1;
                }
                auto index = "__cpphdl_write_index_" + std::to_string(ordinal++);
                auto expression = lhs.substr(open + 1, close - open - 1);
                auto width = coordinate < indices.size() ? foldWidth(exprWidth(*indices[coordinate])) : std::string();
                // Narrow SV arithmetic must still wrap before the bounds check.
                if (isNumber(width) && std::stoull(width) > 32 &&
                    expression.rfind("(unsigned)(", 0) == 0 && expression.back() == ')') {
                    expression = expression.substr(10);
                }
                declarations += "    const uint64_t " + index + " = " +
                    expression + ";\n";
                if (!condition.empty()) condition += " && ";
                condition += index + " < (uint64_t)(" + args[1] + ")";
                target += lhs.substr(copied, open + 1 - copied) + index + "]";
                copied = close + 1;
            }
            ++coordinate;
            open = lhs.find('[', close + 1);
        }
        if (condition.empty()) return lhs + " = " + rhs;
        target += lhs.substr(copied);
        typeTarget += lhs.substr(typeCopied);
        // Packed records can assign from logic without an implicit converting constructor.
        auto valueType = "cpphdl::value_type_for_ref_t<decltype(" + typeTarget + ")>";
        auto value = trim(rhs).starts_with("{") ? valueType + rhs :
            "cpphdl::sv_cast<" + valueType + ">(" + rhs + ")";
        return "{\n    auto __cpphdl_write_value = " + value + ";\n" + declarations +
            "    if (" + condition + ") {\n        " + target +
            " = __cpphdl_write_value;\n    }\n}";
    }

    std::string emitStatementExpr(const ExpressionSyntax& expr, bool comb)
    {
        if (isCompoundAssignmentKind(expr.kind)) {
            auto& b = expr.as<BinaryExpressionSyntax>();
            return emitCompoundAssignment(b, compoundOperatorForKind(expr.kind, tok(b.operatorToken)));
        }
        if (isBlockingAssignmentKind(expr.kind) || isNonblockingAssignmentKind(expr.kind)) {
            auto& b = expr.as<BinaryExpressionSyntax>();
            if (b.left->kind == SyntaxKind::ConcatenationExpression) {
                std::vector<const ExpressionSyntax*> leaves;
                auto flatten = [&](auto&& self, const ExpressionSyntax& target) -> void {
                    if (target.kind == SyntaxKind::ConcatenationExpression) {
                        for (auto element : target.as<ConcatenationExpressionSyntax>().expressions)
                            self(self, *element);
                    }
                    else leaves.push_back(&target);
                };
                flatten(flatten, *b.left);
                std::vector<std::string> widths;
                std::string total = "0";
                for (auto leaf : leaves) {
                    auto width = foldWidth(exprWidth(*leaf));
                    const ElementSelectSyntax* selection = nullptr;
                    if (leaf->kind == SyntaxKind::IdentifierSelectName) {
                        const auto& selectors = leaf->as<IdentifierSelectNameSyntax>().selectors;
                        if (!selectors.empty()) selection = selectors.back();
                    }
                    else if (leaf->kind == SyntaxKind::ElementSelectExpression)
                        selection = leaf->as<ElementSelectExpressionSyntax>().select;
                    // A packed slice of a memory row is not a one-bit array
                    // selection, even when generic expression type lookup falls back.
                    if (selection && selection->selector && RangeSelectSyntax::isKind(selection->selector->kind))
                        width = foldWidth(selectWidth(*selection));
                    if (width.empty()) throw std::runtime_error("unknown concatenation target width: " + leaf->toString());
                    widths.push_back(width);
                    total += " + (" + width + ")";
                }
                // A concatenation assignment is one transaction. Snapshot the
                // complete RHS before distributing slices to register next values.
                std::string result = "{\nauto __cpphdl_concat_rhs = logic<" + total + ">(" +
                    emitTypedExpr(*b.right, "logic<" + total + ">") + ");\n";
                std::string offset = "0";
                for (size_t i = leaves.size(); i-- > 0;) {
                    auto base = assignedBase(*leaves[i]);
                    auto lhs = emitLValue(*leaves[i]);
                    auto storage = mod->types.count(base) ? mod->types[base] : lookupLocalType(base);
                    if (!scheduledMemoryType(storage) && !comb && isNonblockingAssignmentKind(expr.kind) && mod->types.count(base))
                        lhs.replace(0, base.size(), base + "._next");
                    auto value = "logic<" + widths[i] + ">(__cpphdl_concat_rhs.bits((" + offset +
                        ") + (" + widths[i] + ") - 1, " + offset + "))";
                    if (scheduledMemoryType(storage)) {
                        auto open = base.size();
                        auto close = std::string::npos;
                        int depth = 0;
                        for (size_t j = open; j < lhs.size(); ++j) {
                            if (lhs[j] == '[') ++depth;
                            else if (lhs[j] == ']' && --depth == 0) { close = j; break; }
                        }
                        if (open >= lhs.size() || lhs[open] != '[' || close == std::string::npos)
                            throw std::runtime_error("unsupported concatenation memory target: " + leaves[i]->toString());
                        // Retain RAM storage. A slice write merges with pending
                        // writes to the same row before scheduling its new value.
                        auto row = "__cpphdl_concat_row_" + std::to_string(i);
                        auto index = "__cpphdl_concat_index_" + std::to_string(i);
                        result += "auto " + index + " = " + lhs.substr(open + 1, close - open - 1) + ";\n";
                        result += "auto " + row + " = " + base + ".pending(" + index + ");\n";
                        result += row + lhs.substr(close + 1) + " = " + value + ";\n";
                        result += base + "[" + index + "] = " + row + ";\n";
                    }
                    else result += emitCheckedArrayAssignment(lhs, value, *leaves[i]) + ";\n";
                    offset += " + (" + widths[i] + ")";
                }
                return result + "}";
            }
            auto base = assignedBase(*b.left);
            // The early sequential pre-scan can encounter syntax shapes before all module
            // metadata is available. The emitted assignment is authoritative, so retain its
            // nonblocking storage class for declaration, seeding, and strobe generation.
            if (!comb && isNonblockingAssignmentKind(expr.kind) && mod && mod->types.count(base)) {
                mod->nonblockingAssignedVars.insert(base);
            }
            auto lhs = emitLValue(*b.left);
            if ((!mod || !mod->types.count(base)) && !lhs.empty()) {
                auto textBase = baseFromLValueText(lhs);
                if (mod && mod->types.count(textBase)) {
                    base = textBase;
                }
            }
            auto rhs = emitTypedExpr(*b.right, exprType(*b.left));
            auto designatedAggregateRhs = [](const std::string& text) {
                auto s = trim(text);
                return s.rfind("{.", 0) == 0 || s.rfind("{ .", 0) == 0;
            };
            auto wrapDesignatedAggregate = [&](std::string value) {
                if (!designatedAggregateRhs(value)) {
                    return value;
                }
                std::string targetType;
                if (mod && !lhs.empty()) {
                    targetType = unwrapRegType(expressionStorageType(*mod, lhs));
                }
                if (targetType.empty() && mod && mod->outputPortCppNames.count(base)) {
                    targetType = unwrapRegType(outputStorageType(*mod, base, mod->outputPortCppNames[base]));
                }
                if (targetType.empty() && mod && mod->types.count(base)) {
                    targetType = unwrapRegType(mod->types[base]);
                }
                if (targetType.empty()) {
                    targetType = lookupLocalType(base);
                }
                if (targetType.empty()) {
                    return value;
                }
                return namedAggregateToTypedExpression(targetType, value);
            };
            rhs = wrapDesignatedAggregate(std::move(rhs));
            auto arraySliceTarget = arraySliceAssignmentTarget(*b.left);
            if (arraySliceTarget) {
                auto sequentialStorageType = mod->types.count(base) ? mod->types[base] : lookupLocalType(base);
                if (mod->outputPortCppNames.count(base)) {
                    sequentialStorageType = outputStorageType(*mod, base, mod->outputPortCppNames[base]);
                }
                if (!comb && isNonblockingAssignmentKind(expr.kind) && mod->types.count(base)) {
                    sequentialStorageType = regTypeFor(sequentialStorageType);
                }
                auto writeNextValue = !scheduledMemoryType(sequentialStorageType) &&
                    !comb && isNonblockingAssignmentKind(expr.kind) && mod->types.count(base);
                return emitArraySliceAssignment(*arraySliceTarget, rhs, writeNextValue);
            }
            auto packedArrayWriteInfo = packedArrayElementWriteTarget(*b.left, false);
            auto packedArrayFieldWriteInfo = packedArrayFieldWriteTarget(*b.left, false);
            auto lhsPartSelectWidth = [&]() -> std::string {
                const ElementSelectSyntax* select = nullptr;
                if (b.left->kind == SyntaxKind::ElementSelectExpression) {
                    select = b.left->as<ElementSelectExpressionSyntax>().select;
                }
                else if (b.left->kind == SyntaxKind::IdentifierSelectName) {
                    auto& n = b.left->as<IdentifierSelectNameSyntax>();
                    if (!n.selectors.empty()) {
                        select = n.selectors.back();
                    }
                }
                if (!select || !select->selector || !RangeSelectSyntax::isKind(select->selector->kind)) {
                    return std::string();
                }
                auto width = foldWidth(selectTemplateWidth(*select));
                if (!width.empty()) {
                    return width;
                }
                return selectTemplateWidth(*select);
            }();
            bool rhsConditionalSized = false;
            if (b.right->kind == SyntaxKind::ConditionalExpression && !lhsPartSelectWidth.empty()) {
                // An explicit part-select is the assignment context in SV. Its width
                // must take precedence over a storage-type inference for the selected
                // expression, which can conservatively collapse a dynamic select to one bit.
                rhs = emitConditionalAsType(
                    b.right->as<ConditionalExpressionSyntax>(), "logic<" + lhsPartSelectWidth + ">");
                rhsConditionalSized = true;
            }
            else if (b.right->kind == SyntaxKind::ConditionalExpression && packedArrayFieldWriteInfo) {
                // Packed array indexing yields an addressable proxy rather than the
                // declared element object. Derive a selected field's assignment type
                // from the array element type so conditional casts never name proxy fields.
                auto fieldType = "std::remove_cvref_t<decltype(std::declval<" +
                    packedArrayFieldWriteInfo->elementType + ">()." +
                    packedArrayFieldWriteInfo->field + ")>";
                rhs = emitConditionalAsType(b.right->as<ConditionalExpressionSyntax>(), fieldType);
                rhsConditionalSized = true;
            }
            else if (b.right->kind == SyntaxKind::ConditionalExpression && mod) {
                auto conditionalTargetType = unwrapRegType(
                    expressionStorageType(*mod, exprText(b.left->toString())));
                if (!conditionalTargetType.empty()) {
                    rhs = emitConditionalAsType(
                        b.right->as<ConditionalExpressionSyntax>(), conditionalTargetType);
                    rhsConditionalSized = true;
                }
            }
            if (!rhsConditionalSized && b.right->kind == SyntaxKind::ConditionalExpression && packedArrayWriteInfo) {
                rhs = emitConditionalAsType(b.right->as<ConditionalExpressionSyntax>(), packedArrayWriteInfo->leafType);
                rhsConditionalSized = true;
            }
            else if (!rhsConditionalSized && b.right->kind == SyntaxKind::ConditionalExpression &&
                b.left->kind == SyntaxKind::ElementSelectExpression) {
                auto& selExpr = b.left->as<ElementSelectExpressionSyntax>();
                auto selectBase = assignedBase(*b.left);
                auto selectBaseType = (mod && !selectBase.empty() && mod->types.count(selectBase)) ?
                    unwrapRegType(mod->types[selectBase]) : std::string();
                auto selectIsMemoryElement = !selectBaseType.empty() &&
                    (memoryLikeType(selectBaseType) || selectBaseType.rfind("array<", 0) == 0 ||
                     selectBaseType.rfind("std::array<", 0) == 0);
                auto selectedTargetType = mod ?
                    expressionStorageType(*mod, exprText(b.left->toString())) : std::string();
                auto selectedTargetWidth = foldWidth(typeWidth(resolveAliasValueType(selectedTargetType)));
                auto selectedIsOneBit = selectedTargetType == "bool" || selectedTargetType == "u1" ||
                    selectedTargetWidth == "1";
                if (selExpr.select && selExpr.select->selector && RangeSelectSyntax::isKind(selExpr.select->selector->kind)) {
                    auto width = foldWidth(selectWidth(*selExpr.select));
                    if (!width.empty()) {
                        rhs = emitConditionalAsType(b.right->as<ConditionalExpressionSyntax>(), "logic<" + width + ">");
                        rhsConditionalSized = true;
                    }
                }
                else if (selExpr.select && selExpr.select->selector &&
                    selExpr.select->selector->kind == SyntaxKind::BitSelect &&
                    (selectedIsOneBit || (selectedTargetType.empty() && !selectIsMemoryElement))) {
                    rhs = emitConditionalAsType(b.right->as<ConditionalExpressionSyntax>(), "logic<1>");
                    rhsConditionalSized = true;
                }
            }
            if (!rhsConditionalSized && b.right->kind == SyntaxKind::ConditionalExpression) {
                auto lhsWidth = foldWidth(exprWidth(*b.left));
                auto lhsType = mod && mod->types.count(base) ? unwrapRegType(mod->types[base]) : lookupLocalType(base);
                if (mod && mod->outputPortCppNames.count(base)) {
                    lhsType = unwrapRegType(outputStorageType(*mod, base, mod->outputPortCppNames[base]));
                }
                auto lhsTypeWidth = foldWidth(typeWidth(lhsType));
                auto lhsIsOneBitScalar = lhsType == "bool" || lhsType == "u1" || lhsType == "reg<u1>" ||
                    ((lhsType.rfind("logic<", 0) == 0 || lhsType.rfind("u<", 0) == 0) && lhsTypeWidth == "1");
                if (lhsWidth == "1" && lhsIsOneBitScalar) {
                    rhs = emitConditionalAsType(b.right->as<ConditionalExpressionSyntax>(), "logic<1>");
                    rhsConditionalSized = true;
                }
            }
            if (!rhsConditionalSized && b.right->kind == SyntaxKind::ConditionalExpression &&
                lhs.find(".bits(") == std::string::npos && lhs.find(".get(") == std::string::npos) {
                rhs = emitConditionalForLValue(b.right->as<ConditionalExpressionSyntax>(), *b.left, lhs);
                rhsConditionalSized = true;
            }
            if (!rhsConditionalSized && b.right->kind == SyntaxKind::ConditionalExpression && mod->types.count(base) &&
                mod->types[base] != "bool" && mod->types[base] != "u1" && mod->types[base] != "reg<u1>") {
                auto& c = b.right->as<ConditionalExpressionSyntax>();
                auto targetWidth = foldWidth(typeWidth(mod->types[base]));
                if (isNumber(targetWidth)) {
                    auto prim = primitiveForWidth(targetWidth);
                    rhs = emitPredicate(*c.predicate) + " ? " + primitiveCast(prim, emitNumericExpr(*c.left)) + " : " + primitiveCast(prim, emitNumericExpr(*c.right));
                }
                else {
                    rhs = emitPredicate(*c.predicate) + " ? " + emitExpr(*c.left) + " : " + emitExpr(*c.right);
                }
            }
            if (mod->types.count(base) &&
                (isNonblockingAssignmentKind(expr.kind) ||
                 mod->types[base].rfind("reg<", 0) == 0 || mod->outputPortCppNames.count(base))) {
                if (comb) {
                    mod->combAssignedVars.insert(base);
                }
                else {
                    mod->seqAssignedVars.insert(base);
                }
            }
            if (mod->types.count(base) && (mod->types[base] == "bool" || mod->types[base] == "u1" || mod->types[base] == "reg<u1>")) {
                rhs = truthyExpr(rhs, exprWidth(*b.right));
            }
            auto sequentialStorageType = mod->types.count(base) ? mod->types[base] : lookupLocalType(base);
            if (mod->outputPortCppNames.count(base)) {
                sequentialStorageType = outputStorageType(*mod, base, mod->outputPortCppNames[base]);
            }
            if (!comb && isNonblockingAssignmentKind(expr.kind) && mod->types.count(base)) {
                sequentialStorageType = regTypeFor(sequentialStorageType);
            }
            auto writeNextValue = !scheduledMemoryType(sequentialStorageType) &&
                !comb && isNonblockingAssignmentKind(expr.kind) && mod->types.count(base);
            auto packedArrayWrite = packedArrayElementWriteTarget(*b.left, writeNextValue);
            if (!packedArrayWrite && packedArrayWriteInfo && !writeNextValue) {
                packedArrayWrite = packedArrayWriteInfo;
            }
            auto packedArrayFieldWrite = packedArrayFieldWriteTarget(*b.left, writeNextValue);
            if (packedArrayWrite && b.right->kind == SyntaxKind::ConditionalExpression) {
                rhs = emitConditionalAsType(b.right->as<ConditionalExpressionSyntax>(), packedArrayWrite->leafType);
                rhsConditionalSized = true;
            }
            // A type-parameter array element can have no independently recoverable source width.
            // For replication into a packed array element, the assignment target supplies both
            // the repetition count and exact element width required by SystemVerilog context.
            if (packedArrayWrite && b.right->kind == SyntaxKind::MultipleConcatenationExpression) {
                const auto& replication = b.right->as<MultipleConcatenationExpressionSyntax>();
                auto packedTarget = unwrapRegType(resolveAliasValueType(packedArrayWrite->leafType));
                auto packedArgs = templateArgsFor(packedTarget, "array");
                if (packedArgs.empty()) {
                    packedArgs = templateArgsFor(packedTarget, "std::array");
                }
                if (replication.expression && replication.concatenation &&
                    replication.concatenation->expressions.size() == 1 && packedArgs.size() >= 3 &&
                    trim(packedArgs[2]) == "true") {
                    auto count = emitUntypedNumericExpr(*replication.expression);
                    if (canonicalArrayBound(count) == canonicalArrayBound(packedArgs[1])) {
                        auto value = emitExpr(*replication.concatenation->expressions[0]);
                        auto targetWidth = "cpphdl::type_width<" + packedArrayWrite->leafType + ">()";
                        auto elementWidth = "(" + targetWidth + " / (" + packedArgs[1] + "))";
                        // Materialize the element once and replicate its complete
                        // packed representation. Per-element proxy writes are not
                        // needed for a constant-width SV replication.
                        rhs = "cpphdl::repeat<(std::size_t)(" + packedArgs[1] + "), " +
                            elementWidth + ">(cpphdl::pack_value<" + elementWidth + ">(" + value + "))";
                    }
                }
            }
            auto targetStorageType = unwrapRegType(sequentialStorageType);
            auto lvalueStorageType = mod ? unwrapRegType(expressionStorageType(*mod, lhs)) : std::string();
            auto unbasedTargetType = !lvalueStorageType.empty() ? lvalueStorageType : targetStorageType;
            if (packedArrayWrite) {
                unbasedTargetType = packedArrayWrite->leafType;
            }
            if (!integralStringLiteral(*b.right).empty()) {
                rhs = emitTypedExpr(*b.right, unbasedTargetType);
            }
            if (!packedArrayWrite && lvalueStorageType.empty() && (lhs.find('.') != std::string::npos || lhs.find('[') != std::string::npos) &&
                lhs.find(".bits(") == std::string::npos && lhs.find(".get(") == std::string::npos) {
                unbasedTargetType = "cpphdl::value_type_for_ref_t<decltype(" + lhs + ")>";
            }
            if (auto unbasedValue = emitUnbasedUnsizedAssignmentValue(*b.right, unbasedTargetType);
                !unbasedValue.empty()) {
                rhs = unbasedValue;
            }
            if (!lhsPartSelectWidth.empty() && !rhsConditionalSized && !isUnbasedUnsizedLiteralExpr(*b.right, '0') &&
                !isUnbasedUnsizedLiteralExpr(*b.right, '1')) {
                rhs = logicValueExpr(*b.right, lhsPartSelectWidth, rhs);
            }
            if (!rhsConditionalSized && b.right->kind == SyntaxKind::ConditionalExpression && targetStorageType != "bool" &&
                targetStorageType != "u1" && targetStorageType != "reg<u1>") {
                auto& c = b.right->as<ConditionalExpressionSyntax>();
                auto targetWidth = foldWidth(typeWidth(targetStorageType));
                if (!isNumber(targetWidth)) {
                    auto leftWidth = foldWidth(exprWidth(*c.left));
                    auto rightWidth = foldWidth(exprWidth(*c.right));
                    if (isNumber(leftWidth) && isNumber(rightWidth)) {
                        targetWidth = std::to_string(std::max(std::stoul(leftWidth), std::stoul(rightWidth)));
                    }
                }
                if ((targetStorageType.rfind("logic<", 0) == 0 || targetStorageType.rfind("u<", 0) == 0 ||
                    (targetStorageType.find("::") != std::string::npos && targetStorageType.rfind("array<", 0) != 0))) {
                    rhs = emitConditionalAsType(c, targetStorageType);
                }
                else if (isNumber(targetWidth) && targetWidth != "1") {
                    auto prim = primitiveForWidth(targetWidth);
                    rhs = emitPredicate(*c.predicate) + " ? " + primitiveCast(prim, emitNumericExpr(*c.left)) + " : " + primitiveCast(prim, emitNumericExpr(*c.right));
                }
            }
            if (isPrimitiveWrapperType(targetStorageType)) {
                auto targetWidth = foldWidth(typeWidth(targetStorageType));
                if (isNumber(targetWidth)) {
                    rhs = primitiveCast(primitiveForWidth(targetWidth), emitNumericExpr(*b.right, rhs));
                }
            }
            if (isZeroLiteralExpr(*b.right) && !isUnbasedUnsizedLiteralExpr(*b.right, '0') &&
                (lhs.find('.') != std::string::npos || lhs.find('[') != std::string::npos) &&
                lhs.find(".bits(") == std::string::npos && lhs.find(".get(") == std::string::npos) {
                if (auto zeroRhs = zeroAssignmentRhsForLValue(lhs); !zeroRhs.empty()) {
                    rhs = zeroRhs;
                }
            }
            auto trimmedRhs = trim(rhs);
            if (!targetStorageType.empty() && trimmedRhs.rfind("{.", 0) == 0) {
                rhs = targetStorageType + trimmedRhs;
            }
            auto unpackSvCast = [](const std::string& text) -> std::pair<std::string, std::string> {
                std::string prefix = "cpphdl::sv_cast<";
                size_t pos = text.rfind(prefix, 0) == 0 ? prefix.size() : std::string::npos;
                if (pos == std::string::npos) {
                    prefix = "sv_cast<";
                    pos = text.rfind(prefix, 0) == 0 ? prefix.size() : std::string::npos;
                }
                if (pos == std::string::npos) {
                    return {};
                }
                int angleDepth = 1;
                size_t typeEnd = pos;
                for (; typeEnd < text.size(); ++typeEnd) {
                    if (text[typeEnd] == '<' && typeEnd + 1 < text.size() && text[typeEnd + 1] == '<') {
                        ++typeEnd;
                    }
                    else if (text[typeEnd] == '<') {
                        ++angleDepth;
                    }
                    else if (text[typeEnd] == '>' && --angleDepth == 0) {
                        break;
                    }
                }
                if (typeEnd >= text.size() || typeEnd + 1 >= text.size() || text[typeEnd + 1] != '(') {
                    return {};
                }
                auto target = trim(text.substr(pos, typeEnd - pos));
                size_t argStart = typeEnd + 2;
                int parenDepth = 1;
                size_t argEnd = argStart;
                for (; argEnd < text.size(); ++argEnd) {
                    if (text[argEnd] == '(') {
                        ++parenDepth;
                    }
                    else if (text[argEnd] == ')' && --parenDepth == 0) {
                        break;
                    }
                }
                if (argEnd >= text.size() || trim(text.substr(argEnd + 1)) != "") {
                    return {};
                }
                return {target, trim(text.substr(argStart, argEnd - argStart))};
            };
            auto unpackTemplateCall = [](const std::string& text, const std::string& prefix) -> std::pair<std::string, std::string> {
                if (text.rfind(prefix, 0) != 0) {
                    return {};
                }
                size_t pos = prefix.size();
                int angleDepth = 1;
                size_t typeEnd = pos;
                for (; typeEnd < text.size(); ++typeEnd) {
                    if (text[typeEnd] == '<' && typeEnd + 1 < text.size() && text[typeEnd + 1] == '<') {
                        ++typeEnd;
                    }
                    else if (text[typeEnd] == '<') {
                        ++angleDepth;
                    }
                    else if (text[typeEnd] == '>' && --angleDepth == 0) {
                        break;
                    }
                }
                if (typeEnd >= text.size() || typeEnd + 1 >= text.size() || text[typeEnd + 1] != '(') {
                    return {};
                }
                auto target = trim(text.substr(pos, typeEnd - pos));
                size_t argStart = typeEnd + 2;
                int parenDepth = 1;
                size_t argEnd = argStart;
                for (; argEnd < text.size(); ++argEnd) {
                    if (text[argEnd] == '(') {
                        ++parenDepth;
                    }
                    else if (text[argEnd] == ')' && --parenDepth == 0) {
                        break;
                    }
                }
                if (argEnd >= text.size() || trim(text.substr(argEnd + 1)) != "") {
                    return {};
                }
                return {target, trim(text.substr(argStart, argEnd - argStart))};
            };
            auto packedSourceFromUnpack = [&](const std::string& text) -> std::pair<std::string, std::string> {
                auto outer = unpackTemplateCall(text, "cpphdl::unpack_value<");
                if (outer.first.empty()) {
                    outer = unpackTemplateCall(text, "unpack_value<");
                }
                if (outer.first.empty()) {
                    return {};
                }
                auto inner = unpackTemplateCall(outer.second, "cpphdl::pack_value<");
                if (inner.first.empty()) {
                    inner = unpackTemplateCall(outer.second, "pack_value<");
                }
                if (inner.first.empty()) {
                    return {};
                }
                return {outer.first, inner.second};
            };
            auto assignmentTargetType = [&]() {
                return !lvalueStorageType.empty() ? lvalueStorageType : targetStorageType;
            };
            auto isAggregateTarget = [&](const std::string& type) {
                auto resolved = resolveAliasValueType(type);
                return isAggregateValueType(type) || isAggregateValueType(resolved) ||
                    resolved.rfind("array<", 0) == 0 || resolved.rfind("std::array<", 0) == 0;
            };
            auto repackAggregateForPackedTarget = [&](const std::string& aggregateType, const std::string& value) {
                auto assignTargetType = assignmentTargetType();
                const bool assignTargetPacked = isNumericValueType(assignTargetType) ||
                    isPackedArrayValueType(assignTargetType) ||
                    assignTargetType.rfind("logic<", 0) == 0 ||
                    assignTargetType.rfind("u<", 0) == 0;
                if (!assignTargetType.empty() && assignTargetPacked && isAggregateTarget(aggregateType)) {
                    rhs = "cpphdl::pack_value<cpphdl::type_width<" + assignTargetType + ">()>(" + value + ")";
                    trimmedRhs = trim(rhs);
                    return true;
                }
                return false;
            };
            auto isPackedArrayElementRead = [&](const ExpressionSyntax& source) {
                const ExpressionSyntax* selected = &source;
                while (selected->kind == SyntaxKind::ParenthesizedExpression) {
                    selected = selected->as<ParenthesizedExpressionSyntax>().expression;
                }
                bool bitSelect = false;
                if (selected->kind == SyntaxKind::IdentifierSelectName) {
                    const auto& name = selected->as<IdentifierSelectNameSyntax>();
                    bitSelect = name.selectors.size() == 1 && name.selectors[0] &&
                        name.selectors[0]->selector &&
                        name.selectors[0]->selector->kind == SyntaxKind::BitSelect;
                }
                else if (selected->kind == SyntaxKind::ElementSelectExpression) {
                    const auto& element = selected->as<ElementSelectExpressionSyntax>();
                    bitSelect = element.select && element.select->selector &&
                        element.select->selector->kind == SyntaxKind::BitSelect;
                }
                if (!bitSelect || !mod) {
                    return false;
                }
                auto base = assignedBase(*selected);
                std::string type;
                if (auto it = mod->types.find(base); it != mod->types.end()) {
                    type = it->second;
                }
                else if (auto it = mod->outputPortCppNames.find(base); it != mod->outputPortCppNames.end()) {
                    type = outputStorageType(*mod, base, it->second);
                }
                if (type.empty()) {
                    type = lookupLocalType(base);
                }
                return isPackedArrayValueType(unwrapRegType(resolveAliasValueType(type)));
            };
            if (auto cast = unpackSvCast(trimmedRhs); !cast.first.empty()) {
                repackAggregateForPackedTarget(cast.first, cast.second);
            }
            if (auto packed = packedSourceFromUnpack(trimmedRhs); !packed.first.empty()) {
                repackAggregateForPackedTarget(packed.first, packed.second);
            }
            if (trim(rhs).rfind("cpphdl::pack_value<", 0) != 0 && isPackedArrayElementRead(*b.right)) {
                auto assignTargetType = assignmentTargetType();
                const bool assignTargetPacked = isNumericValueType(assignTargetType) ||
                    assignTargetType.rfind("logic<", 0) == 0 || assignTargetType.rfind("u<", 0) == 0;
                if (!assignTargetType.empty() && assignTargetPacked) {
                    rhs = "cpphdl::pack_value<cpphdl::type_width<" + assignTargetType + ">()>(" + rhs + ")";
                    trimmedRhs = trim(rhs);
                }
            }
            if (trim(rhs).rfind("cpphdl::pack_value<", 0) != 0) {
                auto sourceType = unwrapRegType(resolveAliasValueType(exprType(*b.right)));
                if (!sourceType.empty() && isAggregateTarget(sourceType)) {
                    repackAggregateForPackedTarget(sourceType, rhs);
                }
            }
            if (!targetStorageType.empty() && isPackedArrayValueType(targetStorageType) &&
                lhs.find('[') == std::string::npos && lhs.find('.') == std::string::npos &&
                lhs.find(".bits(") == std::string::npos && lhs.find(".get(") == std::string::npos &&
                !isUnbasedUnsizedLiteralExpr(*b.right, '0') && !isUnbasedUnsizedLiteralExpr(*b.right, '1') &&
                trimmedRhs.rfind("cpphdl::pack_value<", 0) != 0 &&
                trimmedRhs.rfind("cpphdl::unpack_value<", 0) != 0 &&
                trimmedRhs.rfind("cpphdl::sv_cast<", 0) != 0) {
                auto sourceStorageType = exprType(*b.right);
                if (sourceStorageType.empty() || !sameArrayValueShape(targetStorageType, sourceStorageType)) {
                    rhs = "cpphdl::pack_value<cpphdl::type_width<" + targetStorageType + ">()>(" + rhs + ")";
                }
            }
            else if (!targetStorageType.empty() && isUnpackedArrayValueType(targetStorageType) &&
                lhs.find('[') == std::string::npos && lhs.find('.') == std::string::npos &&
                lhs.find(".bits(") == std::string::npos && lhs.find(".get(") == std::string::npos &&
                !isUnbasedUnsizedLiteralExpr(*b.right, '0') && !isUnbasedUnsizedLiteralExpr(*b.right, '1') &&
                trimmedRhs.rfind("cpphdl::unpack_value<", 0) != 0 &&
                trimmedRhs.rfind("cpphdl::sv_cast<", 0) != 0) {
                auto sourceStorageType = exprType(*b.right);
                if (sourceStorageType.empty() || !sameArrayValueShape(targetStorageType, sourceStorageType)) {
                    rhs = "cpphdl::unpack_value<" + targetStorageType + ">(cpphdl::pack_value<cpphdl::type_width<" +
                        targetStorageType + ">()>(" + rhs + "))";
                }
            }
            // Addressable packed aggregates use an unpacked C++ array so element fields remain accessible.
            // Whole-array bit conversion would use the C++ object size as its stride instead of the SV width.
            // Equal-count SV replication is exact and width-safe when assigned one element at a time.
            if (b.right->kind == SyntaxKind::MultipleConcatenationExpression &&
                isUnpackedArrayValueType(targetStorageType) &&
                lhs.find('[') == std::string::npos && lhs.find('.') == std::string::npos) {
                const auto& replication = b.right->as<MultipleConcatenationExpressionSyntax>();
                auto targetArgs = templateArgsFor(resolveAliasValueType(targetStorageType), "array");
                if (targetArgs.empty()) {
                    targetArgs = templateArgsFor(resolveAliasValueType(targetStorageType), "std::array");
                }
                if (replication.expression && replication.concatenation &&
                    replication.concatenation->expressions.size() == 1 && targetArgs.size() >= 2) {
                    auto count = emitUntypedNumericExpr(*replication.expression);
                    if (canonicalArrayBound(count) == canonicalArrayBound(targetArgs[1])) {
                        auto value = emitExpr(*replication.concatenation->expressions[0]);
                        return "([&]() { auto __cpphdl_repeated_value = " + value +
                            "; for (std::size_t __cpphdl_i = 0; __cpphdl_i < (std::size_t)(" +
                            targetArgs[1] + "); ++__cpphdl_i) { " + lhs +
                            "[__cpphdl_i] = __cpphdl_repeated_value; } }())";
                    }
                }
            }
            if (packedArrayWrite) {
                if (b.right->kind == SyntaxKind::ConditionalExpression) {
                    rhs = emitConditionalAsType(b.right->as<ConditionalExpressionSyntax>(), packedArrayWrite->leafType);
                }
                return packedArrayWrite->target + " = " + rhs;
            }
            if (packedArrayFieldWrite) {
                return "{\nauto __cpphdl_elem = cpphdl::unpack_value<" +
                    packedArrayFieldWrite->elementType + ">(cpphdl::pack_value<cpphdl::type_width<" +
                    packedArrayFieldWrite->elementType + ">()>(" + packedArrayFieldWrite->target +
                    "));\n__cpphdl_elem." + packedArrayFieldWrite->field + " = " + rhs + ";\n" +
                    packedArrayFieldWrite->target + " = __cpphdl_elem;\n}";
            }
            if (isNonblockingAssignmentKind(expr.kind) && scheduledMemoryType(sequentialStorageType) &&
                !base.empty() && lhs == base) {
                auto args = memoryArgs(sequentialStorageType);
                if (args.size() == 3) {
                    if (isUnbasedUnsizedLiteralExpr(*b.right, '0')) {
                        return "([&]() { for (uint64_t __cpphdl_mem_i = 0; __cpphdl_mem_i < (uint64_t)(" +
                            args[2] + "); ++__cpphdl_mem_i) { " + base +
                            "[__cpphdl_mem_i] = 0; } }())";
                    }
                    if (trim(args[1]) == "1") {
                        return "([&]() { auto __cpphdl_mem_next = " + rhs +
                            "; for (uint64_t __cpphdl_mem_i = 0; __cpphdl_mem_i < (uint64_t)(" +
                            args[2] + "); ++__cpphdl_mem_i) { auto __cpphdl_mem_row = " + base +
                            ".pending(__cpphdl_mem_i); __cpphdl_mem_row[0] = __cpphdl_mem_next[__cpphdl_mem_i]; " +
                            base + "[__cpphdl_mem_i] = __cpphdl_mem_row; } }())";
                    }
                    return "([&]() { auto __cpphdl_mem_next = " + rhs +
                        "; for (uint64_t __cpphdl_mem_i = 0; __cpphdl_mem_i < (uint64_t)(" +
                        args[2] + "); ++__cpphdl_mem_i) { " + base +
                        "[__cpphdl_mem_i] = __cpphdl_mem_next[__cpphdl_mem_i]; } }())";
                }
            }
            if (scheduledMemoryType(sequentialStorageType) && !base.empty() &&
                lhs.rfind(base + "[", 0) == 0) {
                const auto open = base.size();
                int depth = 0;
                size_t close = std::string::npos;
                for (size_t i = open; i < lhs.size(); ++i) {
                    if (lhs[i] == '[') {
                        ++depth;
                    }
                    else if (lhs[i] == ']' && --depth == 0) {
                        close = i;
                        break;
                    }
                }
                if (close != std::string::npos && close + 1 < lhs.size()) {
                    const auto row = lhs.substr(0, close + 1);
                    const auto index = lhs.substr(open + 1, close - open - 1);
                    auto suffix = lhs.substr(close + 1);
                    if (scalarMemory(sequentialStorageType) &&
                        !suffix.empty() && suffix.front() == '.' &&
                        suffix.rfind(".bits(", 0) != 0 &&
                        suffix.rfind("[0]", 0) != 0) {
                        suffix = "[0]" + suffix;
                    }
                    return "([&]() { auto __cpphdl_mem_row = " + base + ".pending(" + index +
                        "); __cpphdl_mem_row" + suffix + " = " + rhs + "; " + row +
                        " = __cpphdl_mem_row; }())";
                }
            }
            if (writeNextValue) {
                if (b.left->kind == SyntaxKind::ElementSelectExpression || lhs.find('[') != std::string::npos ||
                    lhs.find('.') != std::string::npos || lhs.find(".bits(") != std::string::npos) {
                    lhs.replace(0, base.size(), base + "._next");
                }
                else {
                    lhs += "._next";
                }
            }
            return emitCheckedArrayAssignment(lhs, rhs, *b.left);
        }
        return emitExpr(expr);
    }

    std::string constantType(const std::string& name) const
    {
        if (!mod) {
            return "";
        }
        for (auto& c : mod->constants) {
            auto text = trim(c.second);
            auto eq = text.find('=');
            auto cname = trim(eq == std::string::npos ? text : text.substr(0, eq));
            if (cname == name) {
                return c.first;
            }
        }
        return "";
    }

    std::string emitSelectedAggregateMemberRead(const ExpressionSyntax& selected, const std::string& field)
    {
        const bool debug = std::getenv("HDLCPP_DEBUG_ARRAY_MEMBER_READ") != nullptr;
        if (debug) {
            std::cerr << "HDLCPP_ARRAY_MEMBER candidate=" << selected.toString() << "." << field
                      << " left-kind=" << static_cast<int>(selected.kind) << "\n";
        }
        std::function<bool(const ExpressionSyntax&)> hasElementSelect = [&](const ExpressionSyntax& expr) -> bool {
            if (expr.kind == SyntaxKind::IdentifierSelectName) {
                auto& name = expr.as<IdentifierSelectNameSyntax>();
                return !name.selectors.empty();
            }
            if (expr.kind == SyntaxKind::ElementSelectExpression) {
                return true;
            }
            if (expr.kind == SyntaxKind::ParenthesizedExpression) {
                return hasElementSelect(*expr.as<ParenthesizedExpressionSyntax>().expression);
            }
            if (expr.kind == SyntaxKind::MemberAccessExpression) {
                return hasElementSelect(*expr.as<MemberAccessExpressionSyntax>().left);
            }
            return false;
        };

        if (!hasElementSelect(selected)) {
            if (debug) {
                std::cerr << "HDLCPP_ARRAY_MEMBER reject=no-element-select\n";
            }
            return {};
        }
        auto selectedBase = assignedBase(selected);
        if (mod && (selected.kind == SyntaxKind::IdentifierSelectName ||
                    selected.kind == SyntaxKind::ElementSelectExpression)) {
            for (const auto& port : mod->ports) {
                if (port.direction != "input" || port.isInterface ||
                    port.name.find("__field_") != std::string::npos) {
                    continue;
                }
                std::string svPort = port.name;
                for (const auto& mapped : mod->portCppNames) {
                    if (mapped.second == port.name) {
                        svPort = mapped.first;
                        break;
                    }
                }
                if (selectedBase != svPort && selectedBase != port.name) {
                    continue;
                }
                auto base = emitMemberBaseExpr(selected);
                auto accesses = hdlcpp::projectedMemberAccesses(
                    base + "." + field, port.name + "()");
                if (accesses.size() != 1 || accesses.front().field != field) {
                    continue;
                }
                auto& projection = ensureInputFieldProjection(*mod, port, svPort, field);
                if (!projection.projectedType.empty()) {
                    return projection.projectedCppPort + "()" + accesses.front().indices;
                }
            }
        }
        if (debug && mod) {
            std::cerr << "HDLCPP_ARRAY_MEMBER base=" << selectedBase
                      << " variable=" << mod->varNames.count(selectedBase)
                      << " method=" << mod->combMethodByBase.count(selectedBase)
                      << " pending=" << mod->pendingCombByBase.count(selectedBase)
                      << " comb=" << mod->combAssignedVars.count(selectedBase)
                      << " assign=" << mod->assignDrivenVars.count(selectedBase) << "\n";
        }
        // Register selected internal fields from the SV AST before packed proxy
        // materialization hides the source behind pack/unpack calls. The emit pass
        // later extracts this field into its own on-demand comb method.
        auto selectedStorageType = mod && mod->types.count(selectedBase)
            ? unwrapRegType(mod->types.at(selectedBase)) : std::string{};
        const bool selectedStorageIsMemory = !selectedStorageType.empty() &&
            scheduledMemoryType(selectedStorageType);
        if (mod && !selectedBase.empty() && !selectedStorageIsMemory &&
            (mod->varNames.count(selectedBase) ||
             mod->combMethodByBase.count(selectedBase) ||
             mod->pendingCombByBase.count(selectedBase) ||
             mod->combAssignedVars.count(selectedBase) ||
             mod->assignDrivenVars.count(selectedBase))) {
            auto baseMethod = selectedBase + "_comb_func";
            if (auto method = mod->combMethodByBase.find(selectedBase);
                method != mod->combMethodByBase.end() && method->second < mod->methods.size()) {
                baseMethod = mod->methods[method->second].name;
            }
            auto base = emitMemberBaseExpr(selected);
            auto accesses = hdlcpp::projectedMemberAccesses(base + "." + field,
                                                            baseMethod + "()");
            if (accesses.empty()) {
                accesses = hdlcpp::projectedMemberAccesses(base + "." + field,
                                                           selectedBase);
            }
            if (accesses.size() == 1 && accesses.front().field == field) {
                auto sourceType = mod->types.find(selectedBase);
                if (sourceType == mod->types.end() ||
                    !knownAggregateRejectsFieldPath(*mod, sourceType->second, field)) {
                    mod->requestedCombFields.insert({selectedBase, field});
                    // Keep the source read until the containing comb is known.
                    // A blocking update may read this field between writes; an
                    // eager projected getter would supply its final value instead.
                    // Late binding can project external reads without replacing
                    // reads of the comb's own partially updated aggregate.
                }
            }
        }
        if (mod && !selectedBase.empty()) {
            auto typeIt = mod->types.find(selectedBase);
            if (typeIt != mod->types.end() && scheduledMemoryType(typeIt->second) &&
                scalarMemory(typeIt->second)) {
                bool directElementSelect = false;
                if (selected.kind == SyntaxKind::IdentifierSelectName) {
                    auto& name = selected.as<IdentifierSelectNameSyntax>();
                    directElementSelect = name.selectors.size() == 1;
                }
                else if (selected.kind == SyntaxKind::ElementSelectExpression) {
                    auto& element = selected.as<ElementSelectExpressionSyntax>();
                    directElementSelect = element.left &&
                        element.left->kind == SyntaxKind::IdentifierName;
                }
                if (directElementSelect) {
                    return emitMemberBaseExpr(selected) + "[0]." + field;
                }
            }
        }
        auto elementType = unwrapRegType(resolveAliasValueType(exprType(selected)));
        if (mod) {
            auto selectedType = mod->types.find(selectedBase);
            if (selectedType != mod->types.end()) {
                auto containerType = unwrapRegType(resolveAliasValueType(selectedType->second));
                auto arrayArgs = templateArgsFor(containerType, "array");
                if (!arrayArgs.empty() &&
                    (arrayArgs.size() < 3 || trim(arrayArgs.back()) != "true")) {
                    return {};
                }
            }
        }
        auto width = foldWidth(resolvedTypeWidth(elementType));
        if (debug) {
            std::cerr << "HDLCPP_ARRAY_MEMBER element-type=" << elementType
                      << " width=" << width << "\n";
        }
        // A type-parameter element can have no foldable width in the generic module.
        // C++HDL's type_width<T>() remains valid after specialization, so materialize
        // the packed proxy whenever its element type is known instead of emitting `.field`.
        if (elementType.empty()) {
            return {};
        }
        auto base = emitMemberBaseExpr(selected);
        return "(cpphdl::unpack_value<" + elementType +
            ">(cpphdl::pack_value<cpphdl::type_width<" + elementType +
            ">()>(" + base + ")))." + field;
    }

    std::string emitSelectedAggregateMemberRead(const MemberAccessExpressionSyntax& member)
    {
        return emitSelectedAggregateMemberRead(*member.left, cppIdent(tok(member.name)));
    }

    std::string emitLValue(const ExpressionSyntax& expr)
    {
        if (expr.kind == SyntaxKind::IdentifierName) {
            auto name = tok(expr.as<IdentifierNameSyntax>().identifier);
            if (mod->outputPortCppNames.count(name)) {
                return name;
            }
            if (mod->portCppNames.count(name)) {
                return mod->portCppNames[name];
            }
            return name;
        }
        if (expr.kind == SyntaxKind::IdentifierSelectName) {
            auto& n = expr.as<IdentifierSelectNameSyntax>();
            auto base = tok(n.identifier);
            auto s = mod->outputPortCppNames.count(base) ? base :
                (mod->portCppNames.count(base) ? mod->portCppNames[base] : base);
            auto key = base;
            auto memorySelect = mod->types.count(base) && memoryLikeType(mod->types[base]);
            auto memoryScalar = memorySelect && scalarMemory(mod->types[base]);
            auto currentType = mod->types.count(base) ? unwrapRegType(mod->types[base]) : std::string();
            auto arrayArgsForType = [&](const std::string& type) {
                auto args = templateArgsFor(type, "array");
                if (args.empty()) {
                    args = templateArgsFor(type, "std::array");
                }
                return args;
            };
            size_t arrayLevel = 0;
            for (auto sel : n.selectors) {
                auto baseType = mod->types.count(base) ? mod->types[base] : lookupLocalType(base);
                auto integralBase = loopVars.count(base) || baseType == "bool" ||
                    baseType == "unsigned" || baseType == "u32" || baseType == "uint32_t" ||
                    baseType == "u64" || baseType == "uint64_t";
                if (integralBase && sel->selector && sel->selector->kind == SyntaxKind::BitSelect) {
                    auto index = emitNumericExpr(*sel->selector->as<BitSelectSyntax>().expr);
                    s = "logic<1>((((uint64_t)(" + s + ")) >> (unsigned)(" + index + ")) & 1ull)";
                    key = emitSelectOn(key, *sel, true);
                    currentType.clear();
                    memorySelect = false;
                    memoryScalar = false;
                    continue;
                }
                auto currentArrayArgs = arrayArgsForType(currentType);
                if (!currentArrayArgs.empty() && sel->selector &&
                    sel->selector->kind == SyntaxKind::BitSelect) {
                    auto index = arrayIndexExpr(base, arrayLevel, *sel->selector->as<BitSelectSyntax>().expr);
                    s += "[(unsigned)(" + index + ")]";
                    key = emitSelectOn(key, *sel, true);
                    currentType = currentArrayArgs.size() >= 2 ? currentArrayArgs[0] : std::string();
                    ++arrayLevel;
                    memorySelect = !currentType.empty() && memoryLikeType(currentType);
                    memoryScalar = memorySelect && scalarMemory(currentType);
                    continue;
                }
                currentArrayArgs = arrayArgsForType(currentType);
                if (!currentArrayArgs.empty() && sel->selector &&
                    RangeSelectSyntax::isKind(sel->selector->kind)) {
                    auto& r = sel->selector->as<RangeSelectSyntax>();
                    auto left = arrayIndexExpr(base, arrayLevel, emitIndexExpr(*r.left));
                    auto right = arrayIndexExpr(base, arrayLevel, emitIndexExpr(*r.right));
                    s = emitBitsCall(s, left, right);
                    key = emitSelectOn(key, *sel, true);
                    currentType = currentArrayArgs.size() >= 2 ? currentArrayArgs[0] : std::string();
                    ++arrayLevel;
                    memorySelect = !currentType.empty() && memoryLikeType(currentType);
                    memoryScalar = memorySelect && scalarMemory(currentType);
                    continue;
                }
                s = emitSelectOn(s, *sel, true, memorySelect, memoryScalar);
                key = emitSelectOn(key, *sel, true);
                currentArrayArgs = arrayArgsForType(currentType);
                if (!currentArrayArgs.empty() && sel->selector &&
                    sel->selector->kind == SyntaxKind::BitSelect) {
                    currentType = currentArrayArgs.size() >= 2 ? currentArrayArgs[0] : std::string();
                    ++arrayLevel;
                }
                else {
                    currentType.clear();
                }
                memorySelect = false;
                memoryScalar = false;
            }
            return s;
        }
        if (expr.kind == SyntaxKind::ScopedName) {
            auto& scoped = expr.as<ScopedNameSyntax>();
            if (tok(scoped.separator) == ".") {
                std::string member;
                std::vector<const ElementSelectSyntax*> selectors;
                if (scoped.right->kind == SyntaxKind::IdentifierName) {
                    member = cppIdent(tok(scoped.right->as<IdentifierNameSyntax>().identifier));
                }
                else if (scoped.right->kind == SyntaxKind::IdentifierSelectName) {
                    auto& right = scoped.right->as<IdentifierSelectNameSyntax>();
                    member = cppIdent(tok(right.identifier));
                    for (auto select : right.selectors) {
                        selectors.push_back(select);
                    }
                }
                if (!member.empty()) {
                    auto& left = scoped.left->as<ExpressionSyntax>();
                    auto parentType = exprType(left);
                    auto parent = emitLValue(left);
                    auto value = parent + "." + member;
                    auto lowerBounds = fieldLowerBoundsFor(parentType, member);
                    if (selectors.empty()) {
                        return value;
                    }
                    if (lowerBounds.empty()) {
                        return replaceKeywordMemberAccess(parent + "." +
                            replaceRawRangeSelects(exprText(scoped.right->toString())));
                    }
                    return emitTypedSelectChain(value, member,
                                                fieldTypeFor(parentType, member), selectors, true,
                                                lowerBounds);
                }
            }
        }
        if (expr.kind == SyntaxKind::ElementSelectExpression) {
            auto& e = expr.as<ElementSelectExpressionSyntax>();
            if (e.left->kind == SyntaxKind::IdentifierName) {
                auto baseName = tok(e.left->as<IdentifierNameSyntax>().identifier);
                if (e.select && e.select->selector && RangeSelectSyntax::isKind(e.select->selector->kind) &&
                    (loopVars.count(baseName) || (mod && mod->types.count(baseName) &&
                     (mod->types[baseName] == "unsigned" || mod->types[baseName] == "u32" ||
                      mod->types[baseName] == "uint32_t" || mod->types[baseName] == "u64" ||
                      mod->types[baseName] == "uint64_t")))) {
                    auto& r = e.select->selector->as<RangeSelectSyntax>();
                    auto width = foldWidth(selectWidth(*e.select));
                    if (width.empty()) {
                        width = "64";
                    }
                    auto first = emitNumericExpr(*r.right);
                    auto value = "((" + emitNumericExpr(*e.left) + ") >> (unsigned)(" + first + "))";
                    if (isNumber(width) && std::stoul(width) < 64) {
                        value = "(" + value + " & ((1ull << " + width + ") - 1ull))";
                    }
                    return "logic<" + width + ">(" + value + ")";
                }
                auto ctype = constantType(baseName);
                auto width = foldWidth(typeWidth(ctype));
                if (!width.empty() && ctype.rfind("logic<", 0) == 0) {
                    return emitSelectOn("logic<" + width + ">(" + baseName + ")", *e.select, false);
                }
                auto localType = lookupLocalType(baseName);
                if (e.select && e.select->selector && e.select->selector->kind == SyntaxKind::BitSelect &&
                    (localType == "bool" || localType == "unsigned" || localType == "u32" ||
                     localType == "uint32_t" || localType == "u64" || localType == "uint64_t")) {
                    auto index = emitNumericExpr(*e.select->selector->as<BitSelectSyntax>().expr);
                    return "logic<1>(((" + emitNumericExpr(*e.left) + ") >> (unsigned)(" + index + ")) & 1ull)";
                }
            }
            auto base = assignedBase(*e.left);
            if (mod->types.count(base) && memoryLikeType(mod->types[base]) && e.select->selector &&
                e.select->selector->kind == SyntaxKind::BitSelect) {
                return emitMemoryRowAccess(base, emitLValue(*e.left), *e.select->selector->as<BitSelectSyntax>().expr);
            }
            auto baseArrayArgsForType = [&](const std::string& type) {
                auto args = templateArgsFor(type, "array");
                if (args.empty()) {
                    args = templateArgsFor(type, "std::array");
                }
                return args;
            };
            if (mod->types.count(base) && !baseArrayArgsForType(unwrapRegType(mod->types[base])).empty() &&
                e.select && e.select->selector && e.select->selector->kind == SyntaxKind::BitSelect) {
                auto index = arrayIndexExpr(base, 0, *e.select->selector->as<BitSelectSyntax>().expr);
                return emitLValue(*e.left) + "[(unsigned)(" + index + ")]";
            }
            if (mod->types.count(base) && !baseArrayArgsForType(unwrapRegType(mod->types[base])).empty() &&
                e.select && e.select->selector && RangeSelectSyntax::isKind(e.select->selector->kind)) {
                auto& r = e.select->selector->as<RangeSelectSyntax>();
                auto left = arrayIndexExpr(base, 0, emitIndexExpr(*r.left));
                auto right = arrayIndexExpr(base, 0, emitIndexExpr(*r.right));
                return emitBitsCall(emitLValue(*e.left), left, right);
            }
            return emitSelectOn(emitLValue(*e.left), *e.select, false);
        }
        if (expr.kind == SyntaxKind::MemberAccessExpression) {
            auto& e = expr.as<MemberAccessExpressionSyntax>();
            return emitLValue(*e.left) + "." + cppIdent(tok(e.name));
        }
        return replaceKeywordMemberAccess(replaceRawRangeSelects(exprText(expr.toString())));
    }

    std::string unsignedConstantOperand(const ExpressionSyntax& expr, bool index = false)
    {
        if (expr.kind == SyntaxKind::ParenthesizedExpression) {
            auto value = unsignedConstantOperand(*expr.as<ParenthesizedExpressionSyntax>().expression, index);
            return value.empty() ? value : "(" + value + ")";
        }
        if (expr.kind == SyntaxKind::IdentifierName && mod) {
            const auto name = tok(expr.as<IdentifierNameSyntax>().identifier);
            if (!lookupLocalType(name).empty() || lookupGenerateLocalExpr(name)) {
                return {};
            }
            auto type = constexprType(constantType(name));
            for (const auto& param : mod->params) {
                if (templateParamName(param) == name) {
                    type = templateParamValueType(param);
                    break;
                }
            }
            const unsigned nativeWidth = type == "unsigned" || type == "uint32_t" ? 32 :
                                         type == "uint64_t" ? 64 : 0;
            const auto width = foldWidth(exprWidth(expr));
            if (nativeWidth && isNumber(width) && std::stoul(width) == nativeWidth) {
                // A native unsigned constant is already bounded by its declared
                // width. Keep widening when arithmetic needs uint64_t, but an
                // index/template argument can use the named constant directly.
                auto value = cppIdent(name);
                return index || nativeWidth == 64 ? value : "uint64_t(" + value + ")";
            }
        }
        auto literal = trim(expr.toString());
        literal.erase(std::remove(literal.begin(), literal.end(), '_'), literal.end());
        uint64_t value = 0;
        if (isDecimalText(literal) && parseCppIntegralLiteral(literal, value)) {
            const auto width = foldWidth(exprWidth(expr));
            if (isNumber(width)) {
                const auto bits = std::stoul(width);
                if (bits == 64 || (bits > 0 && bits < 64 && value < (uint64_t(1) << bits))) {
                    // Preserve the numeric emitter's unsigned 64-bit arithmetic
                    // without casting and masking a literal that already fits.
                    return std::to_string(value) + "ull";
                }
            }
        }
        if (BinaryExpressionSyntax::isKind(expr.kind)) {
            const auto& binary = expr.as<BinaryExpressionSyntax>();
            const auto op = tok(binary.operatorToken);
            if (op == "+" || op == "-" || op == "*" || op == "/" || op == "%") {
                // The right operand is uint64_t, so the usual arithmetic
                // conversions already widen a narrower left operand.
                auto left = unsignedConstantOperand(*binary.left, true);
                auto right = unsignedConstantOperand(*binary.right);
                if (!left.empty() && !right.empty()) {
                    return "(" + left + " " + op + " " + right + ")";
                }
            }
        }
        return {};
    }

    std::string emitUntypedNumericExpr(const ExpressionSyntax& expr)
    {
        if (auto literal = integralStringLiteral(expr); !literal.empty()) {
            return literal;
        }
        if (auto value = unsignedConstantOperand(expr); !value.empty()) {
            return value;
        }
        if (expr.kind == SyntaxKind::ScopedName) {
            auto& scoped = expr.as<ScopedNameSyntax>();
            auto right = trim(exprText(scoped.right->toString()));
            bool simpleRight = !right.empty() &&
                std::all_of(right.begin(), right.end(), [](char ch) {
                    return std::isalnum(static_cast<unsigned char>(ch)) || ch == '_';
                });
            if (tok(scoped.separator) == "." && simpleRight) {
                auto member = cppIdent(right);
                auto selected = emitSelectedAggregateMemberRead(*scoped.left, member);
                return selected.empty() ? emitMemberBaseExpr(*scoped.left) + "." + member : selected;
            }
        }
        if (expr.kind == SyntaxKind::ParenthesizedExpression) {
            return "(" + emitUntypedNumericExpr(*expr.as<ParenthesizedExpressionSyntax>().expression) + ")";
        }
        if (expr.kind == SyntaxKind::ConcatenationExpression) {
            auto& c = expr.as<ConcatenationExpressionSyntax>();
            if (c.expressions.size() == 1) {
                return emitUntypedNumericExpr(*c.expressions[0]);
            }
            return emitNumericExpr(expr);
        }
        if (expr.kind == SyntaxKind::MultipleConcatenationExpression) {
            auto repeated = emitNumericReplication(expr.as<MultipleConcatenationExpressionSyntax>());
            if (!repeated.empty()) {
                return repeated;
            }
            return emitNumericExpr(expr);
        }
        if (BinaryExpressionSyntax::isKind(expr.kind)) {
            auto& b = expr.as<BinaryExpressionSyntax>();
            auto op = tok(b.operatorToken);
            if (op == "<<<") {
                op = "<<";
            }
            else if (op == ">>>") {
                op = ">>";
            }
            if (op == "**") {
                auto left = emitUntypedNumericExpr(*b.left);
                auto right = emitUntypedNumericExpr(*b.right);
                auto simpleLeft = stripParens(left);
                auto rawLeft = trim(exprText(b.left->toString()));
                if (simpleLeft == "2" || simpleLeft == "2u" || simpleLeft == "2ull" || rawLeft == "2") {
                    return "(1ull << (unsigned)(" + right + "))";
                }
                return "pow(" + left + ", " + right + ")";
            }
            auto left = emitUntypedNumericExpr(*b.left);
            auto rhs = emitUntypedNumericExpr(*b.right);
            if (op == "~^" || op == "^~") {
                return numericBitwiseNotExpr("(" + left + " ^ " + rhs + ")", foldWidth(exprWidth(expr)));
            }
            if (op == "<<" || op == ">>") {
                if (auto packed = packedValueExpr(*b.left, emitExpr(*b.left)); !packed.empty()) {
                    left = packed;
                }
                rhs = "(unsigned)(" + rhs + ")";
            }
            return left + " " + op + " " + rhs;
        }
        if (PrefixUnaryExpressionSyntax::isKind(expr.kind)) {
            auto& u = expr.as<PrefixUnaryExpressionSyntax>();
            auto op = tok(u.operatorToken);
            if (op == "|" || op == "~|" || op == "&" || op == "~&" || op == "^" || op == "~^" || op == "^~") {
                return emitExpr(expr);
            }
            auto operand = emitNumericExpr(*u.operand);
            if (op == "~") {
                auto width = bitwiseExprWidth(*u.operand);
                if (width.empty()) {
                    width = foldWidth(exprWidth(*u.operand));
                }
                if (!width.empty() && width != "1") {
                    return "(uint64_t)(logic<" + width + ">(~(" + logicValueExpr(*u.operand, width) + ")))";
                }
                return numericBitwiseNotExpr(operand, width);
            }
            if (op == "+" || op == "-") {
                return op + "(" + operand + ")";
            }
            return op + emitUntypedNumericExpr(*u.operand);
        }
        if (expr.kind == SyntaxKind::ConditionalExpression) {
            auto& c = expr.as<ConditionalExpressionSyntax>();
            return emitPredicate(*c.predicate) + " ? " + emitUntypedNumericExpr(*c.left) + " : " + emitUntypedNumericExpr(*c.right);
        }
        if (expr.kind == SyntaxKind::InvocationExpression) {
            auto& i = expr.as<InvocationExpressionSyntax>();
            auto rawCallee = invocationCalleeRaw(i);
            if (rawCallee == "$signed" || rawCallee == "$unsigned") {
                return emitSystemSignednessCast(i, rawCallee);
            }
            auto callee = exprText(i.left->toString());
            if (auto qualifiedCalls = configuredTextMap("HDLCPP_QUALIFIED_CALLS"); qualifiedCalls.count(callee)) {
                callee = qualifiedCalls[callee];
            }
            if (callee == "$bits") {
                return emitSystemBitsValue(i);
            }
            if (callee == "$high") {
                return emitSystemHighValue(i);
            }
            if (callee == "$isunknown") {
                return emitSystemIsUnknownValue(i);
            }
            return callee + (i.arguments ? emitUntypedNumericArgumentList(*i.arguments) : "()");
        }
        if (expr.kind == SyntaxKind::MemberAccessExpression) {
            auto& m = expr.as<MemberAccessExpressionSyntax>();
            if (auto packedRead = emitSelectedAggregateMemberRead(m); !packedRead.empty()) {
                return packedRead;
            }
            return emitLValue(*m.left) + "." + cppIdent(tok(m.name));
        }
        auto emitted = emitExpr(expr);
        auto width = foldWidth(exprWidth(expr));
        if (!width.empty()) {
            return emitNumericExpr(expr, emitted);
        }
        return emitted;
    }

    std::string emitIndexExpr(const ExpressionSyntax& expr)
    {
        if (auto value = unsignedConstantOperand(expr, true); !value.empty()) {
            return value;
        }
        return "(uint64_t)(" + emitUntypedNumericExpr(expr) + ")";
    }

    std::string emitMemoryRowAccess(const std::string& memoryName, const std::string& baseExpr, const ExpressionSyntax& indexExpr)
    {
        return baseExpr + "[(unsigned)(" + emitIndexExpr(indexExpr) + ")]";
    }

    bool primitiveCastableExpr(const ExpressionSyntax& expr)
    {
        auto w = foldWidth(exprWidth(expr));
        if (!isNumber(w)) {
            return false;
        }
        auto text = trim(expr.toString());
        if (!text.empty() && (std::isdigit(static_cast<unsigned char>(text[0])) || text[0] == '\'')) {
            return true;
        }
        if (expr.kind == SyntaxKind::ConditionalExpression) {
            auto& c = expr.as<ConditionalExpressionSyntax>();
            return primitiveCastableExpr(*c.left) && primitiveCastableExpr(*c.right);
        }
        if (BinaryExpressionSyntax::isKind(expr.kind) ||
            PrefixUnaryExpressionSyntax::isKind(expr.kind) ||
            expr.kind == SyntaxKind::ConcatenationExpression ||
            expr.kind == SyntaxKind::MultipleConcatenationExpression ||
            expr.kind == SyntaxKind::InvocationExpression) {
            return true;
        }
        auto base = assignedBase(expr);
        if (mod && !base.empty() && mod->types.count(base)) {
            auto type = mod->types[base];
            while (type.rfind("array<", 0) == 0 || type.rfind("std::array<", 0) == 0) {
                auto args = templateArgsFor(type, type.rfind("std::array<", 0) == 0 ? "std::array" : "array");
                if (args.size() != 2) {
                    break;
                }
                type = args[0];
            }
            return !typeWidth(type).empty();
        }
        return false;
    }

    bool targetCastableExpr(const ExpressionSyntax& expr)
    {
        auto w = foldWidth(exprWidth(expr));
        if (w.empty()) {
            return false;
        }
        auto text = trim(expr.toString());
        if (!text.empty() && (std::isdigit(static_cast<unsigned char>(text[0])) || text[0] == '\'')) {
            return true;
        }
        if (expr.kind == SyntaxKind::ConditionalExpression) {
            auto& c = expr.as<ConditionalExpressionSyntax>();
            return targetCastableExpr(*c.left) && targetCastableExpr(*c.right);
        }
        if (BinaryExpressionSyntax::isKind(expr.kind) ||
            PrefixUnaryExpressionSyntax::isKind(expr.kind) ||
            expr.kind == SyntaxKind::ConcatenationExpression ||
            expr.kind == SyntaxKind::MultipleConcatenationExpression ||
            expr.kind == SyntaxKind::InvocationExpression) {
            return true;
        }
        auto base = assignedBase(expr);
        if (mod && !base.empty() && mod->types.count(base)) {
            auto type = mod->types[base];
            while (type.rfind("array<", 0) == 0 || type.rfind("std::array<", 0) == 0) {
                auto args = templateArgsFor(type, type.rfind("std::array<", 0) == 0 ? "std::array" : "array");
                if (args.size() != 2) {
                    break;
                }
                type = args[0];
            }
            return !typeWidth(type).empty();
        }
        return false;
    }

    bool isZeroLiteralExpr(const ExpressionSyntax& expr)
    {
        auto text = trim(exprText(expr.toString()));
        return text == "0" || text == "0b0" || text == "0x0";
    }

    std::string emitConditionalForLValue(const ConditionalExpressionSyntax& c, const ExpressionSyntax& lhsExpr, const std::string& lhs)
    {
        auto base = assignedBase(lhsExpr);
        if ((base.empty() || (mod && !mod->types.count(base))) && lhs.find('[') != std::string::npos) {
            auto textBase = baseFromLValueText(lhs);
            if (!textBase.empty()) {
                base = textBase;
            }
        }
        auto lvalueBaseType = std::string();
        if (!base.empty() && lhs.find('[') != std::string::npos) {
            auto baseType = mod && mod->types.count(base) ? mod->types[base] : lookupLocalType(base);
            baseType = unwrapRegType(baseType);
            lvalueBaseType = baseType;
            if ((baseType.rfind("logic<", 0) == 0 || baseType.rfind("u<", 0) == 0) &&
                !memoryLikeType(baseType) && baseType.rfind("array<", 0) != 0 &&
                baseType.rfind("std::array<", 0) != 0) {
                return emitConditionalAsType(c, "logic<1>");
            }
        }
        if (lvalueBaseType.empty() && !base.empty()) {
            lvalueBaseType = mod && mod->types.count(base) ? mod->types[base] : lookupLocalType(base);
            lvalueBaseType = unwrapRegType(lvalueBaseType);
        }
        auto lhsType = std::string();
        if (mod && (lhs.find('.') != std::string::npos || lhs.find('[') != std::string::npos)) {
            lhsType = expressionStorageType(*mod, lhs);
        }
        if (lhsType.empty() && mod) {
            lhsType = expressionStorageType(*mod, exprText(lhsExpr.toString()));
        }
        if (lhsType.empty()) {
            lhsType = exprType(lhsExpr);
        }
        if (lhsType.empty() && mod) {
            lhsType = expressionStorageType(*mod, lhs);
        }
        if (lhsType.empty() && mod && lhs.find('.') == std::string::npos) {
            lhsType = lvalueBaseType;
        }
        if (!lhsType.empty() && (lhs.find('.') != std::string::npos || lhs.find('[') != std::string::npos)) {
            replaceAll(lhsType, "std::remove_cvref_t<decltype(", "cpphdl::value_type_for_ref_t<decltype(");
            return emitConditionalAsType(c, lhsType);
        }
        if (lhsType.empty() && lhs.find('.') != std::string::npos) {
            return emitConditionalAsDecltype(c, lhs);
        }
        auto width = foldWidth(exprWidth(lhsExpr));
        auto baseTypeWidth = foldWidth(typeWidth(lvalueBaseType));
        auto widthIsKnownTarget = lvalueBaseType.empty() || baseTypeWidth == width ||
            lvalueBaseType.rfind("logic<", 0) == 0 || lvalueBaseType.rfind("u<", 0) == 0 ||
            lvalueBaseType == "bool" || lvalueBaseType == "u1" || lvalueBaseType == "reg<u1>";
        if (isNumber(width) && widthIsKnownTarget) {
            return emitConditionalAsType(c, "logic<" + width + ">");
        }
        if (!lhsType.empty()) {
            auto remaining = lhs;
            while ((lhsType.rfind("array<", 0) == 0 || lhsType.rfind("std::array<", 0) == 0) &&
                   remaining.find('[') != std::string::npos) {
                auto args = templateArgsFor(lhsType, lhsType.rfind("std::array<", 0) == 0 ? "std::array" : "array");
                if (args.size() < 2) {
                    break;
                }
                lhsType = args[0];
                remaining = remaining.substr(remaining.find('[') + 1);
            }
        }
        if (!lhsType.empty()) {
            return emitConditionalAsType(c, lhsType);
        }
        return emitConditionalAsDecltype(c, lhs);
    }

    std::string emitConditionalAsDecltype(const ConditionalExpressionSyntax& c, const std::string& lhs)
    {
        auto targetType = "cpphdl::value_type_for_ref_t<decltype(" + lhs + ")>";
        auto leftWidth = foldWidth(exprWidth(*c.left));
        auto rightWidth = foldWidth(exprWidth(*c.right));
        if (isNumber(leftWidth) && isNumber(rightWidth)) {
            auto width = std::to_string(std::max(std::stoull(leftWidth), std::stoull(rightWidth)));
            if (width != "1") {
                return emitConditionalAsType(c, "logic<" + width + ">");
            }
        }
        auto leadingTemplateCallType = [](const std::string& value) -> std::string {
            auto v = trim(value);
            auto svCastType = [&](const std::string& prefix) -> std::string {
                if (v.rfind(prefix, 0) != 0) {
                    return {};
                }
                auto open = prefix.size() - 1;
                auto close = matchingTemplateClose(v, open);
                if (close == std::string::npos) {
                    return {};
                }
                auto next = close + 1;
                while (next < v.size() && std::isspace(static_cast<unsigned char>(v[next]))) {
                    ++next;
                }
                if (next >= v.size() || v[next] != '(') {
                    return {};
                }
                return trim(v.substr(prefix.size(), close - prefix.size()));
            };
            if (auto type = svCastType("cpphdl::sv_cast<"); !type.empty()) {
                return type;
            }
            if (auto type = svCastType("sv_cast<"); !type.empty()) {
                return type;
            }
            auto findTypeStart = [&](const std::string& prefix) -> size_t {
                for (size_t pos = 0; (pos = v.find(prefix, pos)) != std::string::npos; ++pos) {
                    auto topLevelCtor = true;
                    for (size_t i = 0; i < pos; ++i) {
                        if (!std::isspace(static_cast<unsigned char>(v[i])) && v[i] != '(') {
                            topLevelCtor = false;
                            break;
                        }
                    }
                    if (topLevelCtor && (pos == 0 || (!std::isalnum(static_cast<unsigned char>(v[pos - 1])) && v[pos - 1] != '_' && v[pos - 1] != ':'))) {
                        return pos;
                    }
                }
                return std::string::npos;
            };
            auto start = std::min({findTypeStart("logic<"), findTypeStart("u<"), findTypeStart("array<")});
            if (start == std::string::npos) {
                return {};
            }
            v = v.substr(start);
            auto open = v.find('<');
            int depth = 0;
            for (size_t i = open; i < v.size(); ++i) {
                if (v[i] == '<' && i + 1 < v.size() && v[i + 1] == '<') {
                    ++i;
                }
                else if (v[i] == '>' && i + 1 < v.size() && v[i + 1] == '>') {
                    ++i;
                }
                else if (v[i] == '<') {
                    ++depth;
                }
                else if (v[i] == '>') {
                    --depth;
                    if (depth == 0) {
                        auto type = v.substr(0, i + 1);
                        auto rest = trim(v.substr(i + 1));
                        return !rest.empty() && rest.front() == '(' ? type : std::string();
                    }
                }
            }
            return {};
        };
        std::function<std::string(const ExpressionSyntax&)> explicitBranchType;
        explicitBranchType = [&](const ExpressionSyntax& branch) -> std::string {
            auto storageType = unwrapRegType(exprType(branch));
            if (storageType.empty() && mod) {
                storageType = unwrapRegType(expressionStorageType(*mod, exprText(branch.toString())));
            }
            if (!storageType.empty() && storageType.find("decltype(") == std::string::npos) {
                return storageType;
            }
            auto expr = &branch;
            while (expr->kind == SyntaxKind::ParenthesizedExpression) {
                expr = expr->as<ParenthesizedExpressionSyntax>().expression;
            }
            if (expr->kind == SyntaxKind::ConditionalExpression) {
                return explicitBranchType(*expr->as<ConditionalExpressionSyntax>().left);
            }
            return leadingTemplateCallType(emitExpr(*expr));
        };
        auto branchValue = [&](const ExpressionSyntax& branch) {
            auto value = trim(emitExpr(branch));
            while (value.rfind("logic<1>(", 0) == 0) {
                auto open = value.find('(');
                auto close = matchingParenClose(value, open);
                if (close == std::string::npos || close + 1 != value.size()) {
                    break;
                }
                value = trim(value.substr(open + 1, close - open - 1));
            }
            return value;
        };
        auto emitBranch = [&](const ExpressionSyntax& branch) -> std::string {
            auto expr = &branch;
            while (expr->kind == SyntaxKind::ParenthesizedExpression) {
                expr = expr->as<ParenthesizedExpressionSyntax>().expression;
            }
            if (expr->kind == SyntaxKind::ConditionalExpression) {
                return "(" + emitConditionalAsDecltype(expr->as<ConditionalExpressionSyntax>(), lhs) + ")";
            }
            if (isZeroLiteralExpr(*expr)) {
                return targetType + "{}";
            }
            return "cpphdl::sv_cast<" + targetType + ">(" + branchValue(*expr) + ")";
        };
        return emitPredicate(*c.predicate) + " ? " + emitBranch(*c.left) + " : " + emitBranch(*c.right);
    }

    std::string emitConditionalAsType(const ConditionalExpressionSyntax& c, const std::string& targetTypeIn)
    {
        auto targetType = targetTypeIn;
        replaceAll(targetType, "std::remove_cvref_t<decltype(", "cpphdl::value_type_for_ref_t<decltype(");
        if (targetType.rfind("cpphdl::value_type_for_ref_t<decltype(", 0) == 0) {
            auto branchValueType = [&](const ExpressionSyntax& branch) -> std::string {
                auto type = unwrapRegType(exprType(branch));
                if (type.empty() && mod) {
                    type = unwrapRegType(expressionStorageType(*mod, exprText(branch.toString())));
                }
                if (!type.empty() && type.find("decltype(") == std::string::npos) {
                    return type;
                }
                auto emitted = stripBalancedOuterParens(trim(emitExpr(branch)));
                for (const auto& prefix : {std::string("cpphdl::sv_cast<"), std::string("sv_cast<")}) {
                    if (emitted.rfind(prefix, 0) != 0) {
                        continue;
                    }
                    auto close = matchingTemplateClose(emitted, prefix.size() - 1);
                    if (close != std::string::npos) {
                        return trim(emitted.substr(prefix.size(), close - prefix.size()));
                    }
                }
                return {};
            };
            auto leftType = branchValueType(*c.left);
            auto rightType = branchValueType(*c.right);
            if (!leftType.empty() && leftType == rightType) {
                targetType = leftType;
            }
            else if (!leftType.empty() && isZeroLiteralExpr(*c.right)) {
                targetType = leftType;
            }
            else if (!rightType.empty() && isZeroLiteralExpr(*c.left)) {
                targetType = rightType;
            }
        }
        auto numericTarget = isNumericValueType(targetType);
        auto branchValue = [&](const ExpressionSyntax& branch) {
            auto value = trim(emitTypedExpr(branch, targetType));
            while (value.rfind("logic<1>(", 0) == 0) {
                auto open = value.find('(');
                auto close = matchingParenClose(value, open);
                if (close == std::string::npos || close + 1 != value.size()) {
                    break;
                }
                value = trim(value.substr(open + 1, close - open - 1));
            }
            return value;
        };
        auto emitBranch = [&](const ExpressionSyntax& branch) -> std::string {
            auto expr = &branch;
            while (expr->kind == SyntaxKind::ParenthesizedExpression) {
                expr = expr->as<ParenthesizedExpressionSyntax>().expression;
            }
            if (expr->kind == SyntaxKind::ConditionalExpression) {
                return "(" + emitConditionalAsType(expr->as<ConditionalExpressionSyntax>(), targetType) + ")";
            }
            if (auto unbasedValue = emitUnbasedUnsizedAssignmentValue(*expr, targetType); !unbasedValue.empty()) {
                return unbasedValue;
            }
            if (numericTarget) {
                if (targetType.rfind("logic<", 0) == 0 || targetType.rfind("u<", 0) == 0) {
                    return targetType + "(" + branchValue(*expr) + ")";
                }
                return targetType + "(" + emitNumericExpr(*expr) + ")";
            }
            if (isZeroLiteralExpr(*expr)) {
                return targetType + "{}";
            }
            return "cpphdl::sv_cast<" + targetType + ">(" + branchValue(*expr) + ")";
        };
        return emitPredicate(*c.predicate) + " ? " + emitBranch(*c.left) + " : " + emitBranch(*c.right);
    }

    std::string emitNumericIdentifierSelectExpr(const IdentifierSelectNameSyntax& n)
    {
        if (n.selectors.empty()) {
            return "";
        }
        auto last = n.selectors.back();
        if (!last || !last->selector) {
            return "";
        }
        auto base = tok(n.identifier);
        auto s = mod->outputPortCppNames.count(base) ?
            (isAssignOnlyOutput(*mod, base) ? mod->outputPortCppNames[base] + "()" : emitCombOutputRead(*mod, base)) :
            (mod->portCppNames.count(base) ? mod->portCppNames[base] + "()" : (isAssignDrivenVar(*mod, base) ? base + "()" : base));
        auto resolveAliasType = [&](std::string type) {
            return resolveAliasValueType(std::move(type));
        };
        auto arrayArgsForType = [&](const std::string& type) {
            auto args = templateArgsFor(type, "array");
            if (args.empty()) {
                args = templateArgsFor(type, "std::array");
            }
            return args;
        };
        auto currentType = resolveAliasType(mod->types.count(base) ? mod->types[base] : lookupLocalType(base));
        auto constBaseType = constantType(base);
        if (currentType.empty() && !constBaseType.empty()) {
            currentType = resolveAliasType(constBaseType);
        }
        if (currentType.empty() && mod && mod->outputPortCppNames.count(base)) {
            currentType = resolveAliasType(outputStorageType(*mod, base, mod->outputPortCppNames[base]));
        }
        if (currentType.empty() && mod) {
            auto cppIt = mod->portCppNames.find(base);
            for (const auto& port : mod->ports) {
                if (port.name == base || (cppIt != mod->portCppNames.end() && port.name == cppIt->second)) {
                    currentType = resolveAliasType(port.type);
                    break;
                }
            }
        }
        auto memorySelect = !currentType.empty() && memoryLikeType(currentType);
        auto memoryScalar = memorySelect && scalarMemory(currentType);
        size_t arrayLevel = 0;
        for (size_t idx = 0; idx + 1 < n.selectors.size(); ++idx) {
            auto sel = n.selectors[idx];
            auto arrayArgs = arrayArgsForType(currentType);
            if (!arrayArgs.empty() && sel->selector && sel->selector->kind == SyntaxKind::BitSelect) {
                auto index = arrayIndexExpr(base, arrayLevel, *sel->selector->as<BitSelectSyntax>().expr);
                s += "[(unsigned)(" + index + ")]";
                currentType = arrayArgs.size() >= 2 ? resolveAliasType(arrayArgs[0]) : std::string();
                ++arrayLevel;
            }
            else {
                if (sel->selector && sel->selector->kind == SyntaxKind::BitSelect &&
                    mod && mod->typeParamNames.count(currentType)) {
                    auto index = emitNumericExpr(*sel->selector->as<BitSelectSyntax>().expr);
                    s += "[(unsigned)(" + index + ")]";
                    currentType = "std::remove_cvref_t<decltype(" + s + ")>";
                }
                else {
                    s = emitSelectOn(s, *sel, false, memorySelect, memoryScalar);
                    currentType.clear();
                }
            }
            memorySelect = !currentType.empty() && memoryLikeType(currentType);
            memoryScalar = memorySelect && scalarMemory(currentType);
        }
        if (last->selector->kind == SyntaxKind::BitSelect) {
            auto arrayArgs = arrayArgsForType(currentType);
            if (!arrayArgs.empty()) {
                auto index = arrayIndexExpr(base, arrayLevel, emitNumericExpr(*last->selector->as<BitSelectSyntax>().expr));
                return "(uint64_t)(" + s + "[(unsigned)(" + index + ")])";
            }
            auto currentTypePrimitive = currentType.empty() || currentType == "bool" ||
                currentType == "unsigned" || currentType == "u32" || currentType == "uint32_t" ||
                currentType == "u64" || currentType == "uint64_t" ||
                currentType.rfind("logic<", 0) == 0 || currentType.rfind("u<", 0) == 0;
            if (!currentTypePrimitive) {
                auto index = emitNumericExpr(*last->selector->as<BitSelectSyntax>().expr);
                return "(uint64_t)(" + s + "[(unsigned)(" + index + ")])";
            }
            auto index = emitNumericExpr(*last->selector->as<BitSelectSyntax>().expr);
            auto localBaseType = lookupLocalType(base);
            bool unknownSingleSelectScalar = currentType.empty() && n.selectors.size() == 1 &&
                (!mod || (!mod->portCppNames.count(base) && !mod->outputPortCppNames.count(base) && !isAssignDrivenVar(*mod, base)));
            if (loopVars.count(base) || !constBaseType.empty() || unknownSingleSelectScalar || currentType == "unsigned" || currentType == "u32" || currentType == "uint32_t" || currentType == "u64" || currentType == "uint64_t" ||
                localBaseType == "unsigned" || localBaseType == "u32" || localBaseType == "uint32_t" || localBaseType == "u64" || localBaseType == "uint64_t") {
                return "(((uint64_t)(" + s + ") >> (unsigned)(" + index + ")) & 1ull)";
            }
            return "(uint64_t)(logic<1>(" + s + "[" + bitIndexArg(index) + "]))";
        }
        if (RangeSelectSyntax::isKind(last->selector->kind)) {
            auto& r = last->selector->as<RangeSelectSyntax>();
            auto bounds = indexedRangeBounds(r);
            auto arrayArgs = arrayArgsForType(currentType);
            if (!arrayArgs.empty()) {
                if (arrayArgs.size() >= 2) {
                    auto elemWidth = foldWidth(resolvedTypeWidth(arrayArgs[0]));
                    auto count = foldWidth(selectTemplateWidth(*last));
                    if (!elemWidth.empty() && !count.empty()) {
                        auto width = foldWidth("(" + elemWidth + ") * (" + count + ")");
                        auto first = arrayIndexExpr(base, arrayLevel, emitNumericExpr(*r.right));
                        auto slice = emitArraySliceExpr(s, count, first);
                        return "(uint64_t)(logic<" + width + ">(" + slice + "))";
                    }
                }
            }
            auto localBaseType = lookupLocalType(base);
            bool unknownSingleRangeScalar = currentType.empty() && n.selectors.size() == 1 &&
                (!mod || (!mod->portCppNames.count(base) && !mod->outputPortCppNames.count(base) && !isAssignDrivenVar(*mod, base)));
            if (loopVars.count(base) || !constBaseType.empty() || unknownSingleRangeScalar || currentType == "unsigned" || currentType == "u32" || currentType == "uint32_t" || currentType == "u64" || currentType == "uint64_t" ||
                localBaseType == "unsigned" || localBaseType == "u32" || localBaseType == "uint32_t" || localBaseType == "u64" || localBaseType == "uint64_t") {
                auto value = "(((uint64_t)(" + s + ")) >> (unsigned)(" + bounds.second + "))";
                auto width = foldWidth(selectWidth(*last));
                if (isNumber(width) && std::stoul(width) < 64) {
                    value = "(" + value + " & ((1ull << " + width + ") - 1ull))";
                }
                return value;
            }
            // A read from a value that fits in uint64_t does not need an
            // addressable bits proxy. Preserve proxies for lvalues and wide
            // values, but lower narrow rvalue slices to a shift and mask.
            auto width = selectTemplateWidth(*last);
            if (auto shifted = emitNarrowPackedSliceExpr(
                    s, width, bounds.second, resolvedTypeWidth(currentType)); !shifted.empty()) {
                return "(uint64_t)(" + shifted + ")";
            }
            auto runtimeWidth = runtimeRangeSelectWidth(*last);
            if (!runtimeWidth.empty()) {
                return "(uint64_t)(" + emitPackedBitsRead(s, bounds.first, bounds.second, resolvedTypeWidth(currentType)) + ")";
            }
            if (currentType.find("decltype(") != std::string::npos) {
                return "(uint64_t)(logic<" + width + ">(logic<cpphdl::type_width<" + currentType + ">()>(" +
                       s + ").bits(" + bounds.first + "," + bounds.second + ")))";
            }
            return "(uint64_t)(logic<" + width + ">(" + s + ".bits(" + bounds.first + "," + bounds.second + ")))";
        }
        return "";
    }

    std::string emitNumericRangeSelectExpr(const ElementSelectExpressionSyntax& e)
    {
        if (!e.select || !e.select->selector || !RangeSelectSyntax::isKind(e.select->selector->kind)) {
            return "";
        }
        auto& r = e.select->selector->as<RangeSelectSyntax>();
        auto base = assignedBase(*e.left);
        bool integralBase = false;
        auto leftType = unwrapRegType(exprType(*e.left));
        if (!base.empty()) {
            integralBase = loopVars.count(base) || (mod && mod->types.count(base) &&
                (mod->types[base] == "bool" || mod->types[base] == "unsigned" || mod->types[base] == "u32" ||
                 mod->types[base] == "uint32_t" || mod->types[base] == "u64" ||
                 mod->types[base] == "uint64_t"));
            if (!integralBase && !constantType(base).empty()) {
                integralBase = true;
            }
        }
        if (!integralBase &&
            (leftType == "bool" || leftType == "unsigned" || leftType == "u32" || leftType == "uint32_t" ||
             leftType == "u64" || leftType == "uint64_t")) {
            integralBase = true;
        }
        auto bounds = indexedRangeBounds(r);
        if (!base.empty() && mod && mod->types.count(base)) {
            auto type = unwrapRegType(mod->types[base]);
            auto args = templateArgsFor(type, "array");
            if (args.empty()) {
                args = templateArgsFor(type, "std::array");
            }
            if (args.size() >= 2) {
                auto elemWidth = foldWidth(resolvedTypeWidth(args[0]));
                auto count = foldWidth(selectTemplateWidth(*e.select));
                if (!elemWidth.empty() && !count.empty()) {
                    auto width = foldWidth("(" + elemWidth + ") * (" + count + ")");
                    auto first = arrayIndexExpr(base, 0, emitNumericExpr(*r.right));
                    auto slice = emitArraySliceExpr(emitExpr(*e.left), count, first);
                    return "(uint64_t)(logic<" + width + ">(" + slice + "))";
                }
            }
        }
        if (!base.empty() && mod && mod->outputPortCppNames.count(base)) {
            auto type = unwrapRegType(outputStorageType(*mod, base, mod->outputPortCppNames[base]));
            auto args = templateArgsFor(resolveAliasValueType(type), "array");
            if (args.empty()) {
                args = templateArgsFor(resolveAliasValueType(type), "std::array");
            }
            if (args.size() >= 2) {
                auto elemWidth = foldWidth(resolvedTypeWidth(args[0]));
                auto count = foldWidth(selectTemplateWidth(*e.select));
                if (!elemWidth.empty() && !count.empty()) {
                    auto width = foldWidth("(" + elemWidth + ") * (" + count + ")");
                    auto first = arrayIndexExpr(base, 0, emitNumericExpr(*r.right));
                    auto slice = emitArraySliceExpr(emitExpr(*e.left), count, first);
                    return "(uint64_t)(logic<" + width + ">(" + slice + "))";
                }
            }
        }
        if (integralBase) {
            auto value = "(((uint64_t)(" + emitNumericExpr(*e.left) + ")) >> (unsigned)(" + bounds.second + "))";
            auto width = foldWidth(selectWidth(*e.select));
            if (isNumber(width) && std::stoul(width) < 64) {
                value = "(" + value + " & ((1ull << " + width + ") - 1ull))";
            }
            return value;
        }
        auto width = selectTemplateWidth(*e.select);
        auto sourceWidth = expressionPackedWidth(*e.left);
        if (auto shifted = emitNarrowPackedSliceExpr(
                emitExpr(*e.left), width, bounds.second, sourceWidth); !shifted.empty()) {
            return "(uint64_t)(" + shifted + ")";
        }
        if (!runtimeRangeSelectWidth(*e.select).empty()) {
            return "(uint64_t)(" + emitPackedBitsRead(emitExpr(*e.left), bounds.first, bounds.second, sourceWidth) + ")";
        }
        return "(uint64_t)(logic<" + width + ">(" + emitExpr(*e.left) + ".bits(" + bounds.first + "," + bounds.second + ")))";
    }

    std::string emitNumericBitSelectExpr(const ElementSelectExpressionSyntax& e)
    {
        if (!e.select || !e.select->selector || e.select->selector->kind != SyntaxKind::BitSelect) {
            return "";
        }
        auto base = assignedBase(*e.left);
        if (base.empty()) {
            return "";
        }
        auto resolveAliasType = [&](std::string type) {
            return resolveAliasValueType(std::move(type));
        };
        auto arrayArgsForType = [&](const std::string& type) {
            auto args = templateArgsFor(type, "array");
            if (args.empty()) {
                args = templateArgsFor(type, "std::array");
            }
            return args;
        };
        auto baseType = resolveAliasType(exprType(*e.left));
        if (baseType.empty()) {
            baseType = resolveAliasType(mod && mod->types.count(base) ? mod->types[base] : lookupLocalType(base));
        }
        if (baseType == "bool" || baseType == "unsigned" || baseType == "u32" ||
            baseType == "uint32_t" || baseType == "u64" || baseType == "uint64_t") {
            auto index = emitNumericExpr(*e.select->selector->as<BitSelectSyntax>().expr);
            return "(((uint64_t)(" + emitNumericExpr(*e.left) + ") >> (unsigned)(" + index + ")) & 1ull)";
        }
        if (arrayArgsForType(baseType).empty()) {
            auto baseIsPrimitive = baseType.empty() || baseType == "bool" || baseType == "unsigned" ||
                baseType == "u32" || baseType == "uint32_t" || baseType == "u64" ||
                baseType == "uint64_t" || baseType.rfind("logic<", 0) == 0 || baseType.rfind("u<", 0) == 0;
            if (!baseIsPrimitive) {
                auto index = emitNumericExpr(*e.select->selector->as<BitSelectSyntax>().expr);
                return "(uint64_t)(" + emitExpr(*e.left) + "[(unsigned)(" + index + ")])";
            }
            return "";
        }
        auto index = arrayIndexExpr(base, 0, *e.select->selector->as<BitSelectSyntax>().expr);
        return "(uint64_t)(" + emitExpr(*e.left) + "[(unsigned)(" + index + ")])";
    }

    std::string emitNumericExpr(const ExpressionSyntax& expr, const std::string& emitted = "")
    {
        if (auto literal = integralStringLiteral(expr); !literal.empty()) {
            return literal;
        }
        if (emitted.empty() && expr.kind == SyntaxKind::ScopedName) {
            auto& scoped = expr.as<ScopedNameSyntax>();
            if (tok(scoped.separator) == ".") {
                auto structured = emitExpr(expr);
                if (auto packed = packedNumericOperandExpr(expr, structured); !packed.empty()) {
                    return packed;
                }
                return "(uint64_t)(" + structured + ")";
            }
        }
        if (expr.kind == SyntaxKind::InvocationExpression) {
            auto& i = expr.as<InvocationExpressionSyntax>();
            auto rawCallee = invocationCalleeRaw(i);
            if (rawCallee == "$signed" || rawCallee == "$unsigned") {
                return emitSystemSignednessCast(i, rawCallee);
            }
            if (rawCallee == "$bits") {
                return emitSystemBitsValue(i);
            }
            if (rawCallee == "$high") {
                return emitSystemHighValue(i);
            }
            if (rawCallee == "$isunknown") {
                return emitSystemIsUnknownValue(i);
            }
        }
        if (emitted.empty() && expr.kind == SyntaxKind::IdentifierSelectName) {
            auto numericSelect = emitNumericIdentifierSelectExpr(expr.as<IdentifierSelectNameSyntax>());
            if (!numericSelect.empty()) {
                return numericSelect;
            }
        }
        if (emitted.empty() && expr.kind == SyntaxKind::ElementSelectExpression) {
            auto& element = expr.as<ElementSelectExpressionSyntax>();
            if (element.select && element.select->selector &&
                RangeSelectSyntax::isKind(element.select->selector->kind)) {
                auto structured = emitExpr(expr);
                if (auto packed = packedNumericOperandExpr(expr, structured); !packed.empty()) {
                    return packed;
                }
                return "(uint64_t)(" + structured + ")";
            }
            auto numericBit = emitNumericBitSelectExpr(expr.as<ElementSelectExpressionSyntax>());
            if (!numericBit.empty()) {
                return numericBit;
            }
            auto numericRange = emitNumericRangeSelectExpr(expr.as<ElementSelectExpressionSyntax>());
            if (!numericRange.empty()) {
                return numericRange;
            }
        }
        if (expr.kind == SyntaxKind::MemberAccessExpression) {
            auto& m = expr.as<MemberAccessExpressionSyntax>();
            if (auto packedRead = emitSelectedAggregateMemberRead(m); !packedRead.empty()) {
                return packedRead;
            }
            return emitLValue(*m.left) + "." + cppIdent(tok(m.name));
        }
        if (expr.kind == SyntaxKind::ParenthesizedExpression) {
            auto& p = expr.as<ParenthesizedExpressionSyntax>();
            if (p.expression) {
                return "(" + emitNumericExpr(*p.expression) + ")";
            }
        }
        if (expr.kind == SyntaxKind::ConditionalExpression) {
            auto& c = expr.as<ConditionalExpressionSyntax>();
            auto width = foldWidth(exprWidth(expr));
            auto prim = primitiveForWidth(width);
            return "(" + emitPredicate(*c.predicate) + " ? " + primitiveCast(prim, emitNumericExpr(*c.left)) +
                   " : " + primitiveCast(prim, emitNumericExpr(*c.right)) + ")";
        }
        if (expr.kind == SyntaxKind::ConcatenationExpression) {
            return emitNumericConcat(expr.as<ConcatenationExpressionSyntax>());
        }
        if (expr.kind == SyntaxKind::MultipleConcatenationExpression) {
            auto repeated = emitNumericReplication(expr.as<MultipleConcatenationExpressionSyntax>());
            if (!repeated.empty()) {
                return repeated;
            }
        }
        if (BinaryExpressionSyntax::isKind(expr.kind)) {
            auto& b = expr.as<BinaryExpressionSyntax>();
            auto op = tok(b.operatorToken);
            if (op == "<<<") {
                op = "<<";
            }
            else if (op == ">>>") {
                op = ">>";
            }
            if (op == "|" || op == "&" || op == "^") {
                auto width = bitwiseExprWidth(expr);
                auto isValueTemplateParamName = [&](const std::string& text) {
                    if (!mod) {
                        return false;
                    }
                    for (const auto& param : mod->params) {
                        if (templateParamName(param) == text && !templateParamValueType(param).empty()) {
                            return true;
                        }
                    }
                    return false;
                };
                auto usesValueTemplateParam = [&](const std::string& text) -> bool {
                    if (!mod) {
                        return false;
                    }
                    for (const auto& param : mod->params) {
                        auto name = templateParamName(param);
                        if (!templateParamValueType(param).empty() && isIdentifierUsed(text, name)) {
                            return true;
                        }
                    }
                    return false;
                };
                auto compileTimeMaskExpr = [&](const ExpressionSyntax& e) -> std::string {
                    const ExpressionSyntax* cur = &e;
                    while (cur && cur->kind == SyntaxKind::ParenthesizedExpression) {
                        cur = cur->as<ParenthesizedExpressionSyntax>().expression;
                    }
                    if (!cur) {
                        return "";
                    }
                    if (isZeroLiteralExpr(*cur)) {
                        return "0";
                    }
                    if (cur->kind == SyntaxKind::IdentifierName) {
                        auto name = tok(cur->as<IdentifierNameSyntax>().identifier);
                        if (isValueTemplateParamName(name)) {
                            return emitNumericExpr(*cur);
                        }
                    }
                    auto text = stripBalancedOuterParens(trim(exprText(cur->toString())));
                    if (isValueTemplateParamName(text)) {
                        return emitNumericExpr(*cur);
                    }
                    auto emittedMask = emitNumericExpr(*cur);
                    if (usesValueTemplateParam(emittedMask)) {
                        return emittedMask;
                    }
                    return "";
                };
                if (op == "&") {
                    auto maskWidth = width.empty() ? std::string("64") : width;
                    if (auto mask = compileTimeMaskExpr(*b.left); !mask.empty()) {
                        if (mask == "0") {
                            return "0";
                        }
                        return "(((uint64_t)(" + mask + ") == 0) ? 0 : (uint64_t)(logic<" + maskWidth + ">(" +
                               logicValueExpr(*b.left, maskWidth) + " & " +
                               logicValueExpr(*b.right, maskWidth) + ")))";
                    }
                    if (auto mask = compileTimeMaskExpr(*b.right); !mask.empty()) {
                        if (mask == "0") {
                            return "0";
                        }
                        return "(((uint64_t)(" + mask + ") == 0) ? 0 : (uint64_t)(logic<" + maskWidth + ">(" +
                               logicValueExpr(*b.left, maskWidth) + " & " +
                               logicValueExpr(*b.right, maskWidth) + ")))";
                    }
                }
                if (!width.empty() && width != "1") {
                    return "(uint64_t)(logic<" + width + ">(" + logicValueExpr(*b.left, width) +
                           " " + op + " " + logicValueExpr(*b.right, width) + "))";
                }
                return "(" + emitNumericExpr(*b.left) + " " + op + " " + emitNumericExpr(*b.right) + ")";
            }
            if (op == "<<" || op == ">>") {
                auto left = emitNumericExpr(*b.left);
                if (auto packed = packedValueExpr(*b.left, emitExpr(*b.left)); !packed.empty()) {
                    left = packed;
                }
                return "(" + left + " " + op + " (unsigned)(" + emitNumericExpr(*b.right) + "))";
            }
        }
        auto rawText = emitted.empty() ? emitExpr(expr) : emitted;
        auto text = dropExtraTrailingClosingParens(std::move(rawText));
        auto width = foldWidth(exprWidth(expr));
        if (auto packed = packedNumericOperandExpr(expr, text); !packed.empty()) {
            return packed;
        }
        if (width == "1") {
            auto simple = trim(text);
            while (simple.size() > 2 && simple.front() == '(' && simple.back() == ')') {
                simple = trim(simple.substr(1, simple.size() - 2));
            }
            if (mod && mod->types.count(simple)) {
                auto knownWidth = resolvedTypeWidth(mod->types[simple]);
                if (!knownWidth.empty()) {
                    width = foldWidth(knownWidth);
                }
            }
        }
        if (width == "1") {
            auto literalWidth = numericLiteralWidth(text);
            if (!literalWidth.empty()) {
                width = literalWidth;
            }
        }
        if (width == "1") {
            bool knownOneBit = isOneBitOperatorResult(expr);
            if (expr.kind == SyntaxKind::ElementSelectExpression) {
                auto& e = expr.as<ElementSelectExpressionSyntax>();
                knownOneBit = e.select && e.select->selector && e.select->selector->kind == SyntaxKind::BitSelect;
            }
            auto simple = trim(text);
            while (simple.size() > 2 && simple.front() == '(' && simple.back() == ')') {
                simple = trim(simple.substr(1, simple.size() - 2));
            }
            if (simple.find(".bits(") != std::string::npos) {
                return "(uint64_t)(" + text + ")";
            }
            if (!knownOneBit && simple.rfind("logic<1>", 0) != 0) {
                return "(uint64_t)(" + text + ")";
            }
            bool simpleName = !simple.empty();
            for (char c : simple) {
                if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '.')) {
                    simpleName = false;
                    break;
                }
            }
            if (simpleName && numericLiteralWidth(simple).empty()) {
                return "(uint64_t)(" + text + ")";
            }
        }
        if (isNumber(width)) {
            auto w = std::stoul(width);
            if (w > 0 && w < 64) {
                return "((uint64_t)(" + text + ") & ((1ull << " + width + ") - 1ull))";
            }
        }
        return "(uint64_t)(" + text + ")";
    }

    std::string emitInsideMember(const std::string& lhs, const ExpressionSyntax& member)
    {
        auto insideValue = [&](const ExpressionSyntax& expr) {
            return "(uint64_t)(" + emitExpr(expr) + ")";
        };
        if (member.kind == SyntaxKind::ValueRangeExpression) {
            auto& range = member.as<ValueRangeExpressionSyntax>();
            auto lo = insideValue(*range.left);
            auto hi = insideValue(*range.right);
            return "(((" + lo + ") <= (" + hi + ")) ? ((" + lhs + ") >= (" + lo + ") && (" + lhs + ") <= (" + hi + ")) : ((" +
                   lhs + ") >= (" + hi + ") && (" + lhs + ") <= (" + lo + ")))";
        }
        return "((" + lhs + ") == (" + insideValue(member) + "))";
    }

    std::string emitInsideList(const ExpressionSyntax& lhsExpr, const SeparatedSyntaxList<ExpressionSyntax>& members)
    {
        auto lhs = emitNumericExpr(lhsExpr);
        std::string out;
        for (auto member : members) {
            if (!out.empty()) {
                out += " || ";
            }
            out += emitInsideMember(lhs, *member);
        }
        return out.empty() ? "false" : "(" + out + ")";
    }
