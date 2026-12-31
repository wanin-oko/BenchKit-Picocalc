#pragma once
// Small Arduino-style helpers so the BenchKit tool code stays readable on Linux.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#ifndef PI
#define PI 3.14159265358979f
#endif

uint32_t millis();
uint64_t micros();
uint64_t nanos();
void delay(uint32_t ms);
void delayMicroseconds(uint32_t us);

template <class T, class L, class H> inline T constrain(T v, L lo, H hi) { return v < (T)lo ? (T)lo : v > (T)hi ? (T)hi : v; }
using std::max;
using std::min;

class String {
    std::string s_;

public:
    String() = default;
    String(const char *c) : s_(c ? c : "") {}
    String(const std::string &s) : s_(s) {}
    String(char c) : s_(1, c) {}
    String(int v) : s_(std::to_string(v)) {}
    String(unsigned v) : s_(std::to_string(v)) {}
    String(long v) : s_(std::to_string(v)) {}
    String(unsigned long v) : s_(std::to_string(v)) {}
    String(long long v) : s_(std::to_string(v)) {}
    String(unsigned long long v) : s_(std::to_string(v)) {}
    String(double v, int digits = 2) {
        char b[48];
        snprintf(b, sizeof b, "%.*f", digits, v);
        s_ = b;
    }
    String(float v, int digits = 2) : String((double)v, digits) {}

    const char *c_str() const { return s_.c_str(); }
    const std::string &str() const { return s_; }
    int length() const { return (int)s_.size(); }
    bool isEmpty() const { return s_.empty(); }
    char operator[](int i) const { return i >= 0 && i < length() ? s_[i] : 0; }
    char &operator[](int i) { return s_[i]; }
    String substring(int a, int b = -1) const {
        int n = length();
        if (b < 0 || b > n) b = n;
        if (a < 0) a = 0;
        if (a >= b) return String();
        return String(s_.substr(a, b - a));
    }
    int indexOf(const String &x, int from = 0) const {
        auto p = s_.find(x.s_, from < 0 ? 0 : from);
        return p == std::string::npos ? -1 : (int)p;
    }
    int indexOf(char c, int from = 0) const {
        auto p = s_.find(c, from < 0 ? 0 : from);
        return p == std::string::npos ? -1 : (int)p;
    }
    int lastIndexOf(char c) const {
        auto p = s_.rfind(c);
        return p == std::string::npos ? -1 : (int)p;
    }
    bool startsWith(const String &p) const { return s_.compare(0, p.s_.size(), p.s_) == 0; }
    bool endsWith(const String &p) const {
        return s_.size() >= p.s_.size() && s_.compare(s_.size() - p.s_.size(), p.s_.size(), p.s_) == 0;
    }
    void trim() {
        size_t a = s_.find_first_not_of(" \t\r\n"), b = s_.find_last_not_of(" \t\r\n");
        s_ = a == std::string::npos ? "" : s_.substr(a, b - a + 1);
    }
    void toLowerCase() { for (auto &c : s_) c = (char)tolower((unsigned char)c); }
    void toUpperCase() { for (auto &c : s_) c = (char)toupper((unsigned char)c); }
    void remove(int i, int n = -1) {
        if (i < 0 || i >= length()) return;
        s_.erase(i, n < 0 ? std::string::npos : (size_t)n);
    }
    void replace(const String &a, const String &b) {
        if (a.s_.empty()) return;
        size_t p = 0;
        while ((p = s_.find(a.s_, p)) != std::string::npos) { s_.replace(p, a.s_.size(), b.s_); p += b.s_.size(); }
    }
    void setCharAt(int i, char c) { if (i >= 0 && i < length()) s_[i] = c; }
    float toFloat() const { return strtof(s_.c_str(), nullptr); }
    long toInt() const { return strtol(s_.c_str(), nullptr, 0); }
    String &operator+=(const String &o) { s_ += o.s_; return *this; }
    String &operator+=(const char *o) { s_ += o ? o : ""; return *this; }
    String &operator+=(char c) { s_ += c; return *this; }
    String &operator+=(int v) { s_ += std::to_string(v); return *this; }
    bool operator==(const String &o) const { return s_ == o.s_; }
    bool operator!=(const String &o) const { return s_ != o.s_; }
    bool operator<(const String &o) const { return s_ < o.s_; }
    operator std::string() const { return s_; }
};
inline String operator+(const String &a, const String &b) { String r(a); r += b; return r; }
inline String operator+(const String &a, const char *b) { String r(a); r += b; return r; }
inline String operator+(const char *a, const String &b) { String r(a); r += b; return r; }
inline String operator+(const String &a, char b) { String r(a); r += b; return r; }
inline String operator+(const String &a, int b) { String r(a); r += String(b); return r; }
inline String operator+(const String &a, unsigned b) { String r(a); r += String(b); return r; }
inline String operator+(const String &a, long b) { String r(a); r += String(b); return r; }
inline String operator+(const String &a, unsigned long b) { String r(a); r += String(b); return r; }
inline String operator+(const String &a, long long b) { String r(a); r += String(b); return r; }
inline String operator+(const String &a, unsigned long long b) { String r(a); r += String(b); return r; }

String strf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
