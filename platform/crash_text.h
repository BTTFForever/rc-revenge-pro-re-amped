#pragma once
// The text of a crash report without the player's name (the game's platform/crash_report.cpp and the launcher). No
// allocation: the game calls it after a crash.

#include <cstddef>

namespace rc::crash {

inline bool isSeparator(char c) { return c == '\\' || c == '/'; }
inline char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; }
inline bool isWord(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || static_cast<unsigned char>(c) >= 0x80u; }
inline bool startsWith(const char *text, size_t n, const char *word, size_t wordLength)
{
    if (n < wordLength)
        return false;
    for (size_t i = 0; i < wordLength; ++i)
        if (lower(text[i]) != lower(word[i]))
            return false;
    return true;
}

// Copies text[0..n) to out (at most capacity bytes; returns the length) with the folder after \Users\ and any folder
// called `user` written as <user>. `user` may be empty.
inline size_t withoutUser(const char *text, size_t n, char *out, size_t capacity, const char *user, size_t userLength)
{
    static constexpr char kUsers[] = "users", kMark[] = "<user>";
    size_t length = 0;
    const auto put = [&](char c) { if (length < capacity) out[length++] = c; };
    const auto mark = [&] { for (const char *c = kMark; *c; ++c) put(*c); };
    for (size_t i = 0; i < n;)
    {
        if (!isSeparator(text[i]))
        {
            put(text[i++]);
            continue;
        }
        while (i < n && isSeparator(text[i])) // (one or more: paths are sometimes logged with doubled backslashes)
            put(text[i++]);
        size_t after = i + sizeof kUsers - 1;
        if (startsWith(text + i, n - i, kUsers, sizeof kUsers - 1) && after < n && isSeparator(text[after]))
        {
            while (i < n && (i < after || isSeparator(text[i])))
                put(text[i++]);
            // The name, spaces and all, to the path's next separator or its end.
            while (i < n && !isSeparator(text[i]) && text[i] != '"' && text[i] != '\'' && text[i] != '\n' && text[i] != '\r' && text[i] != '\t' &&
                   text[i] != ':' && text[i] != ';')
                ++i;
            mark();
        }
        else if (userLength && startsWith(text + i, n - i, user, userLength) && (i + userLength == n || !isWord(text[i + userLength])))
        {
            i += userLength;
            mark();
        }
    }
    return length;
}

} // namespace rc::crash
