/**
 * @file viewer_report.cpp
 * @brief Viewer: descriptions of what is loaded and what is under the
 *        pointer, as text and JSON for lists, menus and tooltips.
 */

#include <algorithm>
#include <array>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "json.hpp"
#include "rna_render/viewer.hpp"

namespace rna_render {

namespace {

using json_detail::quoted;

// Distinct ligand and ion names listed for one summary row.
constexpr std::size_t max_listed_residue_names = 12;

/** The name of a residue kind, which is also the word that selects it. */
auto kind_name(ResidueKind kind) -> std::string_view {
    switch (kind) {
        case ResidueKind::nucleic:
            return "nucleic";
        case ResidueKind::protein:
            return "protein";
        case ResidueKind::water:
            return "water";
        case ResidueKind::other:
            return "other";
    }
    return "other";
}

/** Returns the one-letter code of an amino acid; 'X' when it has none. */
auto amino_acid_letter(std::string_view residue_name) -> char {
    constexpr std::array<std::pair<std::string_view, char>, 20> letters = {{
        {"ALA", 'A'}, {"ARG", 'R'}, {"ASN", 'N'}, {"ASP", 'D'}, {"CYS", 'C'},
        {"GLN", 'Q'}, {"GLU", 'E'}, {"GLY", 'G'}, {"HIS", 'H'}, {"ILE", 'I'},
        {"LEU", 'L'}, {"LYS", 'K'}, {"MET", 'M'}, {"PHE", 'F'}, {"PRO", 'P'},
        {"SER", 'S'}, {"THR", 'T'}, {"TRP", 'W'}, {"TYR", 'Y'}, {"VAL", 'V'},
    }};
    for (const auto& [name, letter] : letters) {
        if (name == residue_name) return letter;
    }
    return 'X';
}

/** Writes a coordinate with the three decimals a PDB file has. */
auto number_text(float value) -> std::string {
    std::array<char, 32> text{};
    std::snprintf(text.data(), text.size(), "%.3f", static_cast<double>(value));
    return text.data();
}

/** One row of a summary: the residues of one kind in one chain. */
struct ChainRow {
    std::string chain;
    ResidueKind kind = ResidueKind::other;
    int residue_count = 0;
    int atom_count = 0;
    int hidden_atom_count = 0;
    std::string sequence;                    ///< polymers only
    std::vector<std::string> residue_names;  ///< ligands and ions only
};

/** Returns the row of a chain and kind, adding it when it is new. */
auto row_for(std::vector<ChainRow>& rows, const std::string& chain,
             ResidueKind kind) -> ChainRow& {
    for (ChainRow& row : rows) {
        if (row.chain == chain && row.kind == kind) return row;
    }
    ChainRow& row = rows.emplace_back();
    row.chain = chain;
    row.kind = kind;
    return row;
}

/** Counts a residue into its row; @p hidden is empty when nothing is. */
void add_residue(ChainRow& row, const Residue& residue,
                 const AtomMask& hidden) {
    ++row.residue_count;
    row.atom_count += residue.atom_count;
    if (!hidden.empty()) {
        const auto first = hidden.begin() + residue.first_atom;
        row.hidden_atom_count += static_cast<int>(
            std::count_if(first, first + residue.atom_count,
                          [](char flag) { return flag != 0; }));
    }
    if (residue.kind == ResidueKind::nucleic) {
        row.sequence += nucleotide_letter(residue);
    } else if (residue.kind == ResidueKind::protein) {
        row.sequence += amino_acid_letter(residue.name);
    } else if (residue.kind == ResidueKind::other) {
        const bool is_listed =
            std::find(row.residue_names.begin(), row.residue_names.end(),
                      residue.name) != row.residue_names.end();
        const bool has_room =
            row.residue_names.size() < max_listed_residue_names;
        if (!is_listed && has_room) row.residue_names.push_back(residue.name);
    }
}

/** Returns the rows of every object, in the order of the file. */
auto rows_by_object(const Structure& structure, const AtomMask& hidden)
    -> std::vector<std::vector<ChainRow>> {
    std::vector<std::vector<ChainRow>> rows(structure.objects.size());
    for (const Residue& residue : structure.residues) {
        const Chain& chain = structure.chains[residue.chain_index];
        add_residue(row_for(rows[chain.object_index], chain.id, residue.kind),
                    residue, hidden);
    }
    return rows;
}

/** Writes one entry of an object's "chains". */
auto row_json(const std::string& object_name, const ChainRow& row)
    -> std::string {
    const std::string kind(kind_name(row.kind));
    // '' is how a selection names the empty chain id of some PDB files.
    const std::string select = "object " + object_name + " and chain " +
                               (row.chain.empty() ? "''" : row.chain) +
                               " and " + kind;
    std::string names;
    for (const std::string& name : row.residue_names) {
        names += (names.empty() ? "" : ", ") + quoted(name);
    }
    return "{\"chain\": " + quoted(row.chain) + ", \"kind\": " + quoted(kind) +
           ", \"residues\": " + std::to_string(row.residue_count) +
           ", \"atoms\": " + std::to_string(row.atom_count) +
           ", \"hidden_atoms\": " + std::to_string(row.hidden_atom_count) +
           ", \"sequence\": " + quoted(row.sequence) +
           ", \"residue_names\": [" + names +
           "], \"select\": " + quoted(select) + "}";
}

/** Writes one entry of "objects". */
auto object_json(const Object& object, const std::vector<ChainRow>& rows)
    -> std::string {
    std::string chains;
    int hidden_atom_count = 0;
    for (const ChainRow& row : rows) {
        chains += (chains.empty() ? "" : ", ") + row_json(object.name, row);
        hidden_atom_count += row.hidden_atom_count;
    }
    return "{\"name\": " + quoted(object.name) +
           ", \"atoms\": " + std::to_string(object.atom_count) +
           ", \"hidden_atoms\": " + std::to_string(hidden_atom_count) +
           ", \"frames\": " + std::to_string(object.frames.size()) +
           ", \"select\": " + quoted("object " + object.name) +
           ", \"chains\": [" + chains + "]}";
}

}  // namespace

auto Viewer::summary_json() const -> std::string {
    const std::vector<std::vector<ChainRow>> rows =
        rows_by_object(structure_, display_.hidden);
    std::string objects;
    for (std::size_t i = 0; i < structure_.objects.size(); ++i) {
        objects += (objects.empty() ? "" : ", ") +
                   object_json(structure_.objects[i], rows[i]);
    }
    std::string selections;
    for (const auto& [name, mask] : named_) {
        selections += (selections.empty() ? "" : ", ") + quoted(name) + ": " +
                      std::to_string(count_selected(mask));
    }
    return "{\"atoms\": " + std::to_string(structure_.atoms.size()) +
           ", \"frame\": " + std::to_string(frame_) +
           ", \"frame_count\": " + std::to_string(frame_count()) +
           ", \"selections\": {" + selections + "}, \"objects\": [" + objects +
           "]}";
}

namespace {

/**
 * Returns an atom by its index.
 *
 * @throws std::invalid_argument if there is no such atom.
 */
auto atom_at(const Structure& structure, int atom_index) -> const Atom& {
    const auto count = static_cast<int>(structure.atoms.size());
    if (atom_index < 0 || atom_index >= count) {
        throw std::invalid_argument("there is no atom " +
                                    std::to_string(atom_index) + ": " +
                                    std::to_string(count) + " are loaded");
    }
    return structure.atoms[static_cast<std::size_t>(atom_index)];
}

}  // namespace

auto Viewer::atom_label(int atom_index) const -> std::string {
    const Atom& atom = atom_at(structure_, atom_index);
    const Residue& residue = structure_.residues[atom.residue_index];
    const Chain& chain = structure_.chains[residue.chain_index];
    return structure_.objects[chain.object_index].name + "/" + chain.id + "/" +
           residue.name + "`" + std::to_string(residue.number) + "/" +
           atom.name;
}

auto Viewer::atom_json(int atom_index) const -> std::string {
    const Atom& atom = atom_at(structure_, atom_index);
    const Residue& residue = structure_.residues[atom.residue_index];
    const Chain& chain = structure_.chains[residue.chain_index];
    const Vec3 at = atom.position;
    return "{\"kind\": \"atom\", \"atom\": " + std::to_string(atom_index) +
           ", \"label\": " + quoted(atom_label(atom_index)) + ", \"object\": " +
           quoted(structure_.objects[chain.object_index].name) +
           ", \"chain\": " + quoted(chain.id) +
           ", \"residue_name\": " + quoted(residue.name) +
           ", \"residue_number\": " + std::to_string(residue.number) +
           ", \"residue_index\": " + std::to_string(atom.residue_index) +
           ", \"atom_name\": " + quoted(atom.name) +
           ", \"element\": " + quoted(element_symbol(atom.element)) +
           ", \"position\": [" + number_text(at.x) + ", " + number_text(at.y) +
           ", " + number_text(at.z) + "]}";
}

auto Viewer::pick_json(int column, int row) -> std::string {
    const int id = pick_id(column, row);
    if (id >= 0) return atom_json(id);
    const auto shape = static_cast<std::size_t>(-2 - id);
    const bool is_tagged_shape = id <= -2 && shape < shape_tags_.size();
    if (!is_tagged_shape) return "{\"kind\": \"none\"}";
    const auto& [group, tag] = shape_tags_[shape];
    return "{\"kind\": \"shape\", \"group\": " + quoted(group) +
           ", \"tag\": " + std::to_string(tag) + "}";
}

}  // namespace rna_render
