#include "json.h"

#include <charconv>
#include <cmath>
#include <cstdio>
#include <stdexcept>

namespace json {

Value Value::makeObject() {
    Value v;
    v.type = Type::Object;
    return v;
}

Value Value::makeArray() {
    Value v;
    v.type = Type::Array;
    return v;
}

Value Value::makeNumber(double n) {
    Value v;
    v.type = Type::Number;
    v.number = n;
    return v;
}

Value Value::makeString(std::string s) {
    Value v;
    v.type = Type::String;
    v.string = std::move(s);
    return v;
}

Value Value::makeBool(bool b) {
    Value v;
    v.type = Type::Bool;
    v.boolean = b;
    return v;
}

const Value* Value::find(const std::string& key) const {
    for (const auto& kv : object) {
        if (kv.first == key) return &kv.second;
    }
    return nullptr;
}

Value* Value::find(const std::string& key) {
    for (auto& kv : object) {
        if (kv.first == key) return &kv.second;
    }
    return nullptr;
}

namespace {

void appendUtf8(std::string& out, unsigned cp) {
    if (cp <= 0x7F) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

class Parser {
public:
    explicit Parser(const std::string& text) : text_(text) {}

    Value parseDocument() {
        skipSpace();
        Value v = parseValue(0);
        skipSpace();
        if (pos_ != text_.size()) fail("trailing characters");
        return v;
    }

private:
    [[noreturn]] void fail(const char* what) const {
        throw std::runtime_error(std::string("JSON: ") + what + " at byte " + std::to_string(pos_));
    }

    void skipSpace() {
        while (pos_ < text_.size()) {
            char c = text_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                ++pos_;
            } else {
                break;
            }
        }
    }

    char peek() const {
        if (pos_ >= text_.size()) fail("unexpected end of input");
        return text_[pos_];
    }

    bool consume(char c) {
        if (pos_ < text_.size() && text_[pos_] == c) {
            ++pos_;
            return true;
        }
        return false;
    }

    void expect(char c) {
        if (!consume(c)) fail("unexpected character");
    }

    Value parseValue(int depth) {
        if (depth > 64) fail("nesting too deep");
        skipSpace();
        char c = peek();
        switch (c) {
            case '{': return parseObject(depth);
            case '[': return parseArray(depth);
            case '"': {
                Value v;
                v.type = Value::Type::String;
                v.string = parseString();
                return v;
            }
            case 't': {
                expectLiteral("true");
                return Value::makeBool(true);
            }
            case 'f': {
                expectLiteral("false");
                return Value::makeBool(false);
            }
            case 'n': {
                expectLiteral("null");
                return Value();
            }
            default:
                if (c == '-' || (c >= '0' && c <= '9')) return parseNumber();
                fail("invalid value");
        }
    }

    void expectLiteral(const char* literal) {
        for (const char* p = literal; *p; ++p) {
            if (pos_ >= text_.size() || text_[pos_] != *p) fail("invalid literal");
            ++pos_;
        }
    }

    Value parseObject(int depth) {
        expect('{');
        Value v = Value::makeObject();
        skipSpace();
        if (consume('}')) return v;
        for (;;) {
            skipSpace();
            if (peek() != '"') fail("expected object key");
            std::string key = parseString();
            skipSpace();
            expect(':');
            Value item = parseValue(depth + 1);
            if (Value* existing = v.find(key)) {
                *existing = std::move(item);
            } else {
                v.object.emplace_back(std::move(key), std::move(item));
            }
            skipSpace();
            if (consume('}')) break;
            expect(',');
        }
        return v;
    }

    Value parseArray(int depth) {
        expect('[');
        Value v = Value::makeArray();
        skipSpace();
        if (consume(']')) return v;
        for (;;) {
            v.array.push_back(parseValue(depth + 1));
            skipSpace();
            if (consume(']')) break;
            expect(',');
        }
        return v;
    }

    unsigned parseHex4() {
        if (pos_ + 4 > text_.size()) fail("truncated unicode escape");
        unsigned cp = 0;
        for (int i = 0; i < 4; ++i) {
            char c = text_[pos_++];
            cp <<= 4;
            if (c >= '0' && c <= '9') cp |= static_cast<unsigned>(c - '0');
            else if (c >= 'a' && c <= 'f') cp |= static_cast<unsigned>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') cp |= static_cast<unsigned>(c - 'A' + 10);
            else fail("invalid unicode escape");
        }
        return cp;
    }

    std::string parseString() {
        expect('"');
        std::string out;
        for (;;) {
            if (pos_ >= text_.size()) fail("unterminated string");
            unsigned char c = static_cast<unsigned char>(text_[pos_++]);
            if (c == '"') break;
            if (c == '\\') {
                if (pos_ >= text_.size()) fail("unterminated escape");
                char e = text_[pos_++];
                switch (e) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case 'u': {
                        unsigned cp = parseHex4();
                        if (cp >= 0xD800 && cp <= 0xDBFF) {
                            if (pos_ + 2 > text_.size() || text_[pos_] != '\\' || text_[pos_ + 1] != 'u') {
                                fail("missing low surrogate");
                            }
                            pos_ += 2;
                            unsigned lo = parseHex4();
                            if (lo < 0xDC00 || lo > 0xDFFF) fail("invalid low surrogate");
                            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                        }
                        appendUtf8(out, cp);
                        break;
                    }
                    default: fail("invalid escape");
                }
            } else {
                if (c < 0x20) fail("control character in string");
                out.push_back(static_cast<char>(c));
            }
        }
        return out;
    }

    Value parseNumber() {
        size_t start = pos_;
        if (consume('-')) {}
        if (consume('0')) {
            // leading zero is only valid alone
        } else {
            if (pos_ >= text_.size() || text_[pos_] < '1' || text_[pos_] > '9') fail("invalid number");
            while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') ++pos_;
        }
        if (consume('.')) {
            if (pos_ >= text_.size() || text_[pos_] < '0' || text_[pos_] > '9') fail("invalid fraction");
            while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') ++pos_;
        }
        if (pos_ < text_.size() && (text_[pos_] == 'e' || text_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < text_.size() && (text_[pos_] == '+' || text_[pos_] == '-')) ++pos_;
            if (pos_ >= text_.size() || text_[pos_] < '0' || text_[pos_] > '9') fail("invalid exponent");
            while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') ++pos_;
        }
        double value = 0.0;
        auto result = std::from_chars(text_.data() + start, text_.data() + pos_, value);
        if (result.ec != std::errc()) fail("number out of range");
        return Value::makeNumber(value);
    }

    const std::string& text_;
    size_t pos_ = 0;
};

void writeEscaped(std::string& out, const std::string& s) {
    out.push_back('"');
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
        }
    }
    out.push_back('"');
}

std::string numberToString(double v) {
    if (!std::isfinite(v)) return "0";
    if (v == std::floor(v) && std::abs(v) < 1e15) {
        return std::to_string(static_cast<long long>(v));
    }
    char buf[64];
    auto result = std::to_chars(buf, buf + sizeof(buf), v);
    if (result.ec == std::errc()) return std::string(buf, result.ptr);
    std::snprintf(buf, sizeof(buf), "%.17g", v);
    return buf;
}

bool isPrimitiveArray(const Value& v) {
    for (const auto& item : v.array) {
        if (item.type == Value::Type::Array || item.type == Value::Type::Object) return false;
    }
    return true;
}

void writeValue(std::string& out, const Value& v, int depth) {
    const std::string pad(static_cast<size_t>(depth + 1) * 2, ' ');
    const std::string closePad(static_cast<size_t>(depth) * 2, ' ');
    switch (v.type) {
        case Value::Type::Null: out += "null"; break;
        case Value::Type::Bool: out += v.boolean ? "true" : "false"; break;
        case Value::Type::Number: out += numberToString(v.number); break;
        case Value::Type::String: writeEscaped(out, v.string); break;
        case Value::Type::Array: {
            if (v.array.empty()) {
                out += "[]";
                break;
            }
            if (isPrimitiveArray(v)) {
                out.push_back('[');
                for (size_t i = 0; i < v.array.size(); ++i) {
                    if (i) out += ", ";
                    writeValue(out, v.array[i], depth + 1);
                }
                out.push_back(']');
                break;
            }
            out += "[\n";
            for (size_t i = 0; i < v.array.size(); ++i) {
                out += pad;
                writeValue(out, v.array[i], depth + 1);
                if (i + 1 < v.array.size()) out.push_back(',');
                out.push_back('\n');
            }
            out += closePad + "]";
            break;
        }
        case Value::Type::Object: {
            if (v.object.empty()) {
                out += "{}";
                break;
            }
            out += "{\n";
            for (size_t i = 0; i < v.object.size(); ++i) {
                out += pad;
                writeEscaped(out, v.object[i].first);
                out += ": ";
                writeValue(out, v.object[i].second, depth + 1);
                if (i + 1 < v.object.size()) out.push_back(',');
                out.push_back('\n');
            }
            out += closePad + "}";
            break;
        }
    }
}

} // namespace

Value parse(const std::string& text) {
    Parser parser(text);
    return parser.parseDocument();
}

std::string serialize(const Value& value) {
    std::string out;
    writeValue(out, value, 0);
    out.push_back('\n');
    return out;
}

} // namespace json
