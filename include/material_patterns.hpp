#ifndef EAS_MATERIAL_PATTERNS_HPP
#define EAS_MATERIAL_PATTERNS_HPP

#include <array>
#include <cstdint>
#include <string_view>
#include <vector>

namespace eas {

struct MaterialCounts {
    int q = 0;  // Queens
    int r = 0;  // Rooks
    int l = 0;  // Minor pieces (bishops + knights)
    int p = 0;  // Pawns

    constexpr bool operator==(const MaterialCounts& o) const noexcept {
        return q == o.q && r == o.r && l == o.l && p == o.p;
    }
    constexpr bool operator!=(const MaterialCounts& o) const noexcept {
        return !(*this == o);
    }
};

enum class RelOp : std::uint8_t {
    EXACTLY,         // actual == value
    AT_LEAST,        // actual >= value
    AT_MOST,         // actual <= value
    EQ_OPP,          // actual == other
    NE_OPP,          // actual != other
    LESS_OPP,        // actual <= other - value  (pgn-extract: N<)
    MORE_OPP,        // actual >= other + value  (pgn-extract: N>)
    EXACT_LESS_OPP,  // actual == other - value  (pgn-extract: N<=)
    EXACT_MORE_OPP   // actual == other + value  (pgn-extract: N>=)
};

struct PieceConstraint {
    RelOp op = RelOp::EXACTLY;
    int value = 0;

    [[nodiscard]] constexpr bool matches(int actual, int other) const noexcept {
        switch (op) {
            case RelOp::EXACTLY:
                return actual == value;
            case RelOp::AT_LEAST:
                return actual >= value;
            case RelOp::AT_MOST:
                return actual <= value;
            case RelOp::EQ_OPP:
                return actual == other;
            case RelOp::NE_OPP:
                return actual != other;
            case RelOp::LESS_OPP:
                return actual + value <= other;
            case RelOp::MORE_OPP:
                return actual - value >= other;
            case RelOp::EXACT_LESS_OPP:
                return actual + value == other;
            case RelOp::EXACT_MORE_OPP:
                return actual - value == other;
        }
        return false;
    }
};

struct SidePattern {
    PieceConstraint q;
    PieceConstraint r;
    PieceConstraint l;
    PieceConstraint p;

    [[nodiscard]] constexpr bool matches(const MaterialCounts& self,
                                         const MaterialCounts& opp) const noexcept {
        return q.matches(self.q, opp.q) && r.matches(self.r, opp.r) &&
               l.matches(self.l, opp.l) && p.matches(self.p, opp.p);
    }
};

struct MaterialRule {
    int move_depth = 0;
    SidePattern side1;
    SidePattern side2;
    bool both_colors = false;
};

// Parses a single pgn-extract material rule line (e.g., "08 q+r*l*p3+ q=r=l=p2>").
// Throws std::invalid_argument on malformed input.
[[nodiscard]] MaterialRule parseMaterialRule(std::string_view line, bool both_colors = false);

// Parses a list of rule lines, optionally swapping side1 and side2.
template <typename Container>
[[nodiscard]] std::vector<MaterialRule> buildRuleSet(const Container& lines,
                                                     bool both_colors = false,
                                                     bool swap_sides = false) {
    std::vector<MaterialRule> rules;
    rules.reserve(lines.size());
    for (std::string_view line : lines) {
        MaterialRule rule = parseMaterialRule(line, both_colors);
        if (swap_sides) {
            std::swap(rule.side1, rule.side2);
        }
        rules.push_back(rule);
    }
    return rules;
}

class PatternMatcher {
   public:
    explicit PatternMatcher(const std::vector<MaterialRule>* rules = nullptr,
                            bool reject_equal_material = false);

    void setRules(const std::vector<MaterialRule>* rules, bool reject_equal_material = false);
    void reset() noexcept;
    void step(const MaterialCounts& white, const MaterialCounts& black, int ply) noexcept;

    [[nodiscard]] bool matched() const noexcept { return matched_; }
    [[nodiscard]] int firstMatchPly() const noexcept { return first_match_ply_; }

   private:
    const std::vector<MaterialRule>* rules_ = nullptr;
    std::vector<int> match_depth_normal_;
    std::vector<int> match_depth_swapped_;
    std::vector<std::uint16_t> active_normal_;
    std::vector<std::uint16_t> active_swapped_;
    MaterialCounts prev_w_{};
    MaterialCounts prev_b_{};
    bool has_prev_ = false;
    bool reject_equal_material_ = false;
    bool matched_ = false;
    int first_match_ply_ = -1;
};

// Sacrifice levels matching EAS Tool V6.0 (indices 0..5 -> 1, 2, 3, 4, 5, 9).
inline constexpr std::array<int, 6> SAC_LEVELS = {1, 2, 3, 4, 5, 9};

struct PatternBank {
    std::array<std::vector<MaterialRule>, 6> sac_white;
    std::array<std::vector<MaterialRule>, 6> sac_black;
    std::vector<MaterialRule> no_endgame;
    std::vector<MaterialRule> no_endgame_draws;
    std::vector<MaterialRule> imbalance;

    static const PatternBank& instance();

   private:
    PatternBank();
};

}  // namespace eas

#endif  // EAS_MATERIAL_PATTERNS_HPP
