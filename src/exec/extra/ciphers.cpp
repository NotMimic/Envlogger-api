// LeakD Env Logger - by Prostone - leakd.fr
#include "exec/extra/ciphers.h"

#include "exec/system/crypto.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

namespace rbx::exec::extra {

namespace crypto = rbx::exec::system::crypto;

struct Cipher {
    const char* name;
    bool blowfish;
    bool eax;
    crypto::Mode mode;
};

namespace {

constexpr Cipher kCiphers[] = {{"aes-cbc", false, false, crypto::Mode::Cbc}, {"aes-cfb", false, false, crypto::Mode::Cfb},
    {"aes-ctr", false, false, crypto::Mode::Ctr}, {"aes-ofb", false, false, crypto::Mode::Ofb},
    {"aes-gcm", false, false, crypto::Mode::Gcm}, {"aes-eax", false, true, crypto::Mode::Ctr},
    {"bf-cbc", true, false, crypto::Mode::Cbc}, {"bf-cfb", true, false, crypto::Mode::Cfb},
    {"bf-ofb", true, false, crypto::Mode::Ofb}};

constexpr size_t kTableWords = 18 + 4 * 256;
using Fixed = std::vector<uint32_t>;

void divide(Fixed& x, uint32_t divisor, size_t first) {
    uint64_t rest = 0;
    for (size_t i = first; i < x.size(); ++i) {
        uint64_t current = rest << 32 | x[i];
        x[i] = static_cast<uint32_t>(current / divisor);
        rest = current % divisor;
    }
}

void combine(Fixed& sum, const Fixed& term, bool subtract) {
    int64_t carry = 0;
    for (size_t i = sum.size(); i-- > 0;) {
        int64_t value = static_cast<int64_t>(sum[i]) + (subtract ? -static_cast<int64_t>(term[i]) : term[i]) + carry;
        sum[i] = static_cast<uint32_t>(value);
        carry = value >> 32;
    }
}

// leakd.fr
void arctan(Fixed& sum, uint32_t multiplier, uint32_t x, bool negative) {
    Fixed power(sum.size(), 0), term;
    power[0] = multiplier;
    divide(power, x, 0);
    size_t first = 0;
    for (uint32_t k = 0; first < power.size(); ++k) {
        term = power;
        divide(term, 2 * k + 1, first);
        combine(sum, term, negative != ((k & 1) != 0));
        divide(power, x * x, first);
        while (first < power.size() && !power[first])
            ++first;
    }
}

const std::array<uint32_t, kTableWords>& piWords() {
    static const std::array<uint32_t, kTableWords> words = [] {
        Fixed pi(kTableWords + 3, 0);
        arctan(pi, 16, 5, false);
        arctan(pi, 4, 239, true);
        std::array<uint32_t, kTableWords> out;
        std::copy_n(pi.begin() + 1, kTableWords, out.begin());
        return out;
    }();
    return words;
}

uint32_t loadWord(const unsigned char* p) {
    return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
}

void storeWord(unsigned char* p, uint32_t v) {
    p[0] = static_cast<unsigned char>(v >> 24);
    p[1] = static_cast<unsigned char>(v >> 16);
    p[2] = static_cast<unsigned char>(v >> 8);
    p[3] = static_cast<unsigned char>(v);
}

class Blowfish {
public:
    static constexpr size_t kBlock = 8;

    explicit Blowfish(std::string_view key) {
        const auto& words = piWords();
        std::copy_n(words.begin(), 18, p_);
        for (int box = 0; box < 4; ++box)
            std::copy_n(words.begin() + 18 + box * 256, 256, s_[box]);
        size_t at = 0;
        for (uint32_t& p : p_) {
            uint32_t word = 0;
            for (int i = 0; i < 4; ++i, at = (at + 1) % key.size())
                word = word << 8 | static_cast<unsigned char>(key[at]);
            p ^= word;
        }
        uint32_t left = 0, right = 0;
        for (int i = 0; i < 18; i += 2) {
            run(left, right, false);
            p_[i] = left;
            p_[i + 1] = right;
        }
        for (auto& box : s_) {
            for (int i = 0; i < 256; i += 2) {
                run(left, right, false);
                box[i] = left;
                box[i + 1] = right;
            }
        }
    }

// by Prostone
    void crypt(unsigned char* block, bool decrypting) const {
        uint32_t left = loadWord(block), right = loadWord(block + 4);
        run(left, right, decrypting);
        storeWord(block, left);
        storeWord(block + 4, right);
    }

private:
    uint32_t mix(uint32_t x) const {
        return ((s_[0][x >> 24] + s_[1][(x >> 16) & 0xFF]) ^ s_[2][(x >> 8) & 0xFF]) + s_[3][x & 0xFF];
    }

    void run(uint32_t& left, uint32_t& right, bool decrypting) const {
        for (int i = 0; i < 16; ++i) {
            left ^= p_[decrypting ? 17 - i : i];
            right ^= mix(left);
            std::swap(left, right);
        }
        std::swap(left, right);
        right ^= p_[decrypting ? 1 : 16];
        left ^= p_[decrypting ? 0 : 17];
    }

    uint32_t p_[18];
    uint32_t s_[4][256];
};

std::optional<std::string> blowfish(crypto::Mode mode, std::string_view key, std::string_view iv, std::string_view data, bool decrypting) {
    constexpr size_t block = Blowfish::kBlock;
    if (key.size() < 4 || key.size() > 56 || iv.size() != block)
        return std::nullopt;
    std::string out(data);
    if (mode == crypto::Mode::Cbc) {
        if (!decrypting) {
            size_t pad = block - data.size() % block;
            out.append(pad, static_cast<char>(pad));
        } else if (data.empty() || data.size() % block) {
            return std::nullopt;
        }
    }
    Blowfish cipher(key);
    std::array<unsigned char, block> feedback;
    std::copy_n(iv.begin(), block, feedback.begin());
    auto* bytes = reinterpret_cast<unsigned char*>(out.data());
    for (size_t off = 0; off < out.size(); off += block) {
        size_t n = std::min(block, out.size() - off);
        unsigned char* current = bytes + off;
        if (mode == crypto::Mode::Cbc) {
            std::array<unsigned char, block> input;
            std::copy_n(current, block, input.begin());
            if (decrypting) {
                cipher.crypt(current, true);
                for (size_t i = 0; i < block; ++i)
                    current[i] ^= feedback[i];
                feedback = input;
            } else {
                for (size_t i = 0; i < block; ++i)
                    current[i] ^= feedback[i];
                cipher.crypt(current, false);
                std::copy_n(current, block, feedback.begin());
            }
            continue;
        }
        std::array<unsigned char, block> pad = feedback;
        cipher.crypt(pad.data(), false);
        if (mode == crypto::Mode::Ofb)
            feedback = pad;
        else if (decrypting && n == block)
            std::copy_n(current, block, feedback.begin());
        for (size_t i = 0; i < n; ++i)
            current[i] ^= pad[i];
        if (mode == crypto::Mode::Cfb && !decrypting && n == block)
            std::copy_n(current, block, feedback.begin());
    }
    if (mode == crypto::Mode::Cbc && decrypting) {
        size_t pad = static_cast<unsigned char>(out.back());
        if (pad == 0 || pad > block || out.compare(out.size() - pad, pad, std::string(pad, static_cast<char>(pad))) != 0)
            return std::nullopt;
        out.resize(out.size() - pad);
    }
    return out;
}

// made by Prostone - leakd.fr
constexpr size_t kTag = 16;

std::string doubled(const std::string& block) {
    std::string out(16, '\0');
    for (int i = 0; i < 16; ++i) {
        unsigned next = i < 15 ? static_cast<unsigned char>(block[i + 1]) >> 7 : 0;
        out[i] = static_cast<char>((static_cast<unsigned char>(block[i]) << 1 | next) & 0xFF);
    }
    if (static_cast<unsigned char>(block[0]) & 0x80)
        out[15] = static_cast<char>(out[15] ^ 0x87);
    return out;
}

std::string cmac(std::string_view key, std::string message) {
    std::string zero(16, '\0');
    std::string subkey = doubled(crypto::encrypt(crypto::Mode::Ecb, key, {}, zero)->substr(0, 16));
    if (message.empty() || message.size() % 16) {
        message += '\x80';
        message.resize((message.size() + 15) / 16 * 16, '\0');
        subkey = doubled(subkey);
    }
    for (int i = 0; i < 16; ++i)
        message[message.size() - 16 + i] = static_cast<char>(message[message.size() - 16 + i] ^ subkey[i]);
    return crypto::encrypt(crypto::Mode::Cbc, key, zero, message)->substr(message.size() - 16, 16);
}

std::string omac(std::string_view key, char tweak, std::string_view data) {
    std::string message(15, '\0');
    message += tweak;
    message += data;
    return cmac(key, std::move(message));
}

std::optional<std::string> eax(std::string_view key, std::string_view nonce, std::string_view data, bool decrypting) {
    if ((key.size() != 16 && key.size() != 24 && key.size() != 32) || nonce.empty() || (decrypting && data.size() < kTag))
        return std::nullopt;
    std::string start = omac(key, 0, nonce);
    std::string header = omac(key, 1, {});
    std::string_view input = decrypting ? data.substr(0, data.size() - kTag) : data;
    std::string out = *crypto::encrypt(crypto::Mode::Ctr, key, start, input);
    std::string tag = omac(key, 2, decrypting ? input : std::string_view(out));
    for (size_t i = 0; i < kTag; ++i)
        tag[i] = static_cast<char>(tag[i] ^ start[i] ^ header[i]);
    if (!decrypting)
        return out + tag;
    if (tag != data.substr(input.size()))
        return std::nullopt;
    return out;
}

// LeakD Env Logger
}

const Cipher* findCipher(std::string_view name) {
    for (const Cipher& cipher : kCiphers) {
        std::string_view known = cipher.name;
        if (known.size() == name.size() && std::equal(known.begin(), known.end(), name.begin(),
                                               [](char a, char b) { return a == (b >= 'A' && b <= 'Z' ? b + 32 : b); }))
            return &cipher;
    }
    return nullptr;
}

std::optional<std::string> cipherEncrypt(const Cipher& cipher, std::string_view key, std::string_view iv, std::string_view data) {
    if (cipher.blowfish)
        return blowfish(cipher.mode, key, iv, data, false);
    if (cipher.eax)
        return eax(key, iv, data, false);
    return crypto::encrypt(cipher.mode, key, iv, data);
}

std::optional<std::string> cipherDecrypt(const Cipher& cipher, std::string_view key, std::string_view iv, std::string_view data) {
    if (cipher.blowfish)
        return blowfish(cipher.mode, key, iv, data, true);
    if (cipher.eax)
        return eax(key, iv, data, true);
    return crypto::decrypt(cipher.mode, key, iv, data);
}

}
