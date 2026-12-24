#include "Json.h"

#define NOMINMAX
#include <windows.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace SL {
namespace {

void AppendUtf8(std::string& out, uint32_t cp) {
    if (cp <= 0x7F) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0x10FFFF) {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

class Parser {
public:
    Parser(const char* s, size_t n) : p(s), end(s + n) {}

    bool parse(JsonValue& out, std::string* err) {
        skipWs();
        // Skip UTF-8 BOM if present
        if (end - p >= 3 && static_cast<unsigned char>(p[0]) == 0xEF &&
            static_cast<unsigned char>(p[1]) == 0xBB &&
            static_cast<unsigned char>(p[2]) == 0xBF) {
            p += 3;
            skipWs();
        }
        if (!parseValue(out, 0)) {
            if (err) *err = m_err.empty() ? "Invalid JSON" : m_err;
            return false;
        }
        skipWs();
        if (p != end) {
            if (err) *err = "Trailing characters after JSON";
            return false;
        }
        return true;
    }

private:
    const char* p;
    const char* end;
    std::string m_err;

    void skipWs() {
        while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) ++p;
    }

    bool parseHex4(uint32_t& out) {
        if (end - p < 4) return false;
        uint32_t v = 0;
        for (int i = 0; i < 4; ++i) {
            char c = p[i];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') v |= static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= static_cast<uint32_t>(c - 'A' + 10);
            else return false;
        }
        p += 4;
        out = v;
        return true;
    }

    bool parseString(std::string& out) {
        if (p >= end || *p != '"') { m_err = "Expected string"; return false; }
        ++p;
        out.clear();
        while (p < end) {
            unsigned char c = static_cast<unsigned char>(*p++);
            if (c == '"') return true;
            if (c == '\\') {
                if (p >= end) { m_err = "Unterminated escape"; return false; }
                char e = *p++;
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
                        if (!parseHex4(cp)) { m_err = "Invalid unicode escape"; return false; }
                        if (cp >= 0xD800 && cp <= 0xDBFF) {
                            if (end - p >= 2 && p[0] == '\\' && p[1] == 'u') {
                                p += 2;
                                uint32_t low = 0;
                                if (!parseHex4(low) || low < 0xDC00 || low > 0xDFFF) {
                                    m_err = "Invalid surrogate pair";
                                    return false;
                                }
                                cp = 0x10000 + (((cp - 0xD800) << 10) | (low - 0xDC00));
                            } else {
                                m_err = "Missing low surrogate";
                                return false;
                            }
                        }
                        AppendUtf8(out, cp);
                        break;
                    }
                    default: m_err = "Invalid escape sequence"; return false;
                }
            } else if (c < 0x20) {
                m_err = "Control character in string";
                return false;
            } else {
                out.push_back(static_cast<char>(c));
            }
        }
        m_err = "Unterminated string";
        return false;
    }

    bool parseNumber(double& out) {
        const char* start = p;
        if (p < end && *p == '-') ++p;
        if (p >= end) return false;
        if (*p == '0') {
            ++p;
        } else if (*p >= '1' && *p <= '9') {
            while (p < end && *p >= '0' && *p <= '9') ++p;
        } else {
            return false;
        }
        if (p < end && *p == '.') {
            ++p;
            if (p >= end || *p < '0' || *p > '9') return false;
            while (p < end && *p >= '0' && *p <= '9') ++p;
        }
        if (p < end && (*p == 'e' || *p == 'E')) {
            ++p;
            if (p < end && (*p == '+' || *p == '-')) ++p;
            if (p >= end || *p < '0' || *p > '9') return false;
            while (p < end && *p >= '0' && *p <= '9') ++p;
        }
        std::string tmp(start, static_cast<size_t>(p - start));
        char* endPtr = nullptr;
        out = std::strtod(tmp.c_str(), &endPtr);
        if (!std::isfinite(out)) {
            m_err = "Non-finite number";
            return false;
        }
        return true;
    }

    bool parseValue(JsonValue& out, int depth) {
        if (depth > 64) { m_err = "Nesting too deep"; return false; }
        skipWs();
        if (p >= end) { m_err = "Unexpected end of input"; return false; }
        char c = *p;
        if (c == 'n') {
            if (end - p >= 4 && std::memcmp(p, "null", 4) == 0) { p += 4; out = JsonValue(); return true; }
            m_err = "Invalid token"; return false;
        }
        if (c == 't') {
            if (end - p >= 4 && std::memcmp(p, "true", 4) == 0) { p += 4; out = JsonValue(true); return true; }
            m_err = "Invalid token"; return false;
        }
        if (c == 'f') {
            if (end - p >= 5 && std::memcmp(p, "false", 5) == 0) { p += 5; out = JsonValue(false); return true; }
            m_err = "Invalid token"; return false;
        }
        if (c == '"') {
            std::string s;
            if (!parseString(s)) return false;
            out = JsonValue(std::move(s));
            return true;
        }
        if (c == '[') {
            ++p;
            skipWs();
            JsonValue::Array arr;
            if (p < end && *p == ']') { ++p; out = JsonValue(std::move(arr)); return true; }
            while (p < end) {
                JsonValue item;
                if (!parseValue(item, depth + 1)) return false;
                arr.push_back(std::move(item));
                skipWs();
                if (p < end && *p == ',') { ++p; continue; }
                if (p < end && *p == ']') { ++p; out = JsonValue(std::move(arr)); return true; }
                m_err = "Expected ',' or ']'";
                return false;
            }
            m_err = "Unterminated array";
            return false;
        }
        if (c == '{') {
            ++p;
            skipWs();
            JsonValue::Object obj;
            if (p < end && *p == '}') { ++p; out = JsonValue(std::move(obj)); return true; }
            while (p < end) {
                skipWs();
                std::string key;
                if (!parseString(key)) return false;
                skipWs();
                if (p >= end || *p != ':') { m_err = "Expected ':'"; return false; }
                ++p;
                JsonValue val;
                if (!parseValue(val, depth + 1)) return false;
                obj[std::move(key)] = std::move(val);
                skipWs();
                if (p < end && *p == ',') { ++p; continue; }
                if (p < end && *p == '}') { ++p; out = JsonValue(std::move(obj)); return true; }
                m_err = "Expected ',' or '}'";
                return false;
            }
            m_err = "Unterminated object";
            return false;
        }
        if (c == '-' || (c >= '0' && c <= '9')) {
            double num = 0.0;
            if (!parseNumber(num)) { m_err = "Invalid number"; return false; }
            out = JsonValue(num);
            return true;
        }
        m_err = "Unexpected character";
        return false;
    }
};

void WriteString(std::string& out, const std::string& s) {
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
                    char buf[8]{};
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    out.push_back('"');
}

void WriteIndent(std::string& out, int indent) {
    for (int i = 0; i < indent; ++i) out += "  ";
}

void Serialize(std::string& out, const JsonValue& v, bool pretty, int indent) {
    switch (v.type()) {
        case JsonValue::Type::Null:
            out += "null";
            break;
        case JsonValue::Type::Bool:
            out += v.asBool() ? "true" : "false";
            break;
        case JsonValue::Type::Number: {
            double d = v.asDouble();
            if (!std::isfinite(d)) {
                out += "null";
            } else {
                double intPart = 0.0;
                if (std::modf(d, &intPart) == 0.0 && d >= -9007199254740991.0 && d <= 9007199254740991.0) {
                    char buf[48]{};
                    std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(d));
                    out += buf;
                } else {
                    char buf[64]{};
                    std::snprintf(buf, sizeof(buf), "%.15g", d);
                    out += buf;
                }
            }
            break;
        }
        case JsonValue::Type::String:
            WriteString(out, v.asString());
            break;
        case JsonValue::Type::Array: {
            const auto& arr = v.asArray();
            if (arr.empty()) { out += "[]"; break; }
            out.push_back('[');
            if (pretty) out.push_back('\n');
            for (size_t i = 0; i < arr.size(); ++i) {
                if (pretty) WriteIndent(out, indent + 1);
                Serialize(out, arr[i], pretty, indent + 1);
                if (i + 1 < arr.size()) out.push_back(',');
                if (pretty) out.push_back('\n');
            }
            if (pretty) WriteIndent(out, indent);
            out.push_back(']');
            break;
        }
        case JsonValue::Type::Object: {
            const auto& obj = v.asObject();
            if (obj.empty()) { out += "{}"; break; }
            out.push_back('{');
            if (pretty) out.push_back('\n');
            size_t i = 0;
            for (const auto& kv : obj) {
                if (pretty) WriteIndent(out, indent + 1);
                WriteString(out, kv.first);
                out += pretty ? ": " : ":";
                Serialize(out, kv.second, pretty, indent + 1);
                if (++i < obj.size()) out.push_back(',');
                if (pretty) out.push_back('\n');
            }
            if (pretty) WriteIndent(out, indent);
            out.push_back('}');
            break;
        }
    }
}

void EnsureParentDirs(const std::wstring& filePath) {
    size_t pos = filePath.find_last_of(L"\\/");
    if (pos == std::wstring::npos) return;
    std::wstring dir = filePath.substr(0, pos);
    for (size_t i = 3; i <= dir.size(); ++i) {
        if (i == dir.size() || dir[i] == L'\\' || dir[i] == L'/') {
            std::wstring sub = dir.substr(0, i);
            CreateDirectoryW(sub.c_str(), nullptr);
        }
    }
}

} // namespace

bool JsonValue::equals(const JsonValue& o) const {
    if (m_type != o.m_type) return false;
    switch (m_type) {
        case Type::Null: return true;
        case Type::Bool: return m_bool == o.m_bool;
        case Type::Number: return std::fabs(m_num - o.m_num) <= 1e-9;
        case Type::String: return m_str == o.m_str;
        case Type::Array:
            if (m_arr.size() != o.m_arr.size()) return false;
            for (size_t i = 0; i < m_arr.size(); ++i) if (!m_arr[i].equals(o.m_arr[i])) return false;
            return true;
        case Type::Object:
            if (m_obj.size() != o.m_obj.size()) return false;
            for (const auto& kv : m_obj) {
                auto it = o.m_obj.find(kv.first);
                if (it == o.m_obj.end() || !kv.second.equals(it->second)) return false;
            }
            return true;
    }
    return false;
}

bool JsonValue::Parse(const std::string& input, JsonValue& out, std::string* err) {
    Parser parser(input.data(), input.size());
    return parser.parse(out, err);
}

std::string JsonValue::Stringify(bool pretty) const {
    std::string out;
    out.reserve(pretty ? 256 : 128);
    Serialize(out, *this, pretty, 0);
    return out;
}

bool JsonValue::ReadFile(const std::wstring& path, JsonValue& out, size_t maxBytes, std::string* err) {
    HANDLE hf = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf == INVALID_HANDLE_VALUE) {
        if (err) *err = "File not found";
        return false;
    }
    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(hf, &sz) || sz.QuadPart < 0 || static_cast<size_t>(sz.QuadPart) > maxBytes) {
        CloseHandle(hf);
        if (err) *err = "File too large";
        return false;
    }
    std::string buf(static_cast<size_t>(sz.QuadPart), '\0');
    DWORD totalRead = 0;
    while (totalRead < buf.size()) {
        DWORD chunk = 0;
        if (!::ReadFile(hf, buf.data() + totalRead, static_cast<DWORD>(buf.size() - totalRead), &chunk, nullptr) || chunk == 0) break;
        totalRead += chunk;
    }
    CloseHandle(hf);
    buf.resize(totalRead);
    return Parse(buf, out, err);
}

bool JsonValue::WriteFileAtomic(const std::wstring& path, const JsonValue& value, bool pretty, std::string* err) {
    EnsureParentDirs(path);
    std::string data = value.Stringify(pretty);
    std::wstring tmp = path + L".tmp." + std::to_wstring(GetCurrentThreadId()) + L"." + std::to_wstring(GetTickCount64());
    HANDLE hf = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hf == INVALID_HANDLE_VALUE) {
        if (err) *err = "Failed to open temporary file";
        return false;
    }
    DWORD total = 0;
    bool ok = true;
    while (total < data.size()) {
        DWORD written = 0;
        if (!WriteFile(hf, data.data() + total, static_cast<DWORD>(data.size() - total), &written, nullptr)) {
            ok = false;
            break;
        }
        total += written;
    }
    FlushFileBuffers(hf);
    CloseHandle(hf);
    if (!ok) {
        DeleteFileW(tmp.c_str());
        if (err) *err = "Write failed";
        return false;
    }
    if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp.c_str());
        if (err) *err = "Atomic rename failed";
        return false;
    }
    return true;
}

} // namespace SL
