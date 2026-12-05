// Minimal JSON value / parser / serializer used for the configuration file.
// Platform independent (no Win32 dependency) so it can be unit tested anywhere.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace mm::json {

class Value;
using Array = std::vector<Value>;
using Member = std::pair<std::string, Value>;
using Object = std::vector<Member>;  // keeps insertion order for stable, diff-friendly output

class Value {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    Value() = default;
    Value(std::nullptr_t) {}
    Value(bool b) : type_(Type::Bool), bool_(b) {}
    Value(int v) : type_(Type::Number), num_(v) {}
    Value(unsigned v) : type_(Type::Number), num_(v) {}
    Value(int64_t v) : type_(Type::Number), num_(static_cast<double>(v)) {}
    Value(double v) : type_(Type::Number), num_(v) {}
    Value(const char* s) : type_(Type::String), str_(s) {}
    Value(std::string s) : type_(Type::String), str_(std::move(s)) {}
    Value(std::string_view s) : type_(Type::String), str_(s) {}
    Value(Array a) : type_(Type::Array), arr_(std::move(a)) {}
    Value(Object o) : type_(Type::Object), obj_(std::move(o)) {}

    static Value object() { return Value(Object{}); }
    static Value array() { return Value(Array{}); }

    Type type() const { return type_; }
    bool isNull() const { return type_ == Type::Null; }
    bool isBool() const { return type_ == Type::Bool; }
    bool isNumber() const { return type_ == Type::Number; }
    bool isString() const { return type_ == Type::String; }
    bool isArray() const { return type_ == Type::Array; }
    bool isObject() const { return type_ == Type::Object; }

    bool asBool(bool def = false) const { return isBool() ? bool_ : def; }
    double asNumber(double def = 0.0) const { return isNumber() ? num_ : def; }
    int asInt(int def = 0) const;
    std::string asString(const std::string& def = {}) const { return isString() ? str_ : def; }
    const std::string& str() const { return str_; }

    const Array& asArray() const;
    Array& asArray();
    const Object& asObject() const;
    Object& asObject();

    // Object access. find() returns nullptr when missing or when this is not an object.
    const Value* find(std::string_view key) const;
    // Returns a shared null value when missing.
    const Value& operator[](std::string_view key) const;
    // Inserts (converting this value into an object if needed).
    Value& set(std::string_view key, Value v);
    bool contains(std::string_view key) const { return find(key) != nullptr; }

    void push(Value v);
    size_t size() const;

    bool operator==(const Value& o) const;
    bool operator!=(const Value& o) const { return !(*this == o); }

private:
    Type type_ = Type::Null;
    bool bool_ = false;
    double num_ = 0.0;
    std::string str_;
    Array arr_;
    Object obj_;
};

struct ParseResult {
    bool ok = false;
    Value value;
    std::string error;  // human readable, includes offset
};

ParseResult parse(std::string_view text);

// indent < 0 => compact single line output.
std::string serialize(const Value& v, int indent = 2);

}  // namespace mm::json
