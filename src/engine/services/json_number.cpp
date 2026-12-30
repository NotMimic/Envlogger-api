// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/json_number.h"

#include <bit>
#include <cmath>
#include <cstdint>

namespace rbx::services {
namespace {

struct Scaled {
    uint64_t f;
    int e;
};

Scaled normalized(Scaled v) {
    const int shift = std::countl_zero(v.f);
    return {v.f << shift, v.e - shift};
}

Scaled operator*(Scaled a, Scaled b) {
    const uint64_t low = 0xffffffffu;
    const uint64_t hh = (a.f >> 32) * (b.f >> 32), hl = (a.f >> 32) * (b.f & low), lh = (a.f & low) * (b.f >> 32), ll = (a.f & low) * (b.f & low);
    const uint64_t middle = (ll >> 32) + (hl & low) + (lh & low) + (uint64_t(1) << 31);
    return {hh + (hl >> 32) + (lh >> 32) + (middle >> 32), a.e + b.e + 64};
}

constexpr uint64_t kPowers[] = {
    0xfa8fd5a0081c0288, 0xbaaee17fa23ebf76, 0x8b16fb203055ac76, 0xcf42894a5dce35ea, 0x9a6bb0aa55653b2d, 0xe61acf033d1a45df,
    0xab70fe17c79ac6ca, 0xff77b1fcbebcdc4f, 0xbe5691ef416bd60c, 0x8dd01fad907ffc3c, 0xd3515c2831559a83, 0x9d71ac8fada6c9b5,
    0xea9c227723ee8bcb, 0xaecc49914078536d, 0x823c12795db6ce57, 0xc21094364dfb5637, 0x9096ea6f3848984f, 0xd77485cb25823ac7,
    0xa086cfcd97bf97f4, 0xef340a98172aace5, 0xb23867fb2a35b28e, 0x84c8d4dfd2c63f3b, 0xc5dd44271ad3cdba, 0x936b9fcebb25c996,
    0xdbac6c247d62a584, 0xa3ab66580d5fdaf6, 0xf3e2f893dec3f126, 0xb5b5ada8aaff80b8, 0x87625f056c7c4a8b, 0xc9bcff6034c13053,
    0x964e858c91ba2655, 0xdff9772470297ebd, 0xa6dfbd9fb8e5b88f, 0xf8a95fcf88747d94, 0xb94470938fa89bcf, 0x8a08f0f8bf0f156b,
    0xcdb02555653131b6, 0x993fe2c6d07b7fac, 0xe45c10c42a2b3b06, 0xaa242499697392d3, 0xfd87b5f28300ca0e, 0xbce5086492111aeb,
    0x8cbccc096f5088cc, 0xd1b71758e219652c, 0x9c40000000000000, 0xe8d4a51000000000, 0xad78ebc5ac620000, 0x813f3978f8940984,
    0xc097ce7bc90715b3, 0x8f7e32ce7bea5c70, 0xd5d238a4abe98068, 0x9f4f2726179a2245, 0xed63a231d4c4fb27, 0xb0de65388cc8ada8,
    0x83c7088e1aab65db, 0xc45d1df942711d9a, 0x924d692ca61be758, 0xda01ee641a708dea, 0xa26da3999aef774a, 0xf209787bb47d6b85,
    0xb454e4a179dd1877, 0x865b86925b9bc5c2, 0xc83553c5c8965d3d, 0x952ab45cfa97a0b3, 0xde469fbd99a05fe3, 0xa59bc234db398c25,
    0xf6c69a72a3989f5c, 0xb7dcbf5354e9bece, 0x88fcf317f22241e2, 0xcc20ce9bd35c78a5, 0x98165af37b2153df, 0xe2a0b5dc971f303a,
    0xa8d9d1535ce3b396, 0xfb9b7cd9a4a7443c, 0xbb764c4ca7a44410, 0x8bab8eefb6409c1a, 0xd01fef10a657842c, 0x9b10a4e5e9913129,
    0xe7109bfba19c0c9d, 0xac2820d9623bf429, 0x80444b5e7aa7cf85, 0xbf21e44003acdd2d, 0x8e679c2f5e44ff8f, 0xd433179d9c8cb841,
    0x9e19db92b4e31ba9, 0xeb96bf6ebadf77d9, 0xaf87023b9bf0ee6b,
};

Scaled powerFor(int e, int& k) {
    const double wanted = (-61 - e) * 0.30102999566398114 + 347;
    const int index = (int(std::ceil(wanted)) >> 3) + 1, exponent = -348 + index * 8;
    k = -exponent;
    return {kPowers[index], ((exponent * 217706) >> 16) - 63};
}

// made by Prostone - leakd.fr
void round(std::string& digits, uint64_t delta, uint64_t rest, uint64_t unit, uint64_t distance) {
    while (rest < distance && delta - rest >= unit && (rest + unit < distance || distance - rest > rest + unit - distance)) {
        --digits.back();
        rest += unit;
    }
}

std::string digitsOf(double v, int& k) {
    const uint64_t bits = std::bit_cast<uint64_t>(v), hidden = uint64_t(1) << 52;
    const int biased = int(bits >> 52);
    const Scaled exact = biased ? Scaled{(bits & (hidden - 1)) | hidden, biased - 1075} : Scaled{bits, -1074};
    const Scaled above = normalized({exact.f * 2 + 1, exact.e - 1});
    Scaled below = exact.f == hidden ? Scaled{exact.f * 4 - 1, exact.e - 2} : Scaled{exact.f * 2 - 1, exact.e - 1};
    below.f <<= below.e - above.e;
    below.e = above.e;
    const Scaled power = powerFor(above.e, k), w = normalized(exact) * power;
    Scaled high = above * power, low = below * power;
    --high.f;
    ++low.f;
    uint64_t delta = high.f - low.f, distance = high.f - w.f;

    const int shift = -high.e;
    const uint64_t one = uint64_t(1) << shift;
    uint32_t whole = uint32_t(high.f >> shift);
    uint64_t part = high.f & (one - 1);
    std::string digits;
    uint32_t ten = 1;
    int left = 1;
    for (; whole / ten >= 10; ten *= 10)
        ++left;
    for (; left > 0; ten /= 10) {
        const uint32_t digit = whole / ten;
        whole %= ten;
        --left;
        if (digit || !digits.empty())
            digits += char('0' + digit);
        const uint64_t rest = (uint64_t(whole) << shift) + part;
        if (rest <= delta) {
            k += left;
            round(digits, delta, rest, uint64_t(ten) << shift, distance);
            return digits;
        }
    }
    for (uint64_t scale = 1;;) {
        part *= 10;
        delta *= 10;
        scale *= 10;
        --left;
        const char digit = char(part >> shift);
        if (digit || !digits.empty())
            digits += char('0' + digit);
        part &= one - 1;
        if (part < delta) {
            k += left;
            round(digits, delta, part, one, left > -9 ? distance * scale : 0);
            return digits;
        }
    }
}

// LeakD Env Logger
}

std::string jsonDigits(double v) {
    if (v == 0)
        return std::signbit(v) ? "-0" : "0";
    int k = 0;
    std::string digits = digitsOf(std::fabs(v), k);
    const int point = int(digits.size()) + k;
    if (k >= 0 && point <= 21) {
        digits.append(size_t(k), '0');
    } else if (point > 0 && point <= 21) {
        digits.insert(size_t(point), 1, '.');
    } else if (point > -6 && point <= 0) {
        digits.insert(0, "0." + std::string(size_t(-point), '0'));
    } else {
        if (digits.size() > 1)
            digits.insert(1, 1, '.');
        digits += 'e' + std::to_string(point - 1);
    }
    return v < 0 ? '-' + digits : digits;
}

}
