#pragma once

/**
 * @file selection.hpp
 * @brief A language for choosing atoms, modeled on PyMOL's selection algebra.
 *
 * Properties (PyMOL short forms in brackets):
 *
 *   all, none
 *   chain A+B [c.]            chain ids
 *   resi 5+10-20 [i.]         residue numbers and inclusive ranges
 *   resn G+MG [r.]            residue names
 *   name P+C4'+O* [n.]        atom names; a trailing * matches any ending
 *   elem P+MG [e.]            element symbols
 *   index 1-100               atoms by position in the file, from 1
 *   model 1y26 [m., object]   everything loaded under that object name
 *   A/10/P                    macro: chain/resi/name, empty field = any
 *   /1y26//A/10/P             macro from the left: /object/segment/chain/...
 *   polymer [pol.], polymer.nucleic (nucleic), polymer.protein (protein)
 *   solvent [sol.] (water), organic [org.], inorganic [ino.], metals,
 *   hetatm (here: everything that is not polymer)
 *   hydro [h.], backbone [bb.] (a nucleotide's phosphate + sugar),
 *   sidechain [sc.] (a nucleotide's base), phosphate, sugar, base
 *   <name>                    a named selection (see NamedSelections), or
 *                             an object's name
 *
 * Operators, from tightest to loosest (PyMOL's order):
 *
 *   not X  [!]
 *   X and Y  [&]
 *   bound_to X [bto.]         X plus the atoms bonded to it
 *   X or Y  [|]
 *   X around 5 [a.]           atoms within 5 A of X, without X
 *   X expand 5 [x.]           X plus the atoms within 5 A of it
 *   X within 5 of Y [w.]      atoms of X within 5 A of Y
 *   X beyond 5 of Y [be.]     atoms of X farther than 5 A from all of Y
 *   byres X [br.]             whole residues with an atom in X
 *   bychain X [bc.]           whole chains with an atom in X
 *   neighbor X [nbr.]         atoms bonded to X, without X
 *
 * So `byres name P and chain A around 5` is byres((name P and chain A)
 * around 5).
 *
 * Lists take `+`, a comma or a space. Parentheses group. The spellings
 * `residue`, `resname` and `element` are accepted too.
 *
 * Example: `byres polymer.nucleic within 4 of organic`.
 */

#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "rna_render/structure.hpp"

namespace rna_render {

/** One flag per atom of a structure; non-zero = selected. */
using AtomMask = std::vector<char>;

/** Selections saved under a name, usable as a word in later expressions. */
using NamedSelections = std::map<std::string, AtomMask, std::less<>>;

/** A parsed selection expression. */
class Selection {
public:
    /**
     * Parses @p expression.
     *
     * @throws std::invalid_argument naming the word that could not be read.
     */
    explicit Selection(std::string_view expression);

    /**
     * Returns the atoms of @p structure the expression selects.
     *
     * @param structure Structure to select from.
     * @param named     Named selections the expression may refer to; each
     *                  mask must have one flag per atom of @p structure.
     * @throws std::invalid_argument if the expression uses a word that is
     *         neither part of the language nor a name in @p named.
     */
    [[nodiscard]] auto select(const Structure& structure,
                              const NamedSelections& named = {}) const
        -> AtomMask;

    /** The kinds of node in the parsed expression. */
    enum class Kind {
        // properties of one atom
        all,
        none,
        nucleic,
        protein,
        polymer,
        water,
        other,
        hetatm,
        organic,
        inorganic,
        metals,
        hydrogens,
        backbone,
        sidechain,
        phosphate,
        sugar,
        base,
        object,
        chain,
        residue,
        resname,
        name,
        element,
        index,
        named,
        // operators
        logical_and,
        logical_or,
        logical_not,
        byres,
        bychain,
        neighbor,
        bound_to,
        around,
        expand,
        within,
        beyond,
    };

private:
    struct Node {
        Kind kind = Kind::all;
        std::vector<std::string> words;           // chain, resname, name...
        std::vector<std::pair<int, int>> ranges;  // residue, index
        float distance = 0.0F;                    // around, expand, within...
        int left = -1;
        int right = -1;
    };

    class Parser;
    class Evaluator;

    std::vector<Node> nodes_;
    int root_ = -1;
};

/**
 * Reports whether @p word belongs to the selection language (a property,
 * an operator or a short form), and so cannot name a selection.
 */
[[nodiscard]] auto is_selection_word(std::string_view word) -> bool;

/** Returns the number of selected atoms in @p mask. */
[[nodiscard]] auto count_selected(const AtomMask& mask) -> int;

}  // namespace rna_render
