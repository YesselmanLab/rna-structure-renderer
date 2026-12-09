/**
 * @file structure_test.cpp
 * @brief Parsing PDB and mmCIF, classifying residues, finding bonds, and
 *        holding several files as objects.
 */

#include "rna_render/structure.hpp"

#include <algorithm>
#include <cmath>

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

void test_objects(const std::string& fixture_dir) {
    const std::string text =
        testing::read_fixture(fixture_dir + "/two-way-junction.pdb");
    Structure structure = parse_structure(text, "first");
    const int atom_count = static_cast<int>(structure.atoms.size());
    const std::size_t bond_count = structure.bonds.size();
    append_structure(structure, parse_structure(text, "second"));
    CHECK_EQUAL(structure.objects.size(), 2U, "one object per file");
    CHECK_EQUAL(find_object(structure, "second"), 1, "find_object");
    CHECK_EQUAL(find_object(structure, "third"), -1, "an absent object");
    CHECK_EQUAL(structure.objects[1].first_atom, atom_count,
                "the second object's atoms follow the first's");
    const Residue& residue =
        structure.residues[structure.atoms[atom_count].residue_index];
    CHECK_EQUAL(structure.chains[residue.chain_index].object_index, 1,
                "a chain knows its object");
    CHECK_EQUAL(residue.first_atom, atom_count, "residue atoms are offset");
    CHECK_EQUAL(structure.bonds.size(), 2 * bond_count, "bonds are kept");
    CHECK(std::all_of(structure.bonds.begin(), structure.bonds.end(),
                      [atom_count](const Bond& bond) {
                          return (bond.first < atom_count) ==
                                 (bond.second < atom_count);
                      }),
          "no bond joins two objects");
    const AtomRange chain = chain_atoms(structure, 0);
    CHECK(chain.first == 0 && chain.end == atom_count,
          "a chain's atoms stop at its object");

    const Vec3 first_before = structure.atoms[0].position;
    const Vec3 second_before = structure.atoms[atom_count].position;
    structure.objects[1].placement.translation = {10.0F, 0.0F, 0.0F};
    structure.objects[1].placement.rotation =
        rotation_about({0, 0, 1}, 3.14159265F / 2.0F);
    show_frame(structure, 0);
    const Vec3 moved = structure.atoms[atom_count].position;
    // A quarter turn about z sends (x, y) to (-y, x).
    CHECK(std::fabs(moved.x - (10.0F - second_before.y)) < 1e-3F &&
              std::fabs(moved.y - second_before.x) < 1e-3F,
          "a placement turns, then shifts, its object");
    CHECK_EQUAL(structure.atoms[0].position.x, first_before.x,
                "and leaves the others where they were");

    append_frames(structure, 1, parse_structure(text));
    CHECK_EQUAL(frame_count(structure), 2, "frames belong to one object");
    CHECK_EQUAL(structure.objects[0].frames.size(), 1U, "the other has one");
    show_frame(structure, 1);  // the first object holds its only frame
    CHECK(testing::rejects([&] { show_frame(structure, 2); }),
          "a frame no object has");

    std::vector<char> is_removed(structure.atoms.size(), 0);
    std::fill_n(is_removed.begin(), atom_count, 1);
    remove_atoms(structure, is_removed);
    CHECK_EQUAL(structure.objects.size(), 1U, "an emptied object is dropped");
    CHECK_EQUAL(structure.objects[0].name, std::string("second"),
                "the other object stays");
    CHECK(structure.objects[0].first_atom == 0 &&
              structure.chains[0].object_index == 0,
          "indices are renumbered");
    CHECK_EQUAL(structure.bonds.size(), bond_count, "its bonds stay");
}

}  // namespace

void run_tests(const std::string& fixture_dir) {
    test_pdb(fixture_dir);
    test_pdb_without_element_column();
    test_mmcif(fixture_dir);
    test_objects(fixture_dir);
    CHECK(testing::rejects([] { (void)parse_structure("REMARK nothing\n"); }),
          "a file with no atoms is an error");
    CHECK_EQUAL(int(element_from_symbol("mg")), 12, "symbols ignore case");
    CHECK_EQUAL(van_der_waals_radius(0), 1.8F, "unknown element radius");
}
