/**
 * @file selection_test.cpp
 * @brief The atom selection language.
 */

#include "rna_render/selection.hpp"

#include "check.hpp"

using namespace rna_render;

namespace {

auto count(const Structure& structure, const std::string& expression,
           const NamedSelections& named = {}) -> int {
    return count_selected(Selection(expression).select(structure, named));
}

}  // namespace

void run_tests(const std::string& fixture_dir) {
    // Residue 10 (G): P, O5', C1', N9. Residue 11 (C): P, C1'. Then MG 101.
    const Structure structure = parse_structure(
        testing::read_fixture(fixture_dir + "/small-hairpin-two-models.cif"));
    CHECK_EQUAL(count(structure, "all"), 7, "all");
    CHECK_EQUAL(count(structure, "*"), 7, "star");
    CHECK_EQUAL(count(structure, "nucleic"), 6, "nucleic");
    CHECK_EQUAL(count(structure, "polymer"), 6, "polymer");
    CHECK_EQUAL(count(structure, "backbone"), 5, "backbone: phosphate + sugar");
    CHECK_EQUAL(count(structure, "phosphate"), 2, "phosphate");
    CHECK_EQUAL(count(structure, "sugar"), 3, "sugar: O5' and two C1'");
    CHECK_EQUAL(count(structure, "base"), 1, "base: N9");
    CHECK_EQUAL(count(structure, "sc."), 1, "side chain of a nucleotide");
    CHECK_EQUAL(count(structure, "chain X"), 7, "chain");
    CHECK_EQUAL(count(structure, "c. Y"), 0, "absent chain");
    CHECK_EQUAL(count(structure, "resi 10"), 4, "residue number");
    CHECK_EQUAL(count(structure, "i. 10-11"), 6, "residue range, short form");
    CHECK_EQUAL(count(structure, "resi 10+101"), 5, "list with +");
    CHECK_EQUAL(count(structure, "resn C+MG"), 3, "residue names");
    CHECK_EQUAL(count(structure, "name P"), 2, "atom name");
    CHECK_EQUAL(count(structure, "name C*"), 2, "name wildcard");
    CHECK_EQUAL(count(structure, "elem MG"), 1, "element");
    CHECK_EQUAL(count(structure, "metals"), 1, "metals");
    CHECK_EQUAL(count(structure, "X/10/P"), 1, "macro chain/resi/name");
    CHECK_EQUAL(count(structure, "11/"), 2, "macro resi/any name");
    CHECK_EQUAL(count(structure, "not nucleic"), 1, "not");
    CHECK_EQUAL(count(structure, "! nucleic"), 1, "not as !");
    CHECK_EQUAL(count(structure, "name P and resi 11"), 1, "and");
    CHECK_EQUAL(count(structure, "name P or metals and resi 10"), 2,
                "and binds tighter than or");
    CHECK_EQUAL(count(structure, "(name P or metals) and resi 10"), 1,
                "parentheses");

    CHECK_EQUAL(count(structure, "byres name N9"), 4, "byres");
    CHECK_EQUAL(count(structure, "bychain name N9"), 7, "bychain");
    CHECK_EQUAL(count(structure, "name N9 around 100"), 6,
                "around leaves itself out");
    CHECK_EQUAL(count(structure, "name N9 expand 100"), 7,
                "expand keeps itself");
    CHECK_EQUAL(count(structure, "all within 100 of name N9"), 7, "within");
    CHECK_EQUAL(count(structure, "all beyond 100 of name N9"), 0, "beyond");
    // The other atoms lie outside the grid built around the one N9 atom.
    CHECK_EQUAL(count(structure, "all within 0.5 of name N9"), 1,
                "atoms far outside the reference's box");
    CHECK_EQUAL(count(structure, "name N9 or name P around 100"), 4,
                "around binds looser than or, as in PyMOL");

    NamedSelections named;
    named["mine"] = Selection("name P").select(structure);
    CHECK_EQUAL(count(structure, "mine and resi 10", named), 1,
                "named selection");
    CHECK(testing::rejects([&] { (void)count(structure, "bogus"); }),
          "an unknown name is rejected when evaluated");
    CHECK(is_selection_word("resi") && !is_selection_word("mine"),
          "language words are told from free names");

    // Two files as two objects; the second has no chain id.
    Structure both = parse_structure(
        testing::read_fixture(fixture_dir + "/small-hairpin-two-models.cif"),
        "hairpin");
    append_structure(
        both, parse_structure(
                  testing::read_fixture(fixture_dir + "/two-way-junction.pdb"),
                  "junction"));
    CHECK_EQUAL(count(both, "all"), 7 + 539, "every object");
    CHECK_EQUAL(count(both, "hairpin"), 7, "an object's name selects it");
    CHECK_EQUAL(count(both, "object junction"), 539, "object keyword");
    CHECK_EQUAL(count(both, "model hairpin+junction"), 546, "a list of them");
    CHECK_EQUAL(count(both, "junction and name P"), 15, "combined");
    CHECK_EQUAL(count(both, "not hairpin"), 539, "negated");
    CHECK_EQUAL(count(both, "/hairpin//X/10/P"), 1, "macro with an object");
    CHECK_EQUAL(count(both, "chain ''"), 539, "the empty chain id");
    CHECK_EQUAL(count(both, "object junction and chain '' and nucleic"), 539,
                "the selection a summary row gives");
    NamedSelections shadow;
    shadow["hairpin"] = Selection("name P").select(both);
    CHECK_EQUAL(count(both, "hairpin", shadow), 17,
                "a named selection is looked up before an object");
    CHECK_EQUAL(count(both, "object nothing"), 0,
                "an absent object selects nothing");

    for (const char* bad :
         {"", "chain", "resi x", "resi 1-", "(all", "all all", "and all", "not",
          "all around", "all within 5 chain X"}) {
        CHECK(testing::rejects([bad] { (void)Selection(bad); }),
              std::string("rejected: '") + bad + "'");
    }
}
