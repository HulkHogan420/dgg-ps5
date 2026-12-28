// A small JSON reader. Odd input gives an empty value instead of a crash.
#pragma once
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

struct Json {
    enum Kind { Null, Bool, Number, Text, List, Object } kind = Null;
    double number = 0;
    std::string text;
    std::vector<Json> list;
    std::map<std::string, Json> object;

    const Json& operator[](const std::string& name) const {
        static const Json none;
        auto found = object.find(name);
        return found == object.end() ? none : found->second;
    }
    std::string str(const std::string& other = "") const { return kind == Text ? text : other; }
    double num(double other = 0) const { return kind == Number ? number : other; }
    bool yes() const { return kind == Bool && number != 0; }
    bool has() const { return kind != Null; }

    static Json parse(const std::string& s) {
        Reader reader{s.data(), s.data() + s.size()};
        Json value;
        return reader.value(value, 0) ? value : Json();
    }

    /** Text ready to go inside JSON, with its quotation marks. */
    static std::string quote(const std::string& s) {
        std::string out = "\"";
        for (char c : s) {
            if (c == '"' || c == '\\') { out += '\\'; out += c; }
            else if ((unsigned char)c >= 0x20) out += c;
            else out += ' ';
        }
        return out + '"';
    }

private:
    struct Reader {
        const char* p;
        const char* end;

        void space() { while (p < end && (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')) p++; }
        bool word(const char* w) {
            const char* q = p;
            while (*w) if (q >= end || *q++ != *w++) return false;
            p = q;
            return true;
        }
        static void utf8(unsigned c, std::string& out) {
            if (c < 0x80) out += char(c);
            else if (c < 0x800) { out += char(0xC0 | c >> 6); out += char(0x80 | (c & 63)); }
            else if (c < 0x10000) { out += char(0xE0 | c >> 12); out += char(0x80 | (c >> 6 & 63)); out += char(0x80 | (c & 63)); }
            else { out += char(0xF0 | c >> 18); out += char(0x80 | (c >> 12 & 63)); out += char(0x80 | (c >> 6 & 63)); out += char(0x80 | (c & 63)); }
        }
        bool hex(unsigned& out) {
            if (end - p < 4) return false;
            out = 0;
            for (int i = 0; i < 4; i++) {
                char c = *p++;
                int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
                if (v < 0) return false;
                out = out * 16 + unsigned(v);
            }
            return true;
        }
        bool string(std::string& out) {
            if (p >= end || *p != '"') return false;
            for (p++; p < end; ) {
                char c = *p++;
                if (c == '"') return true;
                if (c != '\\') { out += c; continue; }
                if (p >= end) return false;
                switch (c = *p++) {
                    case 'n': out += '\n'; break;
                    case 't': out += '\t'; break;
                    case 'r': case 'b': case 'f': break;
                    case 'u': {
                        unsigned u, low;
                        if (!hex(u)) return false;
                        if (u >= 0xD800 && u < 0xDC00 && end - p >= 6 && p[0] == '\\' && p[1] == 'u') {
                            p += 2;
                            if (!hex(low)) return false;
                            u = 0x10000 + ((u - 0xD800) << 10) + (low - 0xDC00);
                        }
                        utf8(u, out);
                        break;
                    }
                    default: out += c;
                }
            }
            return false;
        }
        /** Reads one value, with everything inside it. False if it isn't proper JSON, or goes too deep to be meant well. */
        bool value(Json& out, int depth) {
            if (depth > 60) return false;
            space();
            if (p >= end) return false;
            if (*p == '"') { out.kind = Text; return string(out.text); }
            if (*p == '{') {
                out.kind = Object;
                p++; space();
                if (p < end && *p == '}') { p++; return true; }
                while (true) {
                    std::string name;
                    space();
                    if (!string(name)) return false;
                    space();
                    if (p >= end || *p++ != ':') return false;
                    if (!value(out.object[name], depth + 1)) return false;
                    space();
                    if (p >= end) return false;
                    char c = *p++;
                    if (c == '}') return true;
                    if (c != ',') return false;
                }
            }
            if (*p == '[') {
                out.kind = List;
                p++; space();
                if (p < end && *p == ']') { p++; return true; }
                while (true) {
                    out.list.emplace_back();
                    if (!value(out.list.back(), depth + 1)) return false;
                    space();
                    if (p >= end) return false;
                    char c = *p++;
                    if (c == ']') return true;
                    if (c != ',') return false;
                }
            }
            if (word("true")) { out.kind = Bool; out.number = 1; return true; }
            if (word("false")) { out.kind = Bool; return true; }
            if (word("null")) return true;
            std::string digits;
            while (p < end && ((*p >= '0' && *p <= '9') || *p == '-' || *p == '+' || *p == '.' || *p == 'e' || *p == 'E')) digits += *p++;
            if (digits.empty()) return false;
            out.kind = Number;
            out.number = std::strtod(digits.c_str(), nullptr);
            return true;
        }
    };
};
