#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace s2m_zones
{

class JsonValue
{
public:
    enum class Type : uint8_t
    {
        Null = 0,
        Bool,
        Number,
        String,
        Array,
        Object
    };

    using Array = std::vector<JsonValue>;
    using Object = std::map<std::string, JsonValue, std::less<>>;

    JsonValue() = default;
    JsonValue(std::nullptr_t) {}
    JsonValue(bool b) : m_type(Type::Bool), m_bool(b) {}
    JsonValue(int i) : m_type(Type::Number), m_number(static_cast<double>(i)) {}
    JsonValue(int64_t i) : m_type(Type::Number), m_number(static_cast<double>(i)) {}
    JsonValue(uint64_t i) : m_type(Type::Number), m_number(static_cast<double>(i)) {}
    JsonValue(double d) : m_type(Type::Number), m_number(d) {}
    JsonValue(float f) : m_type(Type::Number), m_number(static_cast<double>(f)) {}
    JsonValue(const char* s) : m_type(Type::String), m_string(s ? s : "") {}
    JsonValue(std::string s) : m_type(Type::String), m_string(std::move(s)) {}
    JsonValue(std::string_view s) : m_type(Type::String), m_string(s) {}
    JsonValue(Array arr) : m_type(Type::Array), m_array(std::move(arr)) {}
    JsonValue(Object obj) : m_type(Type::Object), m_object(std::move(obj)) {}

    static JsonValue MakeArray() { return JsonValue(Array{}); }
    static JsonValue MakeObject() { return JsonValue(Object{}); }

    Type GetType() const { return m_type; }
    bool IsNull() const { return m_type == Type::Null; }
    bool IsBool() const { return m_type == Type::Bool; }
    bool IsNumber() const { return m_type == Type::Number; }
    bool IsString() const { return m_type == Type::String; }
    bool IsArray() const { return m_type == Type::Array; }
    bool IsObject() const { return m_type == Type::Object; }

    bool AsBool(bool def = false) const { return IsBool() ? m_bool : def; }
    double AsDouble(double def = 0.0) const { return IsNumber() ? m_number : def; }
    float AsFloat(float def = 0.0f) const { return IsNumber() ? static_cast<float>(m_number) : def; }
    int AsInt(int def = 0) const { return IsNumber() ? static_cast<int>(m_number) : def; }
    int64_t AsInt64(int64_t def = 0) const { return IsNumber() ? static_cast<int64_t>(m_number) : def; }
    uint64_t AsUInt64(uint64_t def = 0) const
    {
        if (IsNumber() && m_number >= 0.0) return static_cast<uint64_t>(m_number);
        if (IsString())
        {
            try { return std::stoull(m_string); } catch (...) {}
        }
        return def;
    }
    const std::string& AsString() const { return m_string; }
    std::string AsStringOr(std::string_view def) const { return IsString() ? m_string : std::string(def); }

    const Array& AsArray() const { return m_array; }
    Array& AsArrayMut() { m_type = Type::Array; return m_array; }

    const Object& AsObject() const { return m_object; }
    Object& AsObjectMut() { m_type = Type::Object; return m_object; }

    const JsonValue* Find(std::string_view key) const
    {
        if (!IsObject()) return nullptr;
        auto it = m_object.find(key);
        return it != m_object.end() ? &it->second : nullptr;
    }

    void Set(std::string key, JsonValue val)
    {
        m_type = Type::Object;
        m_object[std::move(key)] = std::move(val);
    }

    void Push(JsonValue val)
    {
        m_type = Type::Array;
        m_array.push_back(std::move(val));
    }

    bool GetBool(std::string_view key, bool def = false) const
    {
        const JsonValue* v = Find(key);
        return v ? v->AsBool(def) : def;
    }
    int GetInt(std::string_view key, int def = 0) const
    {
        const JsonValue* v = Find(key);
        return v ? v->AsInt(def) : def;
    }
    int64_t GetInt64(std::string_view key, int64_t def = 0) const
    {
        const JsonValue* v = Find(key);
        return v ? v->AsInt64(def) : def;
    }
    uint64_t GetUInt64(std::string_view key, uint64_t def = 0) const
    {
        const JsonValue* v = Find(key);
        return v ? v->AsUInt64(def) : def;
    }
    float GetFloat(std::string_view key, float def = 0.0f) const
    {
        const JsonValue* v = Find(key);
        return v ? v->AsFloat(def) : def;
    }
    double GetDouble(std::string_view key, double def = 0.0) const
    {
        const JsonValue* v = Find(key);
        return v ? v->AsDouble(def) : def;
    }
    std::string GetString(std::string_view key, std::string_view def = "") const
    {
        const JsonValue* v = Find(key);
        return v ? v->AsStringOr(def) : std::string(def);
    }

private:
    Type m_type = Type::Null;
    bool m_bool = false;
    double m_number = 0.0;
    std::string m_string;
    Array m_array;
    Object m_object;
};

class MiniJson
{
public:
    static bool Parse(std::string_view input, JsonValue& outValue, std::string* outError = nullptr);
    static std::string Serialize(const JsonValue& value, bool pretty = true);
};

} // namespace s2m_zones
