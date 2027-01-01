#pragma once

// Minimal JSON tree, parser and writer for project files. Every number is a double.

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

struct JsonValue {
    using Null = std::nullptr_t;
    using Bool = bool;
    using Number = double;
    using String = std::string;
    using Array = std::vector<JsonValue>;
    using Object = std::map<std::string, JsonValue, std::less<>>;

    using Storage = std::variant<Null, Bool, Number, String, Array, Object>;
    Storage value{nullptr};

    JsonValue() = default;
    JsonValue(std::nullptr_t) noexcept : value(nullptr) {}
    JsonValue(bool b) noexcept : value(b) {}
    JsonValue(int i) noexcept : value(static_cast<double>(i)) {}
    JsonValue(std::size_t u) noexcept : value(static_cast<double>(u)) {}
    JsonValue(double d) noexcept : value(d) {}
    JsonValue(const char* s) : value(std::string(s)) {}
    JsonValue(std::string s) noexcept : value(std::move(s)) {}
    JsonValue(Array arr) noexcept : value(std::move(arr)) {}
    JsonValue(Object obj) noexcept : value(std::move(obj)) {}

    [[nodiscard]] bool isNull() const noexcept { return std::holds_alternative<Null>(value); }
    [[nodiscard]] bool isBool() const noexcept { return std::holds_alternative<Bool>(value); }
    [[nodiscard]] bool isNumber() const noexcept { return std::holds_alternative<Number>(value); }
    [[nodiscard]] bool isString() const noexcept { return std::holds_alternative<String>(value); }
    [[nodiscard]] bool isArray() const noexcept { return std::holds_alternative<Array>(value); }
    [[nodiscard]] bool isObject() const noexcept { return std::holds_alternative<Object>(value); }

    [[nodiscard]] const Bool* asBool() const noexcept { return std::get_if<Bool>(&value); }
    [[nodiscard]] const Number* asNumber() const noexcept { return std::get_if<Number>(&value); }
    [[nodiscard]] const String* asString() const noexcept { return std::get_if<String>(&value); }
    [[nodiscard]] const Array* asArray() const noexcept { return std::get_if<Array>(&value); }
    [[nodiscard]] const Object* asObject() const noexcept { return std::get_if<Object>(&value); }

    [[nodiscard]] const JsonValue* find(std::string_view key) const noexcept {
        const auto* obj = asObject();
        if (obj == nullptr) return nullptr;

        const auto it = obj->find(key);
        return (it != obj->end()) ? &it->second : nullptr;
    }
};

struct JsonParseResult {
    std::optional<JsonValue> root;
    std::string error;
    std::size_t line{1};
    std::size_t column{1};

    [[nodiscard]] explicit operator bool() const noexcept { return root.has_value(); }
};

[[nodiscard]] JsonParseResult parseJson(std::string_view text);
[[nodiscard]] std::string stringifyJson(const JsonValue& root, int indentSpaces = 2);
