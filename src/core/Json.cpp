#include "core/Json.h"

#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace mm::json {

namespace {
const Value kNull;
const Array kEmptyArray;
const Object kEmptyObject;
}  // namespace

int Value::asInt(int def) const {
    if (!isNumber() || !std::isfinite(num_)) return def;
    if (num_ > 2147483647.0) return 2147483647;
    if (num_ < -2147483648.0) return -2147483647 - 1;
    return static_cast<int>(std::lround(num_));
}

const Array& Value::asArray() const { return isArray() ? arr_ : kEmptyArray; }
Array& Value::asArray() {
    if (!isArray()) {
        *this = Value(Array{});
    }
    return arr_;
}
const Object& Value::asObject() const { return isObject() ? obj_ : kEmptyObject; }
Object& Value::asObject() {
    if (!isObject()) {
        *this = Value(Object{});
    }
    return obj_;
}

const Value* Value::find(std::string_view key) const {
    if (!isObject()) return nullptr;
    for (const auto& m : obj_) {
        if (m.first == key) return &m.second;
    }
    return nullptr;
}

const Value& Value::operator[](std::string_view key) const {
    const Value* v = find(key);
    return v ? *v : kNull;
}

Value& Value::set(std::string_view key, Value v) {
    Object& o = asObject();
    for (auto& m : o) {
        if (m.first == key) {
            m.second = std::move(v);
            return m.second;
        }
    }
    o.emplace_back(std::string(key), std::move(v));
    return o.back().second;
}

void Value::push(Value v) { asArray().push_back(std::move(v)); }

size_t Value::size() const {
    if (isArray()) return arr_.size();
    if (isObject()) return obj_.size();
    return 0;
}

bool Value::operator==(const Value& o) const {
    if (type_ != o.type_) return false;
    switch (type_) {
        case Type::Null: return true;
        case Type::Bool: return bool_ == o.bool_;
        case Type::Number: return num_ == o.num_;
        case Type::String: return str_ == o.str_;
        case Type::Array: return arr_ == o.arr_;
        case Type::Object: return obj_ == o.obj_;
    }
    return false;
}

// ---------------------------------------------------------------- parser

namespace {

class Parser {
public:
    explicit Parser(std::string_view t) : t_(t) {}

    ParseResult run() {
        ParseResult r;
        skipWs();
        if (!parseValue(r.value, 0)) {
            r.error = err_ + " (offset " + std::to_string(pos_) + ")";
            return r;
        }
        skipWs();
        if (pos_ != t_.size()) {
            r.error = "trailing characters (offset " + std::to_string(pos_) + ")";
            return r;
        }
        r.ok = true;
        return r;
    }

private:
    static constexpr int kMaxDepth = 256;

    void skipWs() {
        while (pos_ < t_.size()) {
            char c = t_[pos_];
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
                ++pos_;
            } else {
                break;
            }
        }
    }

    bool fail(const char* msg) {
        if (err_.empty()) err_ = msg;
        return false;
    }

    bool literal(std::string_view word) {
        if (t_.substr(pos_, word.size()) == word) {
            pos_ += word.size();
            return true;
        }
        return false;
    }

    bool parseValue(Value& out, int depth) {
        if (depth > kMaxDepth) return fail("nesting too deep");
        if (pos_ >= t_.size()) return fail("unexpected end of input");
        char c = t_[pos_];
        switch (c) {
            case '{': return parseObject(out, depth);
            case '[': return parseArray(out, depth);
            case '"': {
                std::string s;
                if (!parseString(s)) return false;
                out = Value(std::move(s));
                return true;
            }
            case 't':
                if (literal("true")) { out = Value(true); return true; }
                return fail("invalid literal");
            case 'f':
                if (literal("false")) { out = Value(false); return true; }
                return fail("invalid literal");
            case 'n':
                if (literal("null")) { out = Value(); return true; }
                return fail("invalid literal");
            default:
                if (c == '-' || (c >= '0' && c <= '9')) return parseNumber(out);
                return fail("unexpected character");
        }
    }

    bool parseNumber(Value& out) {
        size_t start = pos_;
        if (t_[pos_] == '-') ++pos_;
        auto digits = [&] {
            size_t s = pos_;
            while (pos_ < t_.size() && t_[pos_] >= '0' && t_[pos_] <= '9') ++pos_;
            return pos_ > s;
        };
        if (!digits()) return fail("invalid number");
        if (pos_ < t_.size() && t_[pos_] == '.') {
            ++pos_;
            if (!digits()) return fail("invalid number");
        }
        if (pos_ < t_.size() && (t_[pos_] == 'e' || t_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < t_.size() && (t_[pos_] == '+' || t_[pos_] == '-')) ++pos_;
            if (!digits()) return fail("invalid number");
        }
        double d = 0.0;
        auto res = std::from_chars(t_.data() + start, t_.data() + pos_, d);
        if (res.ec != std::errc()) return fail("invalid number");
        out = Value(d);
        return true;
    }

    static void appendUtf8(std::string& s, uint32_t cp) {
        if (cp < 0x80) {
            s.push_back(static_cast<char>(cp));
        } else if (cp < 0x800) {
            s.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            s.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp < 0x10000) {
            s.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            s.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            s.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else {
            s.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            s.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            s.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            s.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }

    bool hex4(uint32_t& out) {
        if (pos_ + 4 > t_.size()) return fail("bad unicode escape");
        uint32_t v = 0;
        for (int i = 0; i < 4; ++i) {
            char c = t_[pos_++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') v |= static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= static_cast<uint32_t>(c - 'A' + 10);
            else return fail("bad unicode escape");
        }
        out = v;
        return true;
    }

    bool parseString(std::string& out) {
        ++pos_;  // opening quote
        while (true) {
            if (pos_ >= t_.size()) return fail("unterminated string");
            char c = t_[pos_++];
            if (c == '"') return true;
            if (static_cast<unsigned char>(c) < 0x20) return fail("control character in string");
            if (c != '\\') {
                out.push_back(c);
                continue;
            }
            if (pos_ >= t_.size()) return fail("unterminated escape");
            char e = t_[pos_++];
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
                    uint32_t cp = 0;
                    if (!hex4(cp)) return false;
                    if (cp >= 0xD800 && cp <= 0xDBFF) {
                        uint32_t lo = 0;
                        if (pos_ + 2 <= t_.size() && t_[pos_] == '\\' && t_[pos_ + 1] == 'u') {
                            pos_ += 2;
                            if (!hex4(lo)) return false;
                            if (lo >= 0xDC00 && lo <= 0xDFFF) {
                                cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                            } else {
                                return fail("invalid surrogate pair");
                            }
                        } else {
                            return fail("lone surrogate");
                        }
                    }
                    appendUtf8(out, cp);
                    break;
                }
                default: return fail("invalid escape");
            }
        }
    }

    bool parseArray(Value& out, int depth) {
        ++pos_;
        Array a;
        skipWs();
        if (pos_ < t_.size() && t_[pos_] == ']') {
            ++pos_;
            out = Value(std::move(a));
            return true;
        }
        while (true) {
            skipWs();
            Value v;
            if (!parseValue(v, depth + 1)) return false;
            a.push_back(std::move(v));
            skipWs();
            if (pos_ >= t_.size()) return fail("unterminated array");
            char c = t_[pos_++];
            if (c == ']') break;
            if (c != ',') return fail("expected ',' or ']'");
        }
        out = Value(std::move(a));
        return true;
    }

    bool parseObject(Value& out, int depth) {
        ++pos_;
        Object o;
        skipWs();
        if (pos_ < t_.size() && t_[pos_] == '}') {
            ++pos_;
            out = Value(std::move(o));
            return true;
        }
        while (true) {
            skipWs();
            if (pos_ >= t_.size() || t_[pos_] != '"') return fail("expected string key");
            std::string key;
            if (!parseString(key)) return false;
            skipWs();
            if (pos_ >= t_.size() || t_[pos_] != ':') return fail("expected ':'");
            ++pos_;
            skipWs();
            Value v;
            if (!parseValue(v, depth + 1)) return false;
            // Last duplicate wins, mirroring most JSON implementations.
            bool replaced = false;
            for (auto& m : o) {
                if (m.first == key) {
                    m.second = std::move(v);
                    replaced = true;
                    break;
                }
            }
            if (!replaced) o.emplace_back(std::move(key), std::move(v));
            skipWs();
            if (pos_ >= t_.size()) return fail("unterminated object");
            char c = t_[pos_++];
            if (c == '}') break;
            if (c != ',') return fail("expected ',' or '}'");
        }
        out = Value(std::move(o));
        return true;
    }

    std::string_view t_;
    size_t pos_ = 0;
    std::string err_;
};

void writeString(std::string& out, const std::string& s) {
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

void writeNumber(std::string& out, double d) {
    if (!std::isfinite(d)) {
        out += "null";
        return;
    }
    if (d == std::floor(d) && std::fabs(d) < 9.0e15) {
        out += std::to_string(static_cast<long long>(d));
        return;
    }
    char buf[64];
    auto res = std::to_chars(buf, buf + sizeof(buf), d);
    out.append(buf, res.ptr);
}

void writeIndent(std::string& out, int indent, int level) {
    if (indent < 0) return;
    out.push_back('\n');
    out.append(static_cast<size_t>(indent * level), ' ');
}

void writeValue(std::string& out, const Value& v, int indent, int level) {
    switch (v.type()) {
        case Value::Type::Null: out += "null"; break;
        case Value::Type::Bool: out += v.asBool() ? "true" : "false"; break;
        case Value::Type::Number: writeNumber(out, v.asNumber()); break;
        case Value::Type::String: writeString(out, v.str()); break;
        case Value::Type::Array: {
            const Array& a = v.asArray();
            if (a.empty()) {
                out += "[]";
                break;
            }
            out.push_back('[');
            for (size_t i = 0; i < a.size(); ++i) {
                if (i) out.push_back(',');
                writeIndent(out, indent, level + 1);
                writeValue(out, a[i], indent, level + 1);
            }
            writeIndent(out, indent, level);
            out.push_back(']');
            break;
        }
        case Value::Type::Object: {
            const Object& o = v.asObject();
            if (o.empty()) {
                out += "{}";
                break;
            }
            out.push_back('{');
            for (size_t i = 0; i < o.size(); ++i) {
                if (i) out.push_back(',');
                writeIndent(out, indent, level + 1);
                writeString(out, o[i].first);
                out += indent < 0 ? ":" : ": ";
                writeValue(out, o[i].second, indent, level + 1);
            }
            writeIndent(out, indent, level);
            out.push_back('}');
            break;
        }
    }
}

}  // namespace

ParseResult parse(std::string_view text) {
    // Tolerate a UTF-8 BOM (Notepad likes to add one).
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF &&
        static_cast<unsigned char>(text[1]) == 0xBB && static_cast<unsigned char>(text[2]) == 0xBF) {
        text.remove_prefix(3);
    }
    return Parser(text).run();
}

std::string serialize(const Value& v, int indent) {
    std::string out;
    writeValue(out, v, indent, 0);
    if (indent >= 0) out.push_back('\n');
    return out;
}

}  // namespace mm::json
