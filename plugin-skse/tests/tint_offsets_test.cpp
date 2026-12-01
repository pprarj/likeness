// Offline tests for Core/TintOffsets.h - which PlayerCharacter offsets hold the
// player's tint list on each game runtime (D106), and the pointer check on the
// overlay slot.

#include "Core/TintOffsets.h"

#include <iostream>
#include <string>

namespace
{
    namespace TO = Likeness::Core::TintOffsets;

    int g_failures = 0;

    void Check(bool a_ok, const std::string& a_label)
    {
        std::cout << (a_ok ? "  PASS  " : "  FAIL  ") << a_label << "\n";
        if (!a_ok) {
            ++g_failures;
        }
    }

    bool Is(const std::optional<TO::Offsets>& a_got, std::size_t a_list, std::size_t a_overlay)
    {
        return a_got && a_got->list == a_list && a_got->overlay == a_overlay;
    }
}

int main()
{
    std::cout << "tint_offsets_tests\n";

    // SE.
    Check(Is(TO::For({ 1, 5, 97 }, false), 0xB10, 0xB28), "1.5.97: SE offsets");
    // The CommonLib getter switches at 1.6.629 (RelocateMemberIfNewer); the
    // same threshold is kept here.
    Check(Is(TO::For({ 1, 6, 353 }, false), 0xB10, 0xB28), "1.6.353: below the 1.6.629 threshold");
    Check(Is(TO::For({ 1, 6, 628 }, false), 0xB10, 0xB28), "1.6.628: last version below the threshold");

    // AE before 1.7.99: the CommonLib getter's offsets, unchanged.
    Check(Is(TO::For({ 1, 6, 629 }, false), 0xB18, 0xB30), "1.6.629: AE offsets");
    Check(Is(TO::For({ 1, 6, 640 }, false), 0xB18, 0xB30), "1.6.640: AE offsets");
    Check(Is(TO::For({ 1, 6, 1170 }, false), 0xB18, 0xB30), "1.6.1170: AE offsets (same as the CommonLib getter)");
    Check(Is(TO::For({ 1, 7, 98 }, false), 0xB18, 0xB30), "1.7.98: before the 1.7.99 shift");

    // AE from 1.7.99: +8.
    Check(Is(TO::For({ 1, 7, 99 }, false), 0xB20, 0xB38), "1.7.99: shifted by 8");
    Check(Is(TO::For({ 1, 7, 104 }, false), 0xB20, 0xB38), "1.7.104: list at 0xB20 (engine GetNumTints reads 0xB20/0xB30)");
    Check(Is(TO::For({ 1, 8, 0 }, false), 0xB20, 0xB38), "a later minor keeps the newest layout");
    Check(Is(TO::For({ 2, 0, 0 }, false), 0xB20, 0xB38), "a later major keeps the newest layout");

    // VR: not read.
    Check(!TO::For({ 1, 4, 15 }, true).has_value(), "VR: no offsets");
    Check(!TO::For({ 1, 7, 104 }, true).has_value(), "VR flag wins over the version");

    // The list size never collides with the overlay slot inside one layout.
    for (const TO::GameVersion v : { TO::GameVersion{ 1, 5, 97 }, TO::GameVersion{ 1, 6, 1170 }, TO::GameVersion{ 1, 7, 104 } }) {
        const auto o = TO::For(v, false);
        // BSTArray<T*>: data 0x00, capacity 0x08, size 0x10, 0x18 bytes total.
        Check(o && o->overlay == o->list + 0x18,
            "overlay pointer sits right after the 0x18-byte list (" + std::to_string(v.major) + "." +
                std::to_string(v.minor) + "." + std::to_string(v.patch) + ")");
    }

    // Overlay slot check.
    Check(!TO::LooksLikePointer(0), "null is not a pointer");
    Check(!TO::LooksLikePointer(33), "33 (the list size read in the 1.7.104 crash) is not a pointer");
    Check(!TO::LooksLikePointer(0xFFFF), "below 64 KB is not a pointer");
    Check(TO::LooksLikePointer(0x10000), "64 KB is the lowest pointer");
    Check(TO::LooksLikePointer(0x000001F2A4C3B140), "a heap address is a pointer");
    Check(!TO::LooksLikePointer(0x000001F2A4C3B141), "a misaligned value is not a pointer");
    Check(TO::LooksLikePointer(0x7FFFFFFFFFF8), "top of user space is a pointer");
    Check(!TO::LooksLikePointer(0x800000000000), "past user space is not a pointer");
    Check(!TO::LooksLikePointer(0xFFFFFFFFFFFFFFF0), "kernel-half value is not a pointer");

    std::cout << (g_failures == 0 ? "ALL PASS" : "FAILURES: " + std::to_string(g_failures)) << "\n";
    return g_failures == 0 ? 0 : 1;
}
