#include "material_patterns.hpp"

#include <algorithm>
#include <cctype>
#include <stdexcept>
#include <string>

#include "pattern_data.hpp"

namespace eas {

namespace {

PieceConstraint parseConstraint(std::string_view str, std::size_t& pos) {
    PieceConstraint c;
    c.op = RelOp::EXACTLY;
    c.value = 1;

    if (pos < str.size() && std::isdigit(static_cast<unsigned char>(str[pos]))) {
        c.value = str[pos] - '0';
        ++pos;
        if (pos < str.size() && std::isdigit(static_cast<unsigned char>(str[pos]))) {
            throw std::invalid_argument("Multi-digit count not supported in material pattern: " +
                                        std::string(str));
        }
    }

    if (pos >= str.size()) {
        return c;
    }

    const char ch = str[pos];
    switch (ch) {
        case '*':
            c.op = RelOp::AT_LEAST;
            c.value = 0;
            ++pos;
            break;
        case '+':
            c.op = RelOp::AT_LEAST;
            ++pos;
            break;
        case '-':
            c.op = RelOp::AT_MOST;
            ++pos;
            break;
        case '=':
            c.op = RelOp::EQ_OPP;
            c.value = 0;
            ++pos;
            break;
        case '#':
            c.op = RelOp::NE_OPP;
            c.value = 0;
            ++pos;
            break;
        case '<':
            ++pos;
            if (pos < str.size() && str[pos] == '=') {
                c.op = RelOp::EXACT_LESS_OPP;
                ++pos;
            } else {
                c.op = RelOp::LESS_OPP;
            }
            break;
        case '>':
            ++pos;
            if (pos < str.size() && str[pos] == '=') {
                c.op = RelOp::EXACT_MORE_OPP;
                ++pos;
            } else {
                c.op = RelOp::MORE_OPP;
            }
            break;
        default:
            break;
    }

    return c;
}

SidePattern parseSidePattern(std::string_view token) {
    // Unmentioned pieces default to EXACTLY 0, matching pgn-extract's end.c.
    SidePattern sp;
    std::size_t pos = 0;
    while (pos < token.size()) {
        const char piece = static_cast<char>(std::tolower(static_cast<unsigned char>(token[pos])));
        ++pos;
        PieceConstraint constraint = parseConstraint(token, pos);
        switch (piece) {
            case 'q':
                sp.q = constraint;
                break;
            case 'r':
                sp.r = constraint;
                break;
            case 'l':
                sp.l = constraint;
                break;
            case 'p':
                sp.p = constraint;
                break;
            default:
                throw std::invalid_argument("Unsupported piece letter in material pattern: " +
                                            std::string(token));
        }
    }
    return sp;
}

std::string_view nextToken(std::string_view line, std::size_t& pos) {
    while (pos < line.size() && std::isspace(static_cast<unsigned char>(line[pos]))) {
        ++pos;
    }
    const std::size_t start = pos;
    while (pos < line.size() && !std::isspace(static_cast<unsigned char>(line[pos]))) {
        ++pos;
    }
    return line.substr(start, pos - start);
}

}  // namespace

MaterialRule parseMaterialRule(std::string_view line, bool both_colors) {
    std::size_t pos = 0;
    const std::string_view depth_tok = nextToken(line, pos);
    const std::string_view side1_tok = nextToken(line, pos);
    const std::string_view side2_tok = nextToken(line, pos);

    if (depth_tok.empty() || side1_tok.empty() || side2_tok.empty()) {
        throw std::invalid_argument("Invalid material rule (expected 3 tokens): " +
                                    std::string(line));
    }

    int move_depth = 0;
    for (char ch : depth_tok) {
        if (!std::isdigit(static_cast<unsigned char>(ch))) {
            throw std::invalid_argument("Invalid move depth in material rule: " +
                                        std::string(line));
        }
        move_depth = move_depth * 10 + (ch - '0');
    }

    MaterialRule rule;
    rule.move_depth = move_depth;
    rule.side1 = parseSidePattern(side1_tok);
    rule.side2 = parseSidePattern(side2_tok);
    rule.both_colors = both_colors;
    return rule;
}

PatternMatcher::PatternMatcher(const std::vector<MaterialRule>* rules,
                               bool reject_equal_material) {
    setRules(rules, reject_equal_material);
}

void PatternMatcher::setRules(const std::vector<MaterialRule>* rules,
                              bool reject_equal_material) {
    rules_ = rules;
    reject_equal_material_ = reject_equal_material;
    const std::size_t count = rules_ ? rules_->size() : 0;
    match_depth_normal_.assign(count, 0);
    match_depth_swapped_.assign(count, 0);
    active_normal_.clear();
    active_swapped_.clear();
    active_normal_.reserve(count);
    active_swapped_.reserve(count);
    has_prev_ = false;
    matched_ = false;
    first_match_ply_ = -1;
}

void PatternMatcher::reset() noexcept {
    if (matched_) {
        std::fill(match_depth_normal_.begin(), match_depth_normal_.end(), 0);
        std::fill(match_depth_swapped_.begin(), match_depth_swapped_.end(), 0);
    } else {
        for (std::uint16_t idx : active_normal_) {
            match_depth_normal_[idx] = 0;
        }
        for (std::uint16_t idx : active_swapped_) {
            match_depth_swapped_[idx] = 0;
        }
    }
    active_normal_.clear();
    active_swapped_.clear();
    has_prev_ = false;
    matched_ = false;
    first_match_ply_ = -1;
}

void PatternMatcher::step(const MaterialCounts& white,
                          const MaterialCounts& black,
                          int ply) noexcept {
    if (!rules_ || matched_) {
        return;
    }

    // Fast path 1: material unchanged since previous ply (quiet moves).
    // Only rules already in active_normal_ / active_swapped_ can match this position.
    if (has_prev_ && white == prev_w_ && black == prev_b_) {
        for (std::uint16_t idx : active_normal_) {
            if (match_depth_normal_[idx] >= (*rules_)[idx].move_depth) {
                matched_ = true;
                first_match_ply_ = ply;
                return;
            }
            ++match_depth_normal_[idx];
        }
        for (std::uint16_t idx : active_swapped_) {
            if (match_depth_swapped_[idx] >= (*rules_)[idx].move_depth) {
                matched_ = true;
                first_match_ply_ = ply;
                return;
            }
            ++match_depth_swapped_[idx];
        }
        return;
    }

    prev_w_ = white;
    prev_b_ = black;
    has_prev_ = true;

    // Fast path 2: equal material can never match sac or imbalance rule sets.
    if (reject_equal_material_ && white == black) {
        for (std::uint16_t idx : active_normal_) {
            match_depth_normal_[idx] = 0;
        }
        for (std::uint16_t idx : active_swapped_) {
            match_depth_swapped_[idx] = 0;
        }
        active_normal_.clear();
        active_swapped_.clear();
        return;
    }

    active_normal_.clear();
    active_swapped_.clear();

    const std::size_t n = rules_->size();
    for (std::size_t i = 0; i < n; ++i) {
        const MaterialRule& rule = (*rules_)[i];

        if (rule.side1.matches(white, black) && rule.side2.matches(black, white)) {
            if (match_depth_normal_[i] >= rule.move_depth) {
                matched_ = true;
                first_match_ply_ = ply;
                return;
            }
            ++match_depth_normal_[i];
            active_normal_.push_back(static_cast<std::uint16_t>(i));
        } else {
            match_depth_normal_[i] = 0;
        }

        if (rule.both_colors) {
            if (rule.side1.matches(black, white) && rule.side2.matches(white, black)) {
                if (match_depth_swapped_[i] >= rule.move_depth) {
                    matched_ = true;
                    first_match_ply_ = ply;
                    return;
                }
                ++match_depth_swapped_[i];
                active_swapped_.push_back(static_cast<std::uint16_t>(i));
            } else {
                match_depth_swapped_[i] = 0;
            }
        }
    }
}

PatternBank::PatternBank() {
    sac_white[0] = buildRuleSet(patterns::SAC_1_WHITE, false, false);
    sac_white[1] = buildRuleSet(patterns::SAC_2_WHITE, false, false);
    sac_white[2] = buildRuleSet(patterns::SAC_3_WHITE, false, false);
    sac_white[3] = buildRuleSet(patterns::SAC_4_WHITE, false, false);
    sac_white[4] = buildRuleSet(patterns::SAC_5_WHITE, false, false);
    sac_white[5] = buildRuleSet(patterns::SAC_QUEEN_WHITE, false, false);

    sac_black[0] = buildRuleSet(patterns::SAC_1_WHITE, false, true);
    sac_black[1] = buildRuleSet(patterns::SAC_2_WHITE, false, true);
    sac_black[2] = buildRuleSet(patterns::SAC_3_WHITE, false, true);
    sac_black[3] = buildRuleSet(patterns::SAC_4_WHITE, false, true);
    sac_black[4] = buildRuleSet(patterns::SAC_5_WHITE, false, true);
    sac_black[5] = buildRuleSet(patterns::SAC_QUEEN_WHITE, false, true);

    no_endgame = buildRuleSet(patterns::NO_ENDGAME, true, false);
    no_endgame_draws = buildRuleSet(patterns::NO_ENDGAME_DRAWS, true, false);
    imbalance = buildRuleSet(patterns::IMBALANCE, true, false);
}

const PatternBank& PatternBank::instance() {
    static const PatternBank bank;
    return bank;
}

}  // namespace eas
