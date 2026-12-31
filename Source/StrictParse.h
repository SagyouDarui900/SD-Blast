#pragma once

// Strict locale-independent knob/state value parsers (ported from SD-Tune / SD-Verb).
// JUCE-free so both DSP/unit tests and the editor/processor can share them.

#include <charconv>
#include <cmath>
#include <optional>
#include <string>

namespace sdblast
{

namespace detail
{
inline std::string trimAscii(const std::string& s)
{
    const std::size_t first = s.find_first_not_of(" \t\n\r\f\v");
    if (first == std::string::npos)
        return {};
    const std::size_t last = s.find_last_not_of(" \t\n\r\f\v");
    return s.substr(first, last - first + 1);
}

inline char toUpperAscii(char c) noexcept
{
    return (c >= 'a' && c <= 'z') ? static_cast<char>(c - 'a' + 'A') : c;
}

inline bool equalsIgnoreCaseAscii(const std::string& a, const std::string& b) noexcept
{
    if (a.size() != b.size())
        return false;
    for (std::size_t i = 0; i < a.size(); ++i)
        if (toUpperAscii(a[i]) != toUpperAscii(b[i]))
            return false;
    return true;
}
} // namespace detail

inline bool isStrictDecimalSpan(const char* begin, const char* end)
{
    const char* p = begin;
    if (p < end && (*p == '+' || *p == '-'))
        ++p;
    bool digitsBefore = false;
    bool digitsAfter = false;
    while (p < end && *p >= '0' && *p <= '9')
    {
        ++p;
        digitsBefore = true;
    }
    if (p < end && *p == '.')
    {
        ++p;
        while (p < end && *p >= '0' && *p <= '9')
        {
            ++p;
            digitsAfter = true;
        }
    }
    if (! digitsBefore && ! digitsAfter)
        return false;
    if (p < end && (*p == 'e' || *p == 'E'))
    {
        ++p;
        if (p < end && (*p == '+' || *p == '-'))
            ++p;
        bool expDigits = false;
        while (p < end && *p >= '0' && *p <= '9')
        {
            ++p;
            expDigits = true;
        }
        if (! expDigits)
            return false;
    }
    return p == end;
}

inline std::optional<double> tryParseDouble(const std::string& text)
{
    const std::string s = detail::trimAscii(text);
    if (s.empty())
        return std::nullopt;
    const char* begin = s.c_str();
    const char* strEnd = begin + s.size();
    if (! isStrictDecimalSpan(begin, strEnd))
        return std::nullopt;
    const char* parseBegin = (*begin == '+') ? (begin + 1) : begin;
    double v = 0.0;
    const auto res = std::from_chars(parseBegin, strEnd, v);
    if (res.ec != std::errc{} || res.ptr != strEnd || ! std::isfinite(v))
        return std::nullopt;
    return v;
}

inline std::optional<double> tryParseDoubleWithSuffix(const std::string& text, const std::string& suffix)
{
    const std::string s = detail::trimAscii(text);
    if (s.empty())
        return std::nullopt;
    const char* begin = s.c_str();
    const char* strEnd = begin + s.size();
    const char* parseBegin = (*begin == '+') ? (begin + 1) : begin;
    double v = 0.0;
    const auto res = std::from_chars(parseBegin, strEnd, v);
    if (res.ec != std::errc{} || res.ptr == parseBegin || ! isStrictDecimalSpan(begin, res.ptr) || ! std::isfinite(v))
        return std::nullopt;
    const std::string rest = detail::trimAscii(std::string(res.ptr, strEnd));
    if (rest.empty())
        return v;
    if (! suffix.empty() && detail::equalsIgnoreCaseAscii(rest, suffix))
        return v;
    return std::nullopt;
}

inline double parseStandardValue(const std::string& text, const std::string& suffix, double fallback)
{
    if (auto v = tryParseDoubleWithSuffix(text, suffix))
        return *v;
    return fallback;
}

inline double parseFreqValue(const std::string& text, double fallback)
{
    const std::string s = detail::trimAscii(text);
    if (s.empty())
        return fallback;
    // Handle unit-less input as plain Hz first; otherwise
    // tryParseDoubleWithSuffix(s, "kHz") accepts an empty suffix and
    // would multiply plain Hz by 1000 (ported from the SD-Verb v1.6.3 fix).
    if (auto v = tryParseDouble(s))
        return *v;
    if (auto v = tryParseDoubleWithSuffix(s, "kHz"))
        return *v * 1000.0;
    if (auto v = tryParseDoubleWithSuffix(s, "k"))
        return *v * 1000.0;
    if (auto v = tryParseDoubleWithSuffix(s, "Hz"))
        return *v;
    return fallback;
}

} // namespace sdblast
