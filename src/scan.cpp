#include "scan.hpp"

#include <cctype>

namespace pm::lang {
namespace {

bool ident_start(unsigned char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
}

bool ident_char(unsigned char c) {
    return ident_start(c) || (c >= '0' && c <= '9');
}

void mask_range(std::string& mask, std::size_t begin, std::size_t end) {
    if (end > mask.size()) end = mask.size();
    for (std::size_t i = begin; i < end; ++i) mask[i] = 1;
}

std::string mask_skipped(std::string_view text) {
    std::string mask(text.size(), 0);
    for (std::size_t i = 0; i < text.size();) {
        if (text[i] != '`') {
            ++i;
            continue;
        }
        std::size_t ticks = 0;
        while (i + ticks < text.size() && text[i + ticks] == '`') ++ticks;
        std::size_t j = i + ticks;
        bool closed = false;
        while (j < text.size()) {
            if (text[j] != '`') {
                ++j;
                continue;
            }
            std::size_t close = 0;
            while (j + close < text.size() && text[j + close] == '`') ++close;
            if (close == ticks) {
                mask_range(mask, i, j + close);
                i = j + close;
                closed = true;
                break;
            }
            j += close;
        }
        if (!closed) i += ticks;
    }

    for (std::size_t i = 0; i + 2 < text.size(); ++i) {
        if (text[i] != ':' || text[i + 1] != '/' || text[i + 2] != '/') continue;
        std::size_t begin = i;
        while (begin > 0 && !std::isspace(static_cast<unsigned char>(text[begin - 1]))) --begin;
        std::size_t end = i + 3;
        while (end < text.size() && !std::isspace(static_cast<unsigned char>(text[end]))) ++end;
        mask_range(mask, begin, end);
        i = end;
    }

    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '<' || i + 1 >= text.size()) continue;
        const unsigned char next = static_cast<unsigned char>(text[i + 1]);
        if (!(std::isalpha(next) || text[i + 1] == '/' || text[i + 1] == '!')) continue;
        const auto end = text.find('>', i + 1);
        if (end == std::string_view::npos) break;
        mask_range(mask, i, end + 1);
        i = end;
    }
    return mask;
}

void push_text(std::vector<Token>& out, std::string& pending) {
    if (pending.empty()) return;
    Token token;
    token.kind = Token::Kind::Text;
    token.text = std::move(pending);
    pending.clear();
    out.push_back(std::move(token));
}

} // namespace

std::vector<Token> tokenize(std::string_view text, std::size_t base_offset) {
    const std::string mask = mask_skipped(text);
    std::vector<Token> out;
    std::string pending;
    std::size_t i = 0;
    while (i < text.size()) {
        if (mask[static_cast<std::size_t>(i)]) {
            pending.push_back(text[i]);
            ++i;
            continue;
        }
        if (text[i] == '\\') {
            if (i + 1 < text.size() && !mask[i + 1] && text[i + 1] == '\\') {
                pending.push_back('\\');
                i += 2;
                continue;
            }
            if (i + 1 < text.size() && !mask[i + 1] && text[i + 1] == '@') {
                pending.push_back('@');
                i += 2;
                continue;
            }
            pending.push_back('\\');
            ++i;
            continue;
        }
        if (text[i] != '@' || (i > 0 && ident_char(static_cast<unsigned char>(text[i - 1])) && !mask[i - 1])) {
            pending.push_back(text[i]);
            ++i;
            continue;
        }
        const std::size_t start = i;
        std::size_t cursor = i + 1;
        if (cursor >= text.size() || !ident_start(static_cast<unsigned char>(text[cursor]))) {
            pending.push_back(text[i]);
            ++i;
            continue;
        }
        const std::size_t name_begin = cursor++;
        while (cursor < text.size() && ident_char(static_cast<unsigned char>(text[cursor]))) ++cursor;
        Reference ref;
        ref.offset = base_offset + start;
        ref.root = std::string(text.substr(name_begin, cursor - name_begin));
        while (cursor < text.size()) {
            if (text[cursor] == '.' && cursor + 1 < text.size() &&
                ident_start(static_cast<unsigned char>(text[cursor + 1]))) {
                ++cursor;
                const std::size_t field = cursor++;
                while (cursor < text.size() && ident_char(static_cast<unsigned char>(text[cursor]))) ++cursor;
                ref.path.emplace_back(text.substr(field, cursor - field));
                continue;
            }
            if (text[cursor] == '[') {
                std::size_t j = cursor + 1;
                if (j >= text.size() || text[j] < '0' || text[j] > '9') break;
                std::size_t value = 0;
                bool overflow = false;
                while (j < text.size() && text[j] >= '0' && text[j] <= '9') {
                    const std::size_t digit = static_cast<std::size_t>(text[j] - '0');
                    if (value > (static_cast<std::size_t>(-1) - digit) / 10) overflow = true;
                    value = value * 10 + digit;
                    ++j;
                }
                if (overflow || j >= text.size() || text[j] != ']') break;
                ref.path.push_back(std::to_string(value));
                cursor = j + 1;
                continue;
            }
            break;
        }
        ref.raw = std::string(text.substr(start, cursor - start));
        push_text(out, pending);
        Token token;
        token.kind = Token::Kind::Ref;
        token.ref = std::move(ref);
        out.push_back(std::move(token));
        i = cursor;
    }
    push_text(out, pending);
    return out;
}

bool sole_reference(std::string_view body, const Reference& ref) {
    std::size_t begin = 0;
    while (begin < body.size() && std::isspace(static_cast<unsigned char>(body[begin]))) ++begin;
    std::size_t end = body.size();
    while (end > begin && std::isspace(static_cast<unsigned char>(body[end - 1]))) --end;
    return body.substr(begin, end - begin) == ref.raw;
}

} // namespace pm::lang
