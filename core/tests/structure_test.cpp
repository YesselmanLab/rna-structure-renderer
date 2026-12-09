/**
 * @file structure_test.cpp
 * @brief Parsing PDB and mmCIF, classifying residues and finding bonds.
 */

#include "rna_render/structure.hpp"

#include <algorithm>

#include "check.hpp"

using namespace rna_render;

namespace {

auto has_bond(const Structure& structure, const std::string& first,
              const std::string& second) -> bool {
    return std::any_of(structure.bonds.begin(), structure.bonds.end(),
                       [&](const Bond& bond) {
                           return structure.atoms[bond.first].name == first &&
                                  structure.atoms[bond.second].name == second;
                       });
}

void test_pdb(const std::string& fixture_dir) {
    const Structure structure = parse_structure(
        testing::read_fixture(fixture_dir + "/two-way-junction.pdb"));
    CHECK_EQUAL(structure.atoms.size(), 539U,
                "every ATOM line becomes an atom");
    CHECK_EQUAL(structure.residues.size(), 17U, "residues");
    CHECK_EQUAL(structure.chains.size(), 1U, "one chain");
    const bool all_nucleic =
        std::all_of(structure.residues.begin(), structure.residues.end(),
                    [](const Residue& residue) {
                        return residue.kind == ResidueKind::nucleic;
                    });
    CHECK(all_nucleic, "every residue is a nucleotide");
    CHECK_EQUAL(nucleotide_letter(structure.residues.front()), 'G',
                "first base");
    CHECK_EQUAL(structure.atoms[0].name, std::string("C5'"), "atom name");
    CHECK_EQUAL(int(structure.atoms[0].element), 6,
                "carbon from the element column");
    CHECK(has_bond(structure, "C5'", "C4'"), "sugar bond found");
    CHECK(has_bond(structure, "C4'", "H4'"), "hydrogen bond found");
    CHECK(!has_bond(structure, "C5'", "O4'"),
          "atoms 2.4 A apart are not bonded");
    // A nucleotide with hydrogens has more bonds than atoms (rings); none
    // has more than 1.2 bonds per atom.
    CHECK(structure.bonds.size() > 539 && structure.bonds.size() < 650,
          "bond count");
}

void test_pdb_without_element_column() {
    const Structure structure = parse_structure(
        "ATOM      1  P     G A   1       0.000   0.000   0.000\n"
        "ATOM      2  O1P   G A   1       1.500   0.000   0.000\n"
        "ATOM      3  C1*   G A   1       9.000   0.000   0.000\n"
        "HETATM    4 MG    MG A 101       0.000   5.000   0.000\n"
        "ENDMDL\n"
        "ATOM      5  P     G A   2       0.000   0.000   0.000\n");
    CHECK_EQUAL(structure.atoms.size(), 4U, "atoms after ENDMDL are ignored");
    CHECK_EQUAL(int(structure.atoms[0].element), 15, "P from the atom name");
    CHECK_EQUAL(structure.atoms[1].name, std::string("OP1"), "O1P becomes OP1");
    CHECK_EQUAL(structure.atoms[2].name, std::string("C1'"), "C1* becomes C1'");
    CHECK_EQUAL(int(structure.atoms[3].element), 12, "lone MG is magnesium");
    CHECK(structure.residues[1].kind == ResidueKind::other, "ion is 'other'");
    CHECK_EQUAL(structure.bonds.size(), 1U,
                "only P-OP1; the ion is not bonded");
}

void test_mmcif(const std::string& fixture_dir) {
    const Structure structure = parse_structure(
        testing::read_fixture(fixture_dir + "/small-hairpin-two-models.cif"));
    CHECK_EQUAL(structure.atoms.size(), 7U,
                "alternate B and model 2 are skipped");
    CHECK_EQUAL(structure.residues.size(), 3U, "residues");
    CHECK_EQUAL(structure.chains[0].id, std::string("X"), "author chain id");
    CHECK_EQUAL(structure.residues[0].number, 10, "author residue number");
    CHECK_EQUAL(structure.atoms[1].name, std::string("O5'"),
                "quoted atom name");
    CHECK_EQUAL(structure.atoms[2].position.x, 3.0F, "first alternate kept");
    CHECK(structure.residues[0].kind == ResidueKind::nucleic, "nucleotide");
    CHECK_EQUAL(find_atom(structure, structure.residues[1], "C1'"), 5,
                "find_atom");
    CHECK_EQUAL(find_atom(structure, structure.residues[1], "N9"), -1,
                "absent atom");
}

}  // namespace

void run_tests(const std::string& fixture_dir) {
    test_pdb(fixture_dir);
    test_pdb_without_element_column();
    test_mmcif(fixture_dir);
    CHECK(testing::rejects([] { (void)parse_structure("REMARK nothing\n"); }),
          "a file with no atoms is an error");
    CHECK_EQUAL(int(element_from_symbol("mg")), 12, "symbols ignore case");
    CHECK_EQUAL(van_der_waals_radius(0), 1.8F, "unknown element radius");
}
