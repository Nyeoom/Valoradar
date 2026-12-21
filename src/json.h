#pragma once

#include <string>
#include <utility>
#include <vector>

namespace json {

struct Value {
    enum class Type { Null, Bool, Number, String, Array, Object };

    Type type = Type::Null;
    bool boolean = false;
    double number = 0.0;
    std::string string;
    std::vector<Value> array;
    std::vector<std::pair<std::string, Value>> object;

    static Value makeObject();
    static Value makeArray();
    static Value makeNumber(double v);
    static Value makeString(std::string v);
    static Value makeBool(bool v);

    const Value* find(const std::string& key) const;
    Value* find(const std::string& key);
};

// Throws std::runtime_error with a byte offset on malformed input.
Value parse(const std::string& text);

// Pretty-prints with two-space indentation; arrays of primitives stay inline.
std::string serialize(const Value& value);

} // namespace json
