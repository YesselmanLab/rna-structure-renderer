/**
 * @file selection.cpp
 * @brief Parser and evaluator for the atom selection language.
 */

#include "rna_render/selection.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <stdexcept>

#include "atom_grid.hpp"

namespace rna_render {

namespace {

using Kind = Selection::Kind;

/** What follows a keyword in an expression. */
enum class Takes { nothing, list, expression, distance };

struct Keyword {
    std::string_view word;
    Kind kind;
    Takes takes;
};

constexpr std::array<Keyword, 78> keywords = {{
    {"all", Kind::all, Takes::nothing},
    {"*", Kind::all, Takes::nothing},
    {"none", Kind::none, Takes::nothing},
    {"nucleic", Kind::nucleic, Takes::nothing},
    {"polymer.nucleic", Kind::nucleic, Takes::nothing},
    {"protein", Kind::protein, Takes::nothing},
    {"polymer.protein", Kind::protein, Takes::nothing},
    {"polymer", Kind::polymer, Takes::nothing},
    {"pol.", Kind::polymer, Takes::nothing},
    {"water", Kind::water, Takes::nothing},
    {"solvent", Kind::water, Takes::nothing},
    {"sol.", Kind::water, Takes::nothing},
    {"other", Kind::other, Takes::nothing},
    {"hetatm", Kind::hetatm, Takes::nothing},
    {"het", Kind::hetatm, Takes::nothing},
    {"organic", Kind::organic, Takes::nothing},
    {"org.", Kind::organic, Takes::nothing},
    {"inorganic", Kind::inorganic, Takes::nothing},
    {"ino.", Kind::inorganic, Takes::nothing},
    {"metals", Kind::metals, Takes::nothing},
    {"hydro", Kind::hydrogens, Takes::nothing},
    {"hydrogens", Kind::hydrogens, Takes::nothing},
    {"h.", Kind::hydrogens, Takes::nothing},
    {"backbone", Kind::backbone, Takes::nothing},
    {"bb.", Kind::backbone, Takes::nothing},
    {"sidechain", Kind::sidechain, Takes::nothing},
    {"sc.", Kind::sidechain, Takes::nothing},
    {"sugar", Kind::sugar, Takes::nothing},
    {"phosphate", Kind::phosphate, Takes::nothing},
    {"base", Kind::base, Takes::nothing},
    {"model", Kind::object, Takes::list},
    {"object", Kind::object, Takes::list},
    {"m.", Kind::object, Takes::list},
    {"chain", Kind::chain, Takes::list},
    {"c.", Kind::chain, Takes::list},
    {"resi", Kind::residue, Takes::list},
    {"residue", Kind::residue, Takes::list},
    {"i.", Kind::residue, Takes::list},
    {"resn", Kind::resname, Takes::list},
    {"resname", Kind::resname, Takes::list},
    {"r.", Kind::resname, Takes::list},
    {"name", Kind::name, Takes::list},
    {"n.", Kind::name, Takes::list},
    {"elem", Kind::element, Takes::list},
    {"element", Kind::element, Takes::list},
    {"e.", Kind::element, Takes::list},
    {"index", Kind::index, Takes::list},
    {"idx.", Kind::index, Takes::list},
    {"and", Kind::logical_and, Takes::expression},
    {"&", Kind::logical_and, Takes::expression},
    {"or", Kind::logical_or, Takes::expression},
    {"|", Kind::logical_or, Takes::expression},
    {"not", Kind::logical_not, Takes::expression},
    {"!", Kind::logical_not, Takes::expression},
    {"byres", Kind::byres, Takes::expression},
    {"br.", Kind::byres, Takes::expression},
    {"bychain", Kind::bychain, Takes::expression},
    {"bc.", Kind::bychain, Takes::expression},
    {"neighbor", Kind::neighbor, Takes::expression},
    {"nbr.", Kind::neighbor, Takes::expression},
    {"bound_to", Kind::bound_to, Takes::expression},
    {"bto.", Kind::bound_to, Takes::expression},
    {"around", Kind::around, Takes::distance},
    {"a.", Kind::around, Takes::distance},
    {"expand", Kind::expand, Takes::distance},
    {"x.", Kind::expand, Takes::distance},
    {"within", Kind::within, Takes::distance},
    {"w.", Kind::within, Takes::distance},
    {"beyond", Kind::beyond, Takes::distance},
    {"be.", Kind::beyond, Takes::distance},
    // "of" only ever follows a distance; listing it keeps it out of lists
    // and stops it being read as a named selection.
    {"of", Kind::none, Takes::expression},
    // Reserved so that a typo of these PyMOL words is not taken for a name.
    {"in", Kind::none, Takes::expression},
    {"like", Kind::none, Takes::expression},
    {"gap", Kind::none, Takes::expression},
    {"near_to", Kind::none, Takes::expression},
    {"byobject", Kind::none, Takes::expression},
    {"bymolecule", Kind::none, Takes::expression},
    {"first", Kind::none, Takes::expression},
}};

auto find_keyword(std::string_view word) -> const Keyword* {
    for (const Keyword& keyword : keywords) {
        if (keyword.word == word) return &keyword;
    }
    return nullptr;
}

auto is_distance_operator(Kind kind) -> bool {
    return kind == Kind::around || kind == Kind::expand ||
           kind == Kind::within || kind == Kind::beyond;
}

/**
 * Splits an expression into words.
 *
 * Whitespace, commas and `+` separate; parentheses and the symbols ! & |
 * are words of their own.
 */
auto split_words(std::string_view expression) -> std::vector<std::string> {
    std::vector<std::string> words;
    std::string word;
    const auto flush = [&] {
        if (!word.empty()) words.push_back(std::move(word));
        word.clear();
    };
    for (const char c : expression) {
        const bool is_symbol =
            std::string_view("()!&|").find(c) != std::string_view::npos;
        const bool is_separator =
            std::string_view(" \t\n,+").find(c) != std::string_view::npos;
        if (is_symbol) {
            flush();
            words.emplace_back(1, c);
        } else if (is_separator) {
            flush();
        } else {
            word.push_back(c);
        }
    }
    flush();
    return words;
}

/** Parses "7" or "10-20" (negative numbers allowed: "-5--1"). */
auto parse_range(const std::string& word) -> std::pair<int, int> {
    const char* const end = word.data() + word.size();
    int first = 0;
    const auto [after_first, error] = std::from_chars(word.data(), end, first);
    if (error != std::errc()) {
        throw std::invalid_argument("selection: '" + word +
                                    "' is not a number or a range like 5-10");
    }
    if (after_first == end) return {first, first};
    int last = 0;
    const bool has_dash = *after_first == '-';
    const auto [after_last, last_error] =
        std::from_chars(has_dash ? after_first + 1 : after_first, end, last);
    if (!has_dash || last_error != std::errc() || after_last != end) {
        throw std::invalid_argument("selection: '" + word +
                                    "' is not a number or a range like 5-10");
    }
    return {first, last};
}

auto parse_distance(const std::string& word) -> float {
    char* end = nullptr;
    const float distance = std::strtof(word.c_str(), &end);
    // "nan" and "inf" read as numbers; neither is a distance.
    const bool is_distance = end == word.c_str() + word.size() &&
                             std::isfinite(distance) && distance >= 0.0F;
    if (!is_distance) {
        throw std::invalid_argument("selection: '" + word +
                                    "' is not a distance in angstroms");
    }
    return distance;
}

/** Reports whether @p text is @p pattern; a trailing * matches any ending. */
auto matches_word(std::string_view pattern, std::string_view text) -> bool {
    if (!pattern.empty() && pattern.back() == '*') {
        pattern.remove_suffix(1);
        return text.substr(0, pattern.size()) == pattern;
    }
    return pattern == text;
}

auto matches_any(const std::vector<std::string>& patterns,
                 std::string_view text) -> bool {
    return std::any_of(patterns.begin(), patterns.end(),
                       [text](const std::string& pattern) {
                           return matches_word(pattern, text);
                       });
}

auto in_any_range(const std::vector<std::pair<int, int>>& ranges, int value)
    -> bool {
    return std::any_of(ranges.begin(), ranges.end(),
                       [value](std::pair<int, int> range) {
                           return value >= range.first && value <= range.second;
                       });
}

enum class AtomPart { phosphate, sugar, protein_backbone, sidechain };

/**
 * Sorts a polymer atom into the part of its residue it belongs to.
 *
 * Nucleotide: P and its non-bridging oxygens are phosphate, primed atoms
 * are sugar, the base is the side chain. Amino acid: N, CA, C, O are
 * backbone and the rest is side chain.
 */
auto atom_part(const Residue& residue, std::string_view name) -> AtomPart {
    if (residue.kind == ResidueKind::protein) {
        const bool is_backbone = name == "N" || name == "CA" || name == "C" ||
                                 name == "O" || name == "OXT" || name == "H";
        return is_backbone ? AtomPart::protein_backbone : AtomPart::sidechain;
    }
    if (name == "P" || name.substr(0, 2) == "OP") return AtomPart::phosphate;
    const bool is_primed = name.find('\'') != std::string_view::npos;
    return is_primed ? AtomPart::sugar : AtomPart::sidechain;
}

auto has_carbon(const Structure& structure, const Residue& residue) -> bool {
    constexpr std::uint8_t carbon = 6;
    for (int i = residue.first_atom;
         i < residue.first_atom + residue.atom_count; ++i) {
        if (structure.atoms[i].element == carbon) return true;
    }
    return false;
}

}  // namespace

/*===========================================================================
 *  Parsing, loosest operator first. The order is PyMOL's (its parser's
 *  priority table, checked against PyMOL 3.1): "by" operators and neighbor
 *  bind weakest, then the distance operators, then or, bound_to, and, not.
 *
 *    selection           := ("byres" | "bychain" | "neighbor") selection
 *                           | distance_expression
 *    distance_expression := or_expression ("around" D | "expand" D |
 *                           "within" D "of" or_expression |
 *                           "beyond" D "of" or_expression)*
 *    or_expression       := bound_expression ("or" bound_expression)*
 *    bound_expression    := "bound_to" bound_expression | and_expression
 *    and_expression      := unary ("and" unary)*
 *    unary               := "not" unary | "(" selection ")" | property
 *==========================================================================*/

class Selection::Parser {
public:
    Parser(std::vector<std::string> words, std::vector<Node>& nodes)
        : words_(std::move(words)), nodes_(nodes) {}

    auto parse() -> int {
        if (words_.empty()) throw std::invalid_argument("selection is empty");
        const int root = parse_selection();
        if (position_ != words_.size()) {
            throw std::invalid_argument("selection: unexpected '" +
                                        words_[position_] + "'");
        }
        return root;
    }

private:
    /** Returns the kind of the next word, when it is the keyword of an
     * operator. */
    [[nodiscard]] auto next_kind() const -> Kind {
        if (position_ == words_.size()) return Kind::none;
        const Keyword* keyword = find_keyword(words_[position_]);
        return keyword != nullptr ? keyword->kind : Kind::none;
    }

    [[nodiscard]] auto next_is(std::string_view word) const -> bool {
        return position_ < words_.size() && words_[position_] == word;
    }

    auto next_word(const char* expected) -> const std::string& {
        if (position_ == words_.size()) {
            throw std::invalid_argument(std::string("selection ends where ") +
                                        expected + " should be");
        }
        return words_[position_++];
    }

    /**
     * Adds a node, refusing an expression nested deeper than any person
     * writes: evaluating one would use more stack than a browser gives.
     */
    auto add_node(Node node) -> int {
        const auto depth_below = [this](int child) {
            return child >= 0 ? depths_[static_cast<std::size_t>(child)] : 0;
        };
        // A chain of the same `and` or `or` is evaluated in a loop, so its
        // left side adds no depth.
        const bool is_chain =
            (node.kind == Kind::logical_and || node.kind == Kind::logical_or) &&
            nodes_[static_cast<std::size_t>(node.left)].kind == node.kind;
        const int depth = std::max(depth_below(node.left) + (is_chain ? 0 : 1),
                                   depth_below(node.right) + 1);
        if (depth > max_nesting) fail_too_nested();
        depths_.push_back(depth);
        nodes_.push_back(std::move(node));
        return static_cast<int>(nodes_.size()) - 1;
    }

    [[noreturn]] static void fail_too_nested() {
        throw std::invalid_argument(
            "selection: nested more than " + std::to_string(max_nesting) +
            " deep; name a part with `select` and use the name");
    }

    /** Counts one level of parser recursion for as long as it lives. */
    struct Nesting {
        explicit Nesting(int& level) : level_(level) {
            if (++level_ > max_nesting) {
                --level_;
                fail_too_nested();
            }
        }
        ~Nesting() { --level_; }
        Nesting(const Nesting&) = delete;
        auto operator=(const Nesting&) -> Nesting& = delete;

    private:
        int& level_;
    };

    auto add_operator(Kind kind, int left, int right) -> int {
        Node node;
        node.kind = kind;
        node.left = left;
        node.right = right;
        return add_node(std::move(node));
    }

    auto parse_selection() -> int {
        const Nesting nesting(nesting_);
        const Kind kind = next_kind();
        const bool is_weak_prefix = kind == Kind::byres ||
                                    kind == Kind::bychain ||
                                    kind == Kind::neighbor;
        if (!is_weak_prefix) return parse_distance_expression();
        ++position_;
        return add_operator(kind, parse_selection(), -1);
    }

    auto parse_distance_expression() -> int {
        int left = parse_or();
        while (is_distance_operator(next_kind())) {
            Node node;
            node.kind = next_kind();
            ++position_;
            node.distance = parse_distance(next_word("a distance"));
            node.left = left;
            const bool has_reference =
                node.kind == Kind::within || node.kind == Kind::beyond;
            if (has_reference) {
                if (next_word("'of'") != "of") {
                    throw std::invalid_argument(
                        "selection: expected 'of' after the distance, as in "
                        "'within 5 of chain A'");
                }
                node.right = parse_or();
            }
            left = add_node(std::move(node));
        }
        return left;
    }

    auto parse_or() -> int {
        int left = parse_bound();
        while (next_kind() == Kind::logical_or) {
            ++position_;
            left = add_operator(Kind::logical_or, left, parse_bound());
        }
        return left;
    }

    auto parse_bound() -> int {
        if (next_kind() != Kind::bound_to) return parse_and();
        ++position_;
        return add_operator(Kind::bound_to, parse_bound(), -1);
    }

    auto parse_and() -> int {
        int left = parse_unary();
        while (next_kind() == Kind::logical_and) {
            ++position_;
            left = add_operator(Kind::logical_and, left, parse_unary());
        }
        return left;
    }

    auto parse_unary() -> int {
        const Nesting nesting(nesting_);
        if (next_kind() == Kind::logical_not) {
            ++position_;
            return add_operator(Kind::logical_not, parse_unary(), -1);
        }
        if (next_is("(")) {
            ++position_;
            const int inner = parse_selection();
            if (next_word("')'") != ")") {
                throw std::invalid_argument("selection: missing ')'");
            }
            return inner;
        }
        return parse_property();
    }

    auto parse_property() -> int {
        const std::string& word = next_word("a selection");
        if (word.find('/') != std::string::npos) return parse_macro(word);
        const Keyword* keyword = find_keyword(word);
        Node node;
        if (keyword == nullptr) {
            if (word == ")")
                throw std::invalid_argument("selection: unexpected ')'");
            node.kind = Kind::named;
            node.words.push_back(word);
            return add_node(std::move(node));
        }
        if (keyword->takes == Takes::expression ||
            keyword->takes == Takes::distance) {
            throw std::invalid_argument("selection: '" + word +
                                        "' cannot start a selection");
        }
        node.kind = keyword->kind;
        if (keyword->takes == Takes::list) read_list(node, word);
        return add_node(std::move(node));
    }

    /** A list runs until the next keyword or parenthesis. */
    void read_list(Node& node, const std::string& property) {
        while (position_ < words_.size() && !next_is("(") && !next_is(")") &&
               find_keyword(words_[position_]) == nullptr) {
            add_list_item(node, words_[position_++]);
        }
        if (node.words.empty() && node.ranges.empty()) {
            throw std::invalid_argument("selection: '" + property +
                                        "' needs at least one value");
        }
    }

    static void add_list_item(Node& node, const std::string& item) {
        const bool is_numeric =
            node.kind == Kind::residue || node.kind == Kind::index;
        if (is_numeric) {
            node.ranges.push_back(parse_range(item));
        } else {
            // As in PyMOL, '' names the empty chain id of some PDB files.
            const bool is_empty_name = item == "''" || item == "\"\"";
            node.words.push_back(is_empty_name ? "" : item);
        }
    }

    /**
     * Reads a PyMOL-style macro. With a leading slash the fields are
     * /object/segment/chain/resi/name from the left; without one they are
     * chain/resi/name from the right, so "10/P" is residue 10, atom P.
     * The segment field is accepted and ignored.
     */
    auto parse_macro(const std::string& word) -> int {
        std::vector<std::string> fields(1);
        for (const char c : word) {
            if (c == '/') {
                fields.emplace_back();
            } else {
                fields.back().push_back(c);
            }
        }
        constexpr std::size_t field_count = 5;
        const bool is_left_aligned = word.front() == '/';
        if (is_left_aligned) {
            fields.erase(fields.begin());
            fields.resize(std::max(fields.size(), field_count));
        } else if (fields.size() < field_count) {
            fields.insert(fields.begin(), field_count - fields.size(), "");
        }
        if (fields.size() != field_count) {
            throw std::invalid_argument("selection: '" + word +
                                        "' has too many '/' fields");
        }
        constexpr std::array<Kind, field_count> field_kinds = {
            Kind::object, Kind::all, Kind::chain, Kind::residue, Kind::name};
        Node all;
        int result = add_node(all);
        for (std::size_t i = 0; i < field_count; ++i) {
            if (fields[i].empty() || field_kinds[i] == Kind::all) continue;
            Node node;
            node.kind = field_kinds[i];
            for (const std::string& item : split_words(fields[i])) {
                add_list_item(node, item);
            }
            result = add_operator(Kind::logical_and, result,
                                  add_node(std::move(node)));
        }
        return result;
    }

    std::vector<std::string> words_;
    static constexpr int max_nesting = 200;

    std::vector<Node>& nodes_;
    std::vector<int> depths_;  // of the tree under each node
    int nesting_ = 0;
    std::size_t position_ = 0;
};

Selection::Selection(std::string_view expression) {
    root_ = Parser(split_words(expression), nodes_).parse();
}

/*===========================================================================
 *  Evaluation: every node becomes a mask over the atoms
 *==========================================================================*/

class Selection::Evaluator {
public:
    Evaluator(const std::vector<Node>& nodes, const Structure& structure,
              const NamedSelections& named)
        : nodes_(nodes), structure_(structure), named_(named) {}

    [[nodiscard]] auto mask_of(int node_index) const -> AtomMask {
        const Node& node = nodes_[node_index];
        switch (node.kind) {
            case Kind::named:
                return named_selection(node.words.front());
            case Kind::logical_and:
                return combine(node, [](bool a, bool b) { return a && b; });
            case Kind::logical_or:
                return combine(node, [](bool a, bool b) { return a || b; });
            case Kind::logical_not:
                return inverted(mask_of(node.left));
            case Kind::byres:
                return whole_groups(mask_of(node.left), residue_of_atom());
            case Kind::bychain:
                return whole_groups(mask_of(node.left), chain_of_atom());
            case Kind::neighbor:
                return bonded_to(mask_of(node.left), false);
            case Kind::bound_to:
                return bonded_to(mask_of(node.left), true);
            case Kind::around:
            case Kind::expand:
            case Kind::within:
            case Kind::beyond:
                return by_distance(node);
            default:
                return atoms_with_property(node);
        }
    }

private:
    [[nodiscard]] auto atom_count() const -> std::size_t {
        return structure_.atoms.size();
    }

    [[nodiscard]] auto named_selection(const std::string& name) const
        -> AtomMask {
        const auto found = named_.find(name);
        if (found != named_.end()) return found->second;
        // As in PyMOL, an object's name selects its atoms.
        const int object_index = find_object(structure_, name);
        if (object_index < 0) {
            throw std::invalid_argument(
                "selection: '" + name +
                "' is not a selection word, a named selection or an object");
        }
        const Object& object = structure_.objects[object_index];
        AtomMask mask(atom_count(), 0);
        std::fill_n(mask.begin() + object.first_atom, object.atom_count, 1);
        return mask;
    }

    template <class Combine>
    [[nodiscard]] auto combine(const Node& node, Combine combine_flags) const
        -> AtomMask {
        // "a or b or c ..." is a chain down the left side: it is walked
        // in a loop, so a list of thousands of terms needs no deep stack.
        std::vector<int> right_sides;
        const Node* first = &node;
        while (first->kind == node.kind) {
            right_sides.push_back(first->right);
            first = &nodes_[first->left];
        }
        AtomMask mask = mask_of(static_cast<int>(first - nodes_.data()));
        for (auto side = right_sides.rbegin(); side != right_sides.rend();
             ++side) {
            const AtomMask right = mask_of(*side);
            for (std::size_t i = 0; i < mask.size(); ++i) {
                mask[i] = combine_flags(mask[i] != 0, right[i] != 0) ? 1 : 0;
            }
        }
        return mask;
    }

    static auto inverted(AtomMask mask) -> AtomMask {
        for (char& flag : mask) flag = flag == 0 ? 1 : 0;
        return mask;
    }

    [[nodiscard]] auto residue_of_atom() const -> std::vector<int> {
        std::vector<int> group(atom_count());
        for (std::size_t i = 0; i < group.size(); ++i) {
            group[i] = structure_.atoms[i].residue_index;
        }
        return group;
    }

    [[nodiscard]] auto chain_of_atom() const -> std::vector<int> {
        std::vector<int> group = residue_of_atom();
        for (int& index : group) index = structure_.residues[index].chain_index;
        return group;
    }

    /** Selects every atom whose group holds a selected atom. */
    static auto whole_groups(const AtomMask& mask,
                             const std::vector<int>& group) -> AtomMask {
        if (group.empty()) return {};  // no atoms, as when all were removed
        const int group_count =
            *std::max_element(group.begin(), group.end()) + 1;
        std::vector<char> is_group_hit(static_cast<std::size_t>(group_count),
                                       0);
        for (std::size_t i = 0; i < mask.size(); ++i) {
            if (mask[i] != 0) is_group_hit[group[i]] = 1;
        }
        AtomMask result(mask.size());
        for (std::size_t i = 0; i < mask.size(); ++i)
            result[i] = is_group_hit[group[i]];
        return result;
    }

    [[nodiscard]] auto bonded_to(const AtomMask& mask,
                                 bool includes_itself) const -> AtomMask {
        AtomMask result(mask.size(), 0);
        for (const Bond& bond : structure_.bonds) {
            if (mask[bond.first] != 0) result[bond.second] = 1;
            if (mask[bond.second] != 0) result[bond.first] = 1;
        }
        for (std::size_t i = 0; i < mask.size(); ++i) {
            if (mask[i] != 0) result[i] = includes_itself ? 1 : 0;
        }
        return result;
    }

    /** Flags every atom within @p distance of an atom of @p reference. */
    [[nodiscard]] auto near(const AtomMask& reference, float distance) const
        -> AtomMask {
        AtomMask is_near(atom_count(), 0);
        std::vector<int> members;
        for (std::size_t i = 0; i < reference.size(); ++i) {
            if (reference[i] != 0) members.push_back(static_cast<int>(i));
        }
        if (members.empty()) return is_near;
        // A cell at least as wide as the distance, and never so small that
        // the grid over a large structure runs to millions of cells.
        constexpr float min_cell_size = 3.0F;
        const AtomGrid grid(structure_.atoms, members,
                            std::max(distance, min_cell_size));
        for (std::size_t i = 0; i < is_near.size(); ++i) {
            const Vec3 position = structure_.atoms[i].position;
            grid.for_each_near(position, [&](int member) {
                const Vec3 offset =
                    structure_.atoms[member].position - position;
                if (dot(offset, offset) <= distance * distance) is_near[i] = 1;
            });
        }
        return is_near;
    }

    [[nodiscard]] auto by_distance(const Node& node) const -> AtomMask {
        const AtomMask left = mask_of(node.left);
        const bool has_reference = node.right >= 0;
        const AtomMask is_near =
            near(has_reference ? mask_of(node.right) : left, node.distance);
        AtomMask result(left.size());
        for (std::size_t i = 0; i < left.size(); ++i) {
            const bool is_left = left[i] != 0;
            const bool is_close = is_near[i] != 0;
            bool is_selected = false;
            if (node.kind == Kind::around) is_selected = is_close && !is_left;
            if (node.kind == Kind::expand) is_selected = is_close || is_left;
            if (node.kind == Kind::within) is_selected = is_left && is_close;
            if (node.kind == Kind::beyond) is_selected = is_left && !is_close;
            result[i] = is_selected ? 1 : 0;
        }
        return result;
    }

    [[nodiscard]] auto atoms_with_property(const Node& node) const -> AtomMask {
        AtomMask mask(atom_count());
        for (std::size_t i = 0; i < mask.size(); ++i) {
            mask[i] = has_property(node, static_cast<int>(i)) ? 1 : 0;
        }
        return mask;
    }

    [[nodiscard]] auto has_property(const Node& node, int atom_index) const
        -> bool {
        const Atom& atom = structure_.atoms[atom_index];
        const Residue& residue = structure_.residues[atom.residue_index];
        const bool is_polymer = residue.kind == ResidueKind::nucleic ||
                                residue.kind == ResidueKind::protein;
        const auto is_part = [&](AtomPart part) {
            return is_polymer && atom_part(residue, atom.name) == part;
        };
        constexpr std::uint8_t hydrogen = 1;
        switch (node.kind) {
            case Kind::all:
                return true;
            case Kind::nucleic:
                return residue.kind == ResidueKind::nucleic;
            case Kind::protein:
                return residue.kind == ResidueKind::protein;
            case Kind::polymer:
                return is_polymer;
            case Kind::water:
                return residue.kind == ResidueKind::water;
            case Kind::other:
                return residue.kind == ResidueKind::other;
            case Kind::hetatm:
                return !is_polymer;
            case Kind::organic:
                return residue.kind == ResidueKind::other &&
                       has_carbon(structure_, residue);
            case Kind::inorganic:
                return residue.kind == ResidueKind::other &&
                       !has_carbon(structure_, residue);
            case Kind::metals:
                return is_metal(atom.element);
            case Kind::hydrogens:
                return atom.element == hydrogen;
            // As in PyMOL, a nucleotide's backbone is phosphate plus sugar.
            case Kind::backbone:
                return !is_part(AtomPart::sidechain) && is_polymer;
            case Kind::phosphate:
                return is_part(AtomPart::phosphate);
            case Kind::sugar:
                return is_part(AtomPart::sugar);
            case Kind::sidechain:
                return is_part(AtomPart::sidechain);
            case Kind::base:
                return residue.kind == ResidueKind::nucleic &&
                       is_part(AtomPart::sidechain);
            case Kind::object:
                return matches_any(
                    node.words,
                    structure_
                        .objects[structure_.chains[residue.chain_index]
                                     .object_index]
                        .name);
            case Kind::chain:
                return matches_any(node.words,
                                   structure_.chains[residue.chain_index].id);
            case Kind::resname:
                return matches_any(node.words, residue.name);
            case Kind::name:
                return matches_any(node.words, atom.name);
            case Kind::element:
                return std::any_of(node.words.begin(), node.words.end(),
                                   [&atom](const std::string& symbol) {
                                       return element_from_symbol(symbol) ==
                                              atom.element;
                                   });
            case Kind::residue:
                return in_any_range(node.ranges, residue.number);
            case Kind::index:
                return in_any_range(node.ranges, atom_index + 1);
            default:
                return false;  // Kind::none
        }
    }

    const std::vector<Node>& nodes_;
    const Structure& structure_;
    const NamedSelections& named_;
};

auto Selection::select(const Structure& structure,
                       const NamedSelections& named) const -> AtomMask {
    return Evaluator(nodes_, structure, named).mask_of(root_);
}

auto is_selection_word(std::string_view word) -> bool {
    return find_keyword(word) != nullptr;
}

auto count_selected(const AtomMask& mask) -> int {
    return static_cast<int>(std::count_if(mask.begin(), mask.end(),
                                          [](char flag) { return flag != 0; }));
}

}  // namespace rna_render
