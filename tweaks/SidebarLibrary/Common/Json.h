#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace SL {

class JsonValue {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    using Array = std::vector<JsonValue>;
    using Object = std::map<std::string, JsonValue>;

    JsonValue() : m_type(Type::Null) {}
    JsonValue(std::nullptr_t) : m_type(Type::Null) {}
    JsonValue(bool b) : m_type(Type::Bool), m_bool(b) {}
    JsonValue(double n) : m_type(Type::Number), m_num(n) {}
    JsonValue(int n) : m_type(Type::Number), m_num(static_cast<double>(n)) {}
    JsonValue(int64_t n) : m_type(Type::Number), m_num(static_cast<double>(n)) {}
    JsonValue(size_t n) : m_type(Type::Number), m_num(static_cast<double>(n)) {}
    JsonValue(std::string s) : m_type(Type::String), m_str(std::move(s)) {}
    JsonValue(const char* s) : m_type(Type::String), m_str(s ? s : "") {}
    JsonValue(Array a) : m_type(Type::Array), m_arr(std::move(a)) {}
    JsonValue(Object o) : m_type(Type::Object), m_obj(std::move(o)) {}

    Type type() const { return m_type; }
    bool isNull() const { return m_type == Type::Null; }
    bool isBool() const { return m_type == Type::Bool; }
    bool isNumber() const { return m_type == Type::Number; }
    bool isString() const { return m_type == Type::String; }
    bool isArray() const { return m_type == Type::Array; }
    bool isObject() const { return m_type == Type::Object; }

    bool asBool(bool def = false) const { return m_type == Type::Bool ? m_bool : def; }
    double asDouble(double def = 0.0) const { return m_type == Type::Number ? m_num : def; }
    int64_t asInt64(int64_t def = 0) const { return m_type == Type::Number ? static_cast<int64_t>(m_num) : def; }
    const std::string& asString() const { static const std::string kEmpty; return m_type == Type::String ? m_str : kEmpty; }
    const Array& asArray() const { static const Array kEmpty; return m_type == Type::Array ? m_arr : kEmpty; }
    const Object& asObject() const { static const Object kEmpty; return m_type == Type::Object ? m_obj : kEmpty; }
    Array& mutableArray() { return m_arr; }
    Object& mutableObject() { return m_obj; }

    bool has(const std::string& key) const {
        return m_type == Type::Object && m_obj.find(key) != m_obj.end();
    }
    const JsonValue& at(const std::string& key) const {
        static const JsonValue kNull;
        if (m_type != Type::Object) return kNull;
        auto it = m_obj.find(key);
        return it != m_obj.end() ? it->second : kNull;
    }
    void set(const std::string& key, JsonValue val) {
        if (m_type != Type::Object) { m_type = Type::Object; m_obj.clear(); }
        m_obj[key] = std::move(val);
    }
    void push(JsonValue val) {
        if (m_type != Type::Array) { m_type = Type::Array; m_arr.clear(); }
        m_arr.push_back(std::move(val));
    }

    bool equals(const JsonValue& other) const;

    static bool Parse(const std::string& input, JsonValue& out, std::string* err = nullptr);
    std::string Stringify(bool pretty = false) const;

    static bool ReadFile(const std::wstring& path, JsonValue& out, size_t maxBytes = 32 * 1024 * 1024, std::string* err = nullptr);
    static bool WriteFileAtomic(const std::wstring& path, const JsonValue& value, bool pretty = false, std::string* err = nullptr);

private:
    Type m_type = Type::Null;
    bool m_bool = false;
    double m_num = 0.0;
    std::string m_str;
    Array m_arr;
    Object m_obj;
};

} // namespace SL
