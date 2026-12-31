#include "hostname.h"

#include <cstdint>
#include <cstring>

namespace {

constexpr char kPrefix[] = "heating-";

// U+00C0 to U+00FF without accents, '-' when there is no single letter for it
constexpr char kLatin1[] = "aaaaaaaceeeeiiiidnooooo-ouuuuy-saaaaaaaceeeeiiiidnooooo-ouuuuy-y";
static_assert(sizeof(kLatin1) == 64 + 1, "one entry per character");

char toHostnameCharacter(char c)
{
    if (c >= 'A' && c <= 'Z') return static_cast<char>(c - 'A' + 'a');
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) return c;
    return '-';
}

}  // namespace

bool makeHostname(const char* name, char (&hostname)[kHostnameSize])
{
    constexpr size_t kPrefixLength = sizeof(kPrefix) - 1;
    std::memcpy(hostname, kPrefix, kPrefixLength);
    size_t length = kPrefixLength;

    for (const char* p = name; *p != '\0' && length < kHostnameSize - 1; ++p) {
        char c = toHostnameCharacter(*p);
        const auto next = static_cast<uint8_t>(p[1]);
        if (static_cast<uint8_t>(*p) == 0xC3 && next >= 0x80 && next <= 0xBF) {  // UTF-8 for U+00C0 to U+00FF
            c = kLatin1[next - 0x80];
            ++p;
        }
        if (c == '-' && hostname[length - 1] == '-') continue;
        hostname[length++] = c;
    }
    const bool usable = length > kPrefixLength;
    while (hostname[length - 1] == '-') --length;
    hostname[length] = '\0';
    return usable;
}
