// json.h - a small JSON reader for catalog.json and plugin.json (enough for this store, not a general library).
// SPDX-License-Identifier: MIT
#ifndef ECHOSCAPE_JSON_H
#define ECHOSCAPE_JSON_H
#include <map>
#include <memory>
#include <string>
#include <vector>
#include <cstdlib>

namespace store {

struct J {
    enum T { Null, Bool, Num, Str, Arr, Obj } t = Null;
    bool b = false; double n = 0; std::string s;
    std::vector<J> a; std::vector<std::pair<std::string, J>> o;
    const J& operator[](const char* k) const { static J none; if (t == Obj) for (auto& kv : o) if (kv.first == k) return kv.second; return none; }
    const J& operator[](size_t i) const { static J none; return t == Arr && i < a.size() ? a[i] : none; }
    std::string str(const std::string& d = "") const { return t == Str ? s : t == Num ? std::to_string((long long)n) : d; }
    double num(double d = 0) const { return t == Num ? n : t == Str ? std::atof(s.c_str()) : d; }
    bool truthy() const { return t == Bool ? b : t == Num ? n != 0 : t == Str ? !s.empty() : false; }
    size_t size() const { return t == Arr ? a.size() : t == Obj ? o.size() : 0; }
};

class JsonParser {
public:
    explicit JsonParser(const std::string& s) : s_(s) {}
    bool parse(J& out) { i_ = 0; depth_ = 0; bool ok = value(out); ws(); return ok && i_ == s_.size(); }
private:
    const std::string& s_; size_t i_ = 0; int depth_ = 0;
    void ws() { while (i_ < s_.size() && (s_[i_] == ' ' || s_[i_] == '\n' || s_[i_] == '\r' || s_[i_] == '\t')) ++i_; }
    bool lit(const char* w) { size_t n = std::char_traits<char>::length(w); if (s_.compare(i_, n, w) == 0) { i_ += n; return true; } return false; }
    static void utf8(std::string& o, unsigned c) {
        if (c < 0x80) o += (char)c; else if (c < 0x800) { o += (char)(0xC0 | c >> 6); o += (char)(0x80 | (c & 63)); }
        else if (c < 0x10000) { o += (char)(0xE0 | c >> 12); o += (char)(0x80 | ((c >> 6) & 63)); o += (char)(0x80 | (c & 63)); }
        else { o += (char)(0xF0 | c >> 18); o += (char)(0x80 | ((c >> 12) & 63)); o += (char)(0x80 | ((c >> 6) & 63)); o += (char)(0x80 | (c & 63)); }
    }
    bool string(std::string& o) {
        if (s_[i_] != '"') return false; ++i_;
        while (i_ < s_.size()) {
            char c = s_[i_++];
            if (c == '"') return true;
            if (c != '\\') { o += c; continue; }
            if (i_ >= s_.size()) return false;
            char e = s_[i_++];
            switch (e) {
                case 'n': o += '\n'; break; case 't': o += '\t'; break; case 'r': o += '\r'; break; case 'b': o += '\b'; break; case 'f': o += '\f'; break;
                case 'u': {
                    if (i_ + 4 > s_.size()) return false;
                    unsigned c1 = (unsigned)std::strtoul(s_.substr(i_, 4).c_str(), nullptr, 16); i_ += 4;
                    if (c1 >= 0xD800 && c1 < 0xDC00 && i_ + 6 <= s_.size() && s_[i_] == '\\' && s_[i_ + 1] == 'u') {
                        unsigned c2 = (unsigned)std::strtoul(s_.substr(i_ + 2, 4).c_str(), nullptr, 16); i_ += 6;
                        c1 = 0x10000 + ((c1 - 0xD800) << 10) + (c2 - 0xDC00);
                    }
                    utf8(o, c1); break;
                }
                default: o += e;
            }
        }
        return false;
    }
    bool value(J& v) {
        ws(); if (i_ >= s_.size() || ++depth_ > 64) return false;
        char c = s_[i_]; bool ok = true;
        if (c == '{') {
            v.t = J::Obj; ++i_; ws();
            if (s_[i_] == '}') { ++i_; }
            else for (;;) {
                ws(); std::string k; if (!string(k)) { ok = false; break; }
                ws(); if (s_[i_] != ':') { ok = false; break; } ++i_;
                J x; if (!value(x)) { ok = false; break; } v.o.emplace_back(std::move(k), std::move(x));
                ws(); if (s_[i_] == ',') { ++i_; continue; } if (s_[i_] == '}') { ++i_; break; } ok = false; break;
            }
        } else if (c == '[') {
            v.t = J::Arr; ++i_; ws();
            if (s_[i_] == ']') { ++i_; }
            else for (;;) {
                J x; if (!value(x)) { ok = false; break; } v.a.push_back(std::move(x));
                ws(); if (s_[i_] == ',') { ++i_; continue; } if (s_[i_] == ']') { ++i_; break; } ok = false; break;
            }
        } else if (c == '"') { v.t = J::Str; ok = string(v.s); }
        else if (lit("true")) { v.t = J::Bool; v.b = true; }
        else if (lit("false")) { v.t = J::Bool; v.b = false; }
        else if (lit("null")) { v.t = J::Null; }
        else { char* e = nullptr; v.n = std::strtod(s_.c_str() + i_, &e); if (e == s_.c_str() + i_) ok = false; else { v.t = J::Num; i_ = (size_t)(e - s_.c_str()); } }
        --depth_; return ok;
    }
};

inline bool parseJson(const std::string& s, J& out) { return JsonParser(s).parse(out); }

} // namespace store
#endif
