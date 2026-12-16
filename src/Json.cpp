#include "Json.hpp"

#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <sstream>

namespace {

class Parser {
public:
    explicit Parser(std::string_view src) noexcept : src_(src) {}

    JsonParseResult parse() {
        skipWhitespace();
        auto val = parseValue();
        if (!val) return failResult();

        skipWhitespace();
        if (pos_ != src_.size()) {
            setError("Unexpected trailing characters after root JSON value");
            return failResult();
        }
        return JsonParseResult{.root = std::move(*val), .error = {}, .line = line_, .column = col_};
    }

private:
    std::string_view src_;
    std::size_t pos_{0};
    std::size_t line_{1};
    std::size_t col_{1};
    std::string error_;

    void setError(std::string msg) {
        if (error_.empty()) error_ = std::move(msg);
    }

    JsonParseResult failResult() const {
        return JsonParseResult{.root = std::nullopt, .error = error_, .line = line_, .column = col_};
    }

    [[nodiscard]] char peek() const noexcept {
        return (pos_ < src_.size()) ? src_[pos_] : '\0';
    }

    char advance() noexcept {
        if (pos_ >= src_.size()) return '\0';

        const char ch = src_[pos_++];
        if (ch == '\n') {
            ++line_;
            col_ = 1;
        } else {
            ++col_;
        }
        return ch;
    }

    void skipWhitespace() noexcept {
        while (pos_ < src_.size()) {
            const char ch = src_[pos_];
            if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n')
                advance();
            else break;
        }
    }

    std::optional<JsonValue> parseValue() {
        skipWhitespace();
        if (pos_ >= src_.size()) {
            setError("Unexpected end of JSON input");
            return std::nullopt;
        }

        const char ch = peek();
        if (ch == 'n') return parseLiteral("null", JsonValue(nullptr));
        if (ch == 't') return parseLiteral("true", JsonValue(true));
        if (ch == 'f') return parseLiteral("false", JsonValue(false));
        if (ch == '"') {
            auto s = parseString();
            if (!s) return std::nullopt;
            return JsonValue(std::move(*s));
        }
        if (ch == '[') return parseArray();
        if (ch == '{') return parseObject();
        if (ch == '-' || std::isdigit(static_cast<unsigned char>(ch))) {
            return parseNumber();
        }

        setError("Unexpected token in JSON value");
        return std::nullopt;
    }

    std::optional<JsonValue> parseLiteral(std::string_view lit, JsonValue val) {
        if (src_.substr(pos_, lit.size()) != lit) {
            setError("Invalid literal token");
            return std::nullopt;
        }
        for (std::size_t i = 0; i < lit.size(); ++i) {
            advance();
        }
        return val;
    }

    std::optional<std::string> parseString() {
        if (advance() != '"') {
            setError("Expected opening '\"'");
            return std::nullopt;
        }

        std::string out;
        while (pos_ < src_.size()) {
            const char ch = advance();
            if (ch == '"') return out;

            if (ch == '\\') {
                if (pos_ >= src_.size()) {
                    setError("Unterminated escape sequence");
                    return std::nullopt;
                }
                const char esc = advance();
                switch (esc) {
                    case '"':  out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/':  out.push_back('/'); break;
                    case 'b':  out.push_back('\b'); break;
                    case 'f':  out.push_back('\f'); break;
                    case 'n':  out.push_back('\n'); break;
                    case 'r':  out.push_back('\r'); break;
                    case 't':  out.push_back('\t'); break;
                    case 'u': {
                        auto parseHex4 = [&]() -> std::optional<unsigned int> {
                            if (pos_ + 4 > src_.size()) {
                                setError("Incomplete \\u escape sequence");
                                return std::nullopt;
                            }
                            unsigned int val = 0;
                            for (int i = 0; i < 4; ++i) {
                                const char hex = advance();
                                val <<= 4;
                                if (hex >= '0' && hex <= '9') val |= static_cast<unsigned int>(hex - '0');
                                else if (hex >= 'a' && hex <= 'f') val |= static_cast<unsigned int>(hex - 'a' + 10);
                                else if (hex >= 'A' && hex <= 'F') val |= static_cast<unsigned int>(hex - 'A' + 10);
                                else {
                                    setError("Invalid hex digit in \\u escape");
                                    return std::nullopt;
                                }
                            }
                            return val;
                        };

                        const auto hiOpt = parseHex4();
                        if (!hiOpt) return std::nullopt;
                        unsigned int code = *hiOpt;

                        if (code >= 0xD800u && code <= 0xDBFFu) {
                            if (pos_ + 2 > src_.size() || src_[pos_] != '\\' || src_[pos_ + 1] != 'u') {
                                setError("Missing low surrogate after high surrogate");
                                return std::nullopt;
                            }
                            advance(); // '\\'
                            advance(); // 'u'
                            const auto loOpt = parseHex4();
                            if (!loOpt) return std::nullopt;
                            const unsigned int lo = *loOpt;
                            if (lo < 0xDC00u || lo > 0xDFFFu) {
                                setError("Invalid low surrogate in \\u escape");
                                return std::nullopt;
                            }
                            code = 0x10000u + (((code - 0xD800u) << 10) | (lo - 0xDC00u));
                        } else if (code >= 0xDC00u && code <= 0xDFFFu) {
                            setError("Unexpected lone low surrogate in \\u escape");
                            return std::nullopt;
                        }

                        if (code <= 0x7Fu) {
                            out.push_back(static_cast<char>(code));
                        } else if (code <= 0x7FFu) {
                            out.push_back(static_cast<char>(0xC0u | ((code >> 6) & 0x1Fu)));
                            out.push_back(static_cast<char>(0x80u | (code & 0x3Fu)));
                        } else if (code <= 0xFFFFu) {
                            out.push_back(static_cast<char>(0xE0u | ((code >> 12) & 0x0Fu)));
                            out.push_back(static_cast<char>(0x80u | ((code >> 6) & 0x3Fu)));
                            out.push_back(static_cast<char>(0x80u | (code & 0x3Fu)));
                        } else {
                            out.push_back(static_cast<char>(0xF0u | ((code >> 18) & 0x07u)));
                            out.push_back(static_cast<char>(0x80u | ((code >> 12) & 0x3Fu)));
                            out.push_back(static_cast<char>(0x80u | ((code >> 6) & 0x3Fu)));
                            out.push_back(static_cast<char>(0x80u | (code & 0x3Fu)));
                        }
                        break;
                    }
                    default:
                        setError("Unsupported escape sequence");
                        return std::nullopt;
                }
            } else if (static_cast<unsigned char>(ch) < 0x20) {
                setError("Unescaped control character in string");
                return std::nullopt;
            } else {
                out.push_back(ch);
            }
        }

        setError("Unterminated JSON string");
        return std::nullopt;
    }

    std::optional<JsonValue> parseNumber() {
        const std::size_t start = pos_;
        if (peek() == '-') advance();

        if (pos_ >= src_.size() || !std::isdigit(static_cast<unsigned char>(peek()))) {
            setError("Invalid number format");
            return std::nullopt;
        }
        if (peek() == '0') {
            advance();
        } else {
            while (std::isdigit(static_cast<unsigned char>(peek()))) {
                advance();
            }
        }
        if (peek() == '.') {
            advance();
            if (!std::isdigit(static_cast<unsigned char>(peek()))) {
                setError("Expected digits after decimal point");
                return std::nullopt;
            }
            while (std::isdigit(static_cast<unsigned char>(peek()))) {
                advance();
            }
        }
        if (peek() == 'e' || peek() == 'E') {
            advance();
            if (peek() == '+' || peek() == '-') {
                advance();
            }
            if (!std::isdigit(static_cast<unsigned char>(peek()))) {
                setError("Expected exponent digits");
                return std::nullopt;
            }
            while (std::isdigit(static_cast<unsigned char>(peek()))) {
                advance();
            }
        }

        const std::string_view numSlice = src_.substr(start, pos_ - start);
        double parsed = 0.0;
        const auto [ptr, ec] = std::from_chars(numSlice.data(), numSlice.data() + numSlice.size(), parsed);
        if (ec != std::errc{} || ptr != numSlice.data() + numSlice.size() || !std::isfinite(parsed)) {
            setError("Failed to parse numeric literal");
            return std::nullopt;
        }
        return JsonValue(parsed);
    }

    std::optional<JsonValue> parseArray() {
        advance(); // '['
        skipWhitespace();
        JsonValue::Array arr;
        if (peek() == ']') {
            advance();
            return JsonValue(std::move(arr));
        }

        while (true) {
            auto item = parseValue();
            if (!item) {
                return std::nullopt;
            }
            arr.push_back(std::move(*item));
            skipWhitespace();
            if (peek() == ']') {
                advance();
                return JsonValue(std::move(arr));
            }
            if (peek() != ',') {
                setError("Expected ',' or ']' in array");
                return std::nullopt;
            }
            advance();
        }
    }

    std::optional<JsonValue> parseObject() {
        advance(); // '{'
        skipWhitespace();
        JsonValue::Object obj;
        if (peek() == '}') {
            advance();
            return JsonValue(std::move(obj));
        }

        while (true) {
            skipWhitespace();
            auto key = parseString();
            if (!key) {
                return std::nullopt;
            }
            skipWhitespace();
            if (advance() != ':') {
                setError("Expected ':' after object key");
                return std::nullopt;
            }
            auto val = parseValue();
            if (!val) {
                return std::nullopt;
            }
            obj.insert_or_assign(std::move(*key), std::move(*val));
            skipWhitespace();
            if (peek() == '}') {
                advance();
                return JsonValue(std::move(obj));
            }
            if (peek() != ',') {
                setError("Expected ',' or '}' in object");
                return std::nullopt;
            }
            advance();
        }
    }
};

void writeEscapedString(std::string& out, std::string_view str) {
    out.push_back('"');
    for (const unsigned char ch : str) {
        switch (ch) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (ch < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned int>(ch));
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(ch));
                }
                break;
        }
    }
    out.push_back('"');
}

void writeJsonRecursive(std::string& out, const JsonValue& val, int indentSpaces, int depth) {
    if (val.isNull()) {
        out += "null";
    } else if (const auto* b = val.asBool()) {
        out += (*b ? "true" : "false");
    } else if (const auto* num = val.asNumber()) {
        if (!std::isfinite(*num)) {
            out += "null";
        } else {
            char buf[64];
            const auto [ptr, ec] = std::to_chars(buf, buf + sizeof(buf), *num);
            if (ec == std::errc{}) {
                out.append(buf, static_cast<std::size_t>(ptr - buf));
            } else {
                out += "0";
            }
        }
    } else if (const auto* str = val.asString()) {
        writeEscapedString(out, *str);
    } else if (const auto* arr = val.asArray()) {
        if (arr->empty()) {
            out += "[]";
            return;
        }
        out += "[\n";
        const int nextDepth = depth + 1;
        for (std::size_t i = 0; i < arr->size(); ++i) {
            out.append(static_cast<std::size_t>(nextDepth * indentSpaces), ' ');
            writeJsonRecursive(out, (*arr)[i], indentSpaces, nextDepth);
            if (i + 1 < arr->size()) {
                out += ",";
            }
            out += "\n";
        }
        out.append(static_cast<std::size_t>(depth * indentSpaces), ' ');
        out += "]";
    } else if (const auto* obj = val.asObject()) {
        if (obj->empty()) {
            out += "{}";
            return;
        }
        out += "{\n";
        const int nextDepth = depth + 1;
        std::size_t count = 0;
        for (const auto& [k, v] : *obj) {
            out.append(static_cast<std::size_t>(nextDepth * indentSpaces), ' ');
            writeEscapedString(out, k);
            out += ": ";
            writeJsonRecursive(out, v, indentSpaces, nextDepth);
            if (++count < obj->size()) {
                out += ",";
            }
            out += "\n";
        }
        out.append(static_cast<std::size_t>(depth * indentSpaces), ' ');
        out += "}";
    }
}

} // namespace

JsonParseResult parseJson(std::string_view text) {
    return Parser(text).parse();
}

std::string stringifyJson(const JsonValue& root, int indentSpaces) {
    std::string out;
    out.reserve(1024);
    writeJsonRecursive(out, root, std::max(0, indentSpaces), 0);
    out.push_back('\n');
    return out;
}
