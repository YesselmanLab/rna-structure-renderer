/**
 * @file structure.cpp
 * @brief PDB and mmCIF parsing, residue classification and bond finding.
 */

#include "rna_render/structure.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <utility>

#include "atom_grid.hpp"

namespace rna_render {

namespace {

/*===========================================================================
 *  Elements
 *==========================================================================*/

/**
 * One row of the element table. A covalent radius of 0 marks a metal ion,
 * which is never bonded by distance (its contacts are coordination, and
 * drawing them as sticks would be wrong).
 */
struct ElementInfo {
    std::uint8_t number;
    std::string_view symbol;
    float van_der_waals;  // angstroms, Bondi 1964 where available
    float covalent;       // angstroms, Cordero 2008
};

constexpr std::array<ElementInfo, 28> element_table = {{
    {1, "H", 1.10F, 0.31F},   {6, "C", 1.70F, 0.76F},   {7, "N", 1.55F, 0.71F},
    {8, "O", 1.52F, 0.66F},   {9, "F", 1.47F, 0.57F},   {11, "NA", 2.27F, 0.0F},
    {12, "MG", 1.73F, 0.0F},  {15, "P", 1.80F, 1.07F},  {16, "S", 1.80F, 1.05F},
    {17, "CL", 1.75F, 1.02F}, {19, "K", 2.75F, 0.0F},   {20, "CA", 2.31F, 0.0F},
    {25, "MN", 2.00F, 0.0F},  {26, "FE", 2.00F, 0.0F},  {27, "CO", 2.00F, 0.0F},
    {28, "NI", 1.63F, 0.0F},  {29, "CU", 1.40F, 0.0F},  {30, "ZN", 1.39F, 0.0F},
    {34, "SE", 1.90F, 1.20F}, {35, "BR", 1.85F, 1.20F}, {38, "SR", 2.49F, 0.0F},
    {48, "CD", 1.58F, 0.0F},  {53, "I", 1.98F, 1.39F},  {55, "CS", 3.43F, 0.0F},
    {56, "BA", 2.68F, 0.0F},  {76, "OS", 2.00F, 0.0F},  {77, "IR", 2.00F, 0.0F},
    {78, "PT", 1.75F, 0.0F},
}};

constexpr float default_van_der_waals = 1.8F;

auto find_element(std::uint8_t element) -> const ElementInfo* {
    for (const ElementInfo& info : element_table) {
        if (info.number == element) return &info;
    }
    return nullptr;
}

/*===========================================================================
 *  Text helpers
 *==========================================================================*/

auto trimmed(std::string_view text) -> std::string_view {
    const auto is_space = [](char c) {
        return c == ' ' || c == '\t' || c == '\r';
    };
    while (!text.empty() && is_space(text.front())) text.remove_prefix(1);
    while (!text.empty() && is_space(text.back())) text.remove_suffix(1);
    return text;
}

auto starts_with(std::string_view text, std::string_view prefix) -> bool {
    return text.substr(0, prefix.size()) == prefix;
}

/** Returns columns [first, first + count) of a fixed-width line, trimmed. */
auto columns(std::string_view line, std::size_t first, std::size_t count)
    -> std::string_view {
    if (first >= line.size()) return {};
    return trimmed(line.substr(first, count));
}

auto to_float(std::string_view text) -> float {
    // std::from_chars for float is missing from some standard libraries.
    std::array<char, 32> buffer{};
    const std::size_t size = std::min(text.size(), buffer.size() - 1);
    std::copy_n(text.begin(), size, buffer.begin());
    const float value = std::strtof(buffer.data(), nullptr);
    // A million angstroms is a thousand times the largest structure.
    constexpr float farthest = 1e6F;
    if (!(std::abs(value) <= farthest)) {
        throw std::invalid_argument("structure: '" + std::string(text) +
                                    "' is not a coordinate");
    }
    return value;
}

auto to_int(std::string_view text) -> int {
    int value = 0;
    std::from_chars(text.data(), text.data() + text.size(), value);
    return value;
}

/** Calls @p handle_line with each line of @p text until it returns false. */
template <class Handler>
void for_each_line(std::string_view text, Handler handle_line) {
    std::size_t start = 0;
    while (start < text.size()) {
        std::size_t end = text.find('\n', start);
        if (end == std::string_view::npos) end = text.size();
        if (!handle_line(text.substr(start, end - start))) return;
        start = end + 1;
    }
}

/*===========================================================================
 *  Building a structure from atom records
 *==========================================================================*/

/** The fields both file formats supply for one atom. */
struct AtomRecord {
    std::string_view name;
    std::string_view residue_name;
    std::string_view chain_id;
    std::string_view element_symbol;
    int residue_number = 0;
    char insertion_code = ' ';
    Vec3 position;
};

/** Old files write C1* and O1P; everything downstream expects C1' and OP1. */
auto modern_atom_name(std::string_view name) -> std::string {
    std::string modern(name);
    std::replace(modern.begin(), modern.end(), '*', '\'');
    if (modern == "O1P") return "OP1";
    if (modern == "O2P") return "OP2";
    if (modern == "O3P") return "OP3";
    return modern;
}

/** Falls back to the atom name when a file leaves the element column empty. */
auto element_of(const AtomRecord& record) -> std::uint8_t {
    if (!record.element_symbol.empty()) {
        return element_from_symbol(record.element_symbol);
    }
    const bool is_lone_ion = record.name == record.residue_name;
    if (is_lone_ion) return element_from_symbol(record.name);
    for (const char c : record.name) {
        if (std::isalpha(static_cast<unsigned char>(c)) != 0) {
            return element_from_symbol(std::string_view(&c, 1));
        }
    }
    return 0;
}

auto has_atom(const Structure& structure, const Residue& residue,
              std::string_view name) -> bool {
    return find_atom(structure, residue, name) >= 0;
}

auto classify(const Structure& structure, const Residue& residue)
    -> ResidueKind {
    if (has_atom(structure, residue, "C1'")) return ResidueKind::nucleic;
    if (has_atom(structure, residue, "CA") &&
        has_atom(structure, residue, "N") &&
        has_atom(structure, residue, "C")) {
        return ResidueKind::protein;
    }
    if (residue.name == "HOH" || residue.name == "WAT" ||
        residue.name == "DOD") {
        return ResidueKind::water;
    }
    return ResidueKind::other;
}

/** Appends atoms, opening a new residue or chain whenever the ids change. */
class StructureBuilder {
public:
    void add(const AtomRecord& record) {
        if (starts_new_residue(record)) open_residue(record);
        Residue& residue = structure_.residues.back();
        std::string name = modern_atom_name(record.name);
        // A repeated name is a second alternate location; keep the first.
        if (has_atom(structure_, residue, name)) return;
        structure_.atoms.push_back(
            {record.position, std::move(name), element_of(record),
             static_cast<int>(structure_.residues.size()) - 1});
        ++residue.atom_count;
    }

    [[nodiscard]] auto is_empty() const -> bool {
        return structure_.atoms.empty();
    }

    [[nodiscard]] auto finish() -> Structure {
        for (Residue& residue : structure_.residues) {
            residue.kind = classify(structure_, residue);
        }
        return std::move(structure_);
    }

private:
    [[nodiscard]] auto starts_new_residue(const AtomRecord& record) const
        -> bool {
        if (structure_.residues.empty()) return true;
        const Residue& last = structure_.residues.back();
        return last.number != record.residue_number ||
               last.insertion_code != record.insertion_code ||
               last.name != record.residue_name ||
               structure_.chains[last.chain_index].id != record.chain_id;
    }

    void open_residue(const AtomRecord& record) {
        if (structure_.chains.empty() ||
            structure_.chains.back().id != record.chain_id) {
            structure_.chains.push_back({std::string(record.chain_id)});
        }
        Residue residue;
        residue.name = std::string(record.residue_name);
        residue.number = record.residue_number;
        residue.insertion_code = record.insertion_code;
        residue.chain_index = static_cast<int>(structure_.chains.size()) - 1;
        residue.first_atom = static_cast<int>(structure_.atoms.size());
        structure_.residues.push_back(std::move(residue));
    }

    Structure structure_;
};

/**
 * Collects the models of a file. The first becomes the structure; every
 * model with the same number of atoms becomes one of its frames.
 */
class ModelsBuilder {
public:
    void add(const AtomRecord& record) { models_.back().add(record); }

    /** Later atoms belong to the next model. */
    void end_model() {
        if (!models_.back().is_empty()) models_.emplace_back();
    }

    [[nodiscard]] auto finish() -> Structure {
        if (models_.front().is_empty()) {
            throw std::invalid_argument(
                "no atoms found: expected PDB ATOM/HETATM lines or an mmCIF "
                "_atom_site table");
        }
        Structure structure = models_.front().finish();
        Object object;
        object.atom_count = static_cast<int>(structure.atoms.size());
        object.frames.push_back(positions_of(structure));
        for (std::size_t i = 1; i < models_.size(); ++i) {
            if (models_[i].is_empty()) continue;
            const Structure model = models_[i].finish();
            if (model.atoms.size() == structure.atoms.size()) {
                object.frames.push_back(positions_of(model));
            } else {
                ++object.skipped_model_count;
            }
        }
        structure.objects.push_back(std::move(object));
        return structure;
    }

private:
    static auto positions_of(const Structure& structure) -> std::vector<Vec3> {
        std::vector<Vec3> positions;
        positions.reserve(structure.atoms.size());
        for (const Atom& atom : structure.atoms) {
            positions.push_back(atom.position);
        }
        return positions;
    }

    std::vector<StructureBuilder> models_ = std::vector<StructureBuilder>(1);
};

/*===========================================================================
 *  PDB
 *==========================================================================*/

auto parse_pdb(std::string_view text) -> Structure {
    ModelsBuilder builder;
    for_each_line(text, [&builder](std::string_view line) {
        if (starts_with(line, "ENDMDL")) builder.end_model();
        if (!starts_with(line, "ATOM") && !starts_with(line, "HETATM")) {
            return true;
        }
        AtomRecord record;
        record.name = columns(line, 12, 4);
        record.residue_name = columns(line, 17, 3);
        record.chain_id = columns(line, 21, 1);
        record.residue_number = to_int(columns(line, 22, 4));
        record.insertion_code = line.size() > 26 ? line[26] : ' ';
        record.position = {to_float(columns(line, 30, 8)),
                           to_float(columns(line, 38, 8)),
                           to_float(columns(line, 46, 8))};
        record.element_symbol = columns(line, 76, 2);
        builder.add(record);
        return true;
    });
    return builder.finish();
}

/*===========================================================================
 *  mmCIF
 *==========================================================================*/

/** Splits one mmCIF table row into values, honoring quoted values. */
void split_cif_row(std::string_view line,
                   std::vector<std::string_view>& values) {
    values.clear();
    std::size_t i = 0;
    while (i < line.size()) {
        if (std::isspace(static_cast<unsigned char>(line[i])) != 0) {
            ++i;
            continue;
        }
        const bool is_quoted = line[i] == '\'' || line[i] == '"';
        const char closer = line[i];
        std::size_t end = is_quoted ? i + 1 : i;
        if (is_quoted) {
            // A quote only closes the value when whitespace follows it, so
            // an atom name such as "O5'" survives.
            while (end < line.size() &&
                   !(line[end] == closer &&
                     (end + 1 == line.size() ||
                      std::isspace(static_cast<unsigned char>(line[end + 1])) !=
                          0))) {
                ++end;
            }
            values.push_back(line.substr(i + 1, end - i - 1));
            i = end + 1;
            continue;
        }
        while (end < line.size() &&
               std::isspace(static_cast<unsigned char>(line[end])) == 0) {
            ++end;
        }
        values.push_back(line.substr(i, end - i));
        i = end;
    }
}

/** Where each field the renderer reads sits in an _atom_site row. */
struct AtomSiteColumns {
    int count = 0;
    int name = -1, residue_name = -1, element = -1, model = -1;
    int author_chain = -1, label_chain = -1;
    int author_number = -1, label_number = -1, insertion_code = -1;
    int x = -1, y = -1, z = -1;

    void add(std::string_view column_name) {
        const int index = count++;
        if (column_name == "label_atom_id") name = index;
        if (column_name == "label_comp_id") residue_name = index;
        if (column_name == "type_symbol") element = index;
        if (column_name == "pdbx_PDB_model_num") model = index;
        if (column_name == "auth_asym_id") author_chain = index;
        if (column_name == "label_asym_id") label_chain = index;
        if (column_name == "auth_seq_id") author_number = index;
        if (column_name == "label_seq_id") label_number = index;
        if (column_name == "pdbx_PDB_ins_code") insertion_code = index;
        if (column_name == "Cartn_x") x = index;
        if (column_name == "Cartn_y") y = index;
        if (column_name == "Cartn_z") z = index;
    }

    [[nodiscard]] auto is_usable() const -> bool {
        return name >= 0 && residue_name >= 0 && x >= 0 && y >= 0 && z >= 0;
    }
};

auto is_cif_placeholder(std::string_view value) -> bool {
    return value == "." || value == "?";
}

auto atom_record_from_cif(const std::vector<std::string_view>& values,
                          const AtomSiteColumns& columns) -> AtomRecord {
    const auto value_at = [&values](int index) {
        const bool is_present =
            index >= 0 && !is_cif_placeholder(values[index]);
        return is_present ? values[index] : std::string_view{};
    };
    // Author ids are the ones papers and PDB files use; label ids are the
    // fallback for files that carry no author ids.
    const int chain =
        columns.author_chain >= 0 ? columns.author_chain : columns.label_chain;
    const int number = columns.author_number >= 0 ? columns.author_number
                                                  : columns.label_number;
    AtomRecord record;
    record.name = value_at(columns.name);
    record.residue_name = value_at(columns.residue_name);
    record.chain_id = value_at(chain);
    record.element_symbol = value_at(columns.element);
    record.residue_number = to_int(value_at(number));
    const std::string_view insertion = value_at(columns.insertion_code);
    record.insertion_code = insertion.empty() ? ' ' : insertion.front();
    record.position = {to_float(values[columns.x]), to_float(values[columns.y]),
                       to_float(values[columns.z])};
    return record;
}

auto parse_mmcif(std::string_view text) -> Structure {
    ModelsBuilder builder;
    AtomSiteColumns columns;
    std::vector<std::string_view> values;
    std::string_view model;
    for_each_line(text, [&](std::string_view raw_line) {
        const std::string_view line = trimmed(raw_line);
        if (starts_with(line, "_atom_site.")) {
            columns.add(line.substr(std::string_view("_atom_site.").size()));
            return true;
        }
        if (columns.count == 0) return true;  // table not reached yet
        const bool is_table_end = line.empty() || line.front() == '#' ||
                                  line.front() == '_' ||
                                  starts_with(line, "loop_");
        if (is_table_end) return false;
        split_cif_row(line, values);
        if (!columns.is_usable() ||
            static_cast<int>(values.size()) != columns.count) {
            throw std::invalid_argument(
                "malformed mmCIF _atom_site table near: " + std::string(line));
        }
        const bool starts_next_model =
            columns.model >= 0 && values[columns.model] != model;
        if (starts_next_model) {
            builder.end_model();
            model = values[columns.model];
        }
        builder.add(atom_record_from_cif(values, columns));
        return true;
    });
    return builder.finish();
}

/*===========================================================================
 *  Bonds
 *==========================================================================*/

// Two atoms are bonded when closer than the sum of their covalent radii
// plus this slack (the tolerance Jmol and OpenBabel use).
constexpr float bond_tolerance = 0.45F;
// Closer than this is a duplicated atom, not a bond.
constexpr float min_bond_length = 0.4F;
// Longest bond the element table allows (I-I: 2 x 1.39 + tolerance).
constexpr float max_bond_length = 3.3F;

auto all_atoms(std::size_t count) -> std::vector<int> {
    std::vector<int> indices(count);
    std::iota(indices.begin(), indices.end(), 0);
    return indices;
}

auto covalent_radius(std::uint8_t element) -> float {
    const ElementInfo* info = find_element(element);
    return info != nullptr ? info->covalent : 0.0F;
}

void find_bonds(Structure& structure) {
    const std::vector<Atom>& atoms = structure.atoms;
    const AtomGrid grid(atoms, all_atoms(atoms.size()), max_bond_length);
    for (int first = 0; first < static_cast<int>(atoms.size()); ++first) {
        const float first_radius = covalent_radius(atoms[first].element);
        if (first_radius == 0.0F) continue;
        grid.for_each_near(atoms[first].position, [&](int second) {
            const float second_radius = covalent_radius(atoms[second].element);
            if (second <= first || second_radius == 0.0F) return;
            const float reach = first_radius + second_radius + bond_tolerance;
            const Vec3 offset = atoms[second].position - atoms[first].position;
            const float distance_squared = dot(offset, offset);
            if (distance_squared < reach * reach &&
                distance_squared > min_bond_length * min_bond_length) {
                structure.bonds.push_back({first, second});
            }
        });
    }
}

/**
 * Removes the frame coordinates of deleted atoms and gives every object
 * its new atom range. Runs before the atoms themselves are compacted.
 */
void drop_frame_positions(Structure& structure,
                          const std::vector<char>& is_removed) {
    int next_first_atom = 0;
    for (Object& object : structure.objects) {
        for (std::vector<Vec3>& frame : object.frames) {
            erase_flagged(frame, &is_removed[object.first_atom]);
        }
        object.first_atom = next_first_atom;
        object.atom_count = static_cast<int>(object.frames.front().size());
        next_first_atom += object.atom_count;
    }
}

/** Returns each entry's index once the flagged ones are erased. */
auto indices_after_erasing(const std::vector<char>& is_dropped)
    -> std::vector<int> {
    std::vector<int> new_index(is_dropped.size());
    int kept = 0;
    for (std::size_t i = 0; i < is_dropped.size(); ++i) {
        new_index[i] = kept;
        kept += is_dropped[i] == 0 ? 1 : 0;
    }
    return new_index;
}

/** Deletes chains with no residues and objects with no atoms. */
void drop_empty_chains_and_objects(Structure& structure) {
    std::vector<char> is_empty_chain(structure.chains.size(), 1);
    for (const Residue& residue : structure.residues) {
        is_empty_chain[residue.chain_index] = 0;
    }
    std::vector<char> is_empty_object(structure.objects.size());
    for (std::size_t i = 0; i < structure.objects.size(); ++i) {
        is_empty_object[i] = structure.objects[i].atom_count == 0 ? 1 : 0;
    }
    const std::vector<int> new_chain = indices_after_erasing(is_empty_chain);
    const std::vector<int> new_object = indices_after_erasing(is_empty_object);
    for (Residue& residue : structure.residues) {
        residue.chain_index = new_chain[residue.chain_index];
    }
    for (Chain& chain : structure.chains) {
        chain.object_index = new_object[chain.object_index];
    }
    erase_flagged(structure.chains, is_empty_chain.data());
    erase_flagged(structure.objects, is_empty_object.data());
}

}  // namespace

/*===========================================================================
 *  Public functions
 *==========================================================================*/

auto parse_structure(std::string_view text, std::string_view name)
    -> Structure {
    const bool is_mmcif = text.find("_atom_site.") != std::string_view::npos;
    Structure structure = is_mmcif ? parse_mmcif(text) : parse_pdb(text);
    structure.objects.front().name = std::string(name);
    find_bonds(structure);
    return structure;
}

void append_structure(Structure& structure, Structure more) {
    const int atom_offset = static_cast<int>(structure.atoms.size());
    const int residue_offset = static_cast<int>(structure.residues.size());
    const int chain_offset = static_cast<int>(structure.chains.size());
    const int object_offset = static_cast<int>(structure.objects.size());
    const bool has_values =
        !structure.residue_values.empty() || !more.residue_values.empty();
    if (has_values) {
        // Residues without a value get "no data".
        const float no_data = std::numeric_limits<float>::quiet_NaN();
        structure.residue_values.resize(structure.residues.size(), no_data);
        more.residue_values.resize(more.residues.size(), no_data);
        structure.residue_values.insert(structure.residue_values.end(),
                                        more.residue_values.begin(),
                                        more.residue_values.end());
    }
    for (Atom& atom : more.atoms) {
        atom.residue_index += residue_offset;
        structure.atoms.push_back(std::move(atom));
    }
    for (Residue& residue : more.residues) {
        residue.chain_index += chain_offset;
        residue.first_atom += atom_offset;
        structure.residues.push_back(std::move(residue));
    }
    for (Chain& chain : more.chains) {
        chain.object_index += object_offset;
        structure.chains.push_back(std::move(chain));
    }
    for (Object& object : more.objects) {
        object.first_atom += atom_offset;
        structure.objects.push_back(std::move(object));
    }
    for (const Bond& bond : more.bonds) {
        structure.bonds.push_back(
            {bond.first + atom_offset, bond.second + atom_offset});
    }
}

auto find_object(const Structure& structure, std::string_view name) -> int {
    for (std::size_t i = 0; i < structure.objects.size(); ++i) {
        if (structure.objects[i].name == name) return static_cast<int>(i);
    }
    return -1;
}

auto chain_atoms(const Structure& structure, int residue_index) -> AtomRange {
    const std::vector<Residue>& residues = structure.residues;
    const int chain = residues[residue_index].chain_index;
    // A chain's residues, and so its atoms, follow one another.
    int first = residue_index;
    while (first > 0 && residues[first - 1].chain_index == chain) --first;
    int last = residue_index;
    const int residue_count = static_cast<int>(residues.size());
    while (last + 1 < residue_count &&
           residues[last + 1].chain_index == chain) {
        ++last;
    }
    return {residues[first].first_atom,
            residues[last].first_atom + residues[last].atom_count};
}

auto frame_count(const Structure& structure) -> int {
    std::size_t count = 0;
    for (const Object& object : structure.objects) {
        count = std::max(count, object.frames.size());
    }
    return static_cast<int>(count);
}

void show_frame(Structure& structure, int frame) {
    if (frame < 0 || frame >= frame_count(structure)) {
        throw std::invalid_argument(
            "frame " + std::to_string(frame) + " does not exist: there are " +
            std::to_string(frame_count(structure)) + " (numbered from 0)");
    }
    for (const Object& object : structure.objects) {
        const std::size_t shown =
            std::min(static_cast<std::size_t>(frame), object.frames.size() - 1);
        const std::vector<Vec3>& file_positions = object.frames[shown];
        const Placement& placement = object.placement;
        for (int i = 0; i < object.atom_count; ++i) {
            structure.atoms[object.first_atom + i].position =
                placement.rotation * file_positions[i] + placement.translation;
        }
    }
}

void append_frames(Structure& structure, int object_index,
                   const Structure& more) {
    Object& object =
        structure.objects.at(static_cast<std::size_t>(object_index));
    if (static_cast<int>(more.atoms.size()) != object.atom_count) {
        throw std::invalid_argument("cannot add frames: they have " +
                                    std::to_string(more.atoms.size()) +
                                    " atoms but '" + object.name + "' has " +
                                    std::to_string(object.atom_count));
    }
    for (const Object& other : more.objects) {
        object.frames.insert(object.frames.end(), other.frames.begin(),
                             other.frames.end());
    }
}

void remove_atoms(Structure& structure, const std::vector<char>& is_removed) {
    drop_frame_positions(structure, is_removed);
    // New index of every atom that stays; -1 for one that goes.
    std::vector<int> new_index(structure.atoms.size(), -1);
    int kept = 0;
    for (std::size_t i = 0; i < new_index.size(); ++i) {
        if (is_removed[i] == 0) new_index[i] = kept++;
    }

    std::vector<Residue> residues;
    std::vector<float> residue_values;
    std::vector<Atom> atoms;
    atoms.reserve(static_cast<std::size_t>(kept));
    for (std::size_t r = 0; r < structure.residues.size(); ++r) {
        Residue residue = structure.residues[r];
        const int old_first = residue.first_atom;
        const int old_end = old_first + residue.atom_count;
        residue.first_atom = static_cast<int>(atoms.size());
        for (int i = old_first; i < old_end; ++i) {
            if (is_removed[i] != 0) continue;
            atoms.push_back(std::move(structure.atoms[i]));
            atoms.back().residue_index = static_cast<int>(residues.size());
        }
        residue.atom_count =
            static_cast<int>(atoms.size()) - residue.first_atom;
        if (residue.atom_count == 0) continue;
        residues.push_back(std::move(residue));
        if (!structure.residue_values.empty()) {
            residue_values.push_back(structure.residue_values[r]);
        }
    }

    std::vector<Bond> bonds;
    for (const Bond& bond : structure.bonds) {
        if (new_index[bond.first] >= 0 && new_index[bond.second] >= 0) {
            bonds.push_back({new_index[bond.first], new_index[bond.second]});
        }
    }
    structure.atoms = std::move(atoms);
    structure.residues = std::move(residues);
    structure.residue_values = std::move(residue_values);
    structure.bonds = std::move(bonds);
    drop_empty_chains_and_objects(structure);
}

auto is_metal(std::uint8_t element) -> bool {
    const ElementInfo* info = find_element(element);
    return info != nullptr && info->covalent == 0.0F;
}

auto find_atom(const Structure& structure, const Residue& residue,
               std::string_view name) -> int {
    for (int i = residue.first_atom;
         i < residue.first_atom + residue.atom_count; ++i) {
        if (structure.atoms[i].name == name) return i;
    }
    return -1;
}

auto nucleotide_letter(const Residue& residue) -> char {
    const std::string_view name = residue.name;
    const bool is_dna_name = name.size() == 2 && name.front() == 'D';
    if (name.size() != 1 && !is_dna_name) return 'N';
    const char letter = name.back();
    const bool is_standard =
        std::string_view("ACGUT").find(letter) != std::string_view::npos;
    return is_standard ? letter : 'N';
}

auto element_from_symbol(std::string_view symbol) -> std::uint8_t {
    std::string upper(symbol);
    std::transform(
        upper.begin(), upper.end(), upper.begin(),
        [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    for (const ElementInfo& info : element_table) {
        if (info.symbol == upper) return info.number;
    }
    return 0;
}

auto element_symbol(std::uint8_t element) -> std::string_view {
    const ElementInfo* info = find_element(element);
    return info != nullptr ? info->symbol : "X";
}

auto van_der_waals_radius(std::uint8_t element) -> float {
    const ElementInfo* info = find_element(element);
    return info != nullptr ? info->van_der_waals : default_van_der_waals;
}

}  // namespace rna_render
