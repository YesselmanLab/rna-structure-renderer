#pragma once

/**
 * @file structure.hpp
 * @brief Atoms, residues, chains and bonds read from PDB or mmCIF files.
 *
 * A Structure can hold several files at once. Each is an Object: a named
 * run of atoms that keeps its own movie frames and can be placed anywhere
 * as a rigid body.
 */

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "rna_render/math.hpp"

namespace rna_render {

/** What a residue is, which decides how the cartoon and selections see it. */
enum class ResidueKind : std::uint8_t { nucleic, protein, water, other };

/** One atom. Its element is the atomic number; 0 means unknown. */
struct Atom {
    Vec3 position;
    std::string name;
    std::uint8_t element = 0;
    int residue_index = 0;
};

/** A run of consecutive atoms that share chain, number and name. */
struct Residue {
    std::string name;
    int number = 0;
    char insertion_code = ' ';
    int chain_index = 0;
    int first_atom = 0;
    int atom_count = 0;
    ResidueKind kind = ResidueKind::other;
};

/** A chain, as named in the file (author chain id for mmCIF). */
struct Chain {
    std::string id;
    int object_index = 0;
};

/** A rigid move: scene position = rotation * file position + translation. */
struct Placement {
    Mat3 rotation;
    Vec3 translation;
};

/** One loaded file within a structure: a named run of consecutive atoms. */
struct Object {
    std::string name;
    int first_atom = 0;
    int atom_count = 0;
    /** Where the file's coordinates sit in the scene; identity as loaded. */
    Placement placement;
    /**
     * File coordinates of every model, one position per atom: the frames
     * of a movie. Never empty; frame 0 is the first model.
     */
    std::vector<std::vector<Vec3>> frames;
    /** Models left out of `frames` because their atom count differed. */
    int skipped_model_count = 0;
};

/** A run of consecutive atoms, [first, end); empty when first == end. */
struct AtomRange {
    int first = 0;
    int end = 0;
};

/** A covalent bond between two atom indices, first < second. */
struct Bond {
    int first = 0;
    int second = 0;
};

/**
 * Everything loaded: one object per file, their atoms one after another.
 *
 * Atom positions are scene coordinates: the shown frame of each object,
 * moved by its placement (see show_frame).
 */
struct Structure {
    std::vector<Atom> atoms;
    std::vector<Residue> residues;
    std::vector<Chain> chains;
    std::vector<Object> objects;
    /** Bonds within objects; none join two objects. */
    std::vector<Bond> bonds;
    /**
     * Optional number per residue (for example a DMS reactivity) used by the
     * "value" color scheme. Empty, or one entry per residue; NaN = no data.
     */
    std::vector<float> residue_values;
};

/**
 * Parses PDB or mmCIF text; the format is detected from the content.
 *
 * Keeps the first alternate location of each atom, classifies residues and
 * finds bonds by distance in the first model. Later models become frames.
 *
 * @param text Whole file content.
 * @param name Name of the one object the structure holds.
 * @return The structure.
 * @throws std::invalid_argument if @p text holds no atoms.
 */
[[nodiscard]] auto parse_structure(std::string_view text,
                                   std::string_view name = "structure")
    -> Structure;

/**
 * Adds the objects of @p more after those of @p structure.
 *
 * Object names are not checked: the caller keeps them unique.
 */
void append_structure(Structure& structure, Structure more);

/** Returns the index of the object called @p name, or -1. */
[[nodiscard]] auto find_object(const Structure& structure,
                               std::string_view name) -> int;

/**
 * Erases the items flagged for dropping, keeping the order of the rest.
 *
 * @param items      Items to thin out.
 * @param is_dropped One flag per item; not zero = erase it.
 */
template <class Item>
void erase_flagged(std::vector<Item>& items, const char* is_dropped) {
    std::size_t kept = 0;
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (is_dropped[i] != 0) continue;
        // Moving an item onto itself would empty it.
        if (kept != i) items[kept] = std::move(items[i]);
        ++kept;
    }
    items.resize(kept);
}

/** Returns the atoms of the chain that residue @p residue_index is in. */
[[nodiscard]] auto chain_atoms(const Structure& structure, int residue_index)
    -> AtomRange;

/** Returns the number of frames of the object that has the most. */
[[nodiscard]] auto frame_count(const Structure& structure) -> int;

/**
 * Moves every atom to its scene position in a frame: the frame's file
 * coordinates, moved by the object's placement. An object with fewer
 * frames holds its last one. Call again after changing a placement.
 *
 * @throws std::invalid_argument if @p frame is not in 0..frame_count()-1.
 */
void show_frame(Structure& structure, int frame);

/**
 * Appends the frames of @p more to one object, for example the next file
 * of a trajectory.
 *
 * @throws std::invalid_argument if the atom counts differ.
 */
void append_frames(Structure& structure, int object_index,
                   const Structure& more);

/**
 * Deletes atoms, with their bonds and the residues, chains and objects
 * left empty.
 *
 * @param is_removed One flag per atom; non-zero deletes it. Atom and
 *                   residue indices change: atoms that stay keep their order.
 */
void remove_atoms(Structure& structure, const std::vector<char>& is_removed);

/** Reports whether an element is a metal ion (never bonded by distance). */
[[nodiscard]] auto is_metal(std::uint8_t element) -> bool;

/**
 * Finds an atom of a residue by name.
 *
 * @param structure The structure @p residue belongs to.
 * @param residue   Residue to search.
 * @param name      Atom name in the modern spelling, such as "C1'" or "OP1".
 * @return The atom's index in Structure::atoms, or -1 when absent.
 */
[[nodiscard]] auto find_atom(const Structure& structure, const Residue& residue,
                             std::string_view name) -> int;

/**
 * Returns the one-letter base of a nucleic residue.
 *
 * @param residue Any residue.
 * @return 'A', 'C', 'G', 'U' or 'T' (DNA names such as "DA" included);
 *         'N' for anything else, modified nucleotides included.
 */
[[nodiscard]] auto nucleotide_letter(const Residue& residue) -> char;

/**
 * Returns the atomic number for an element symbol.
 *
 * @param symbol Symbol in any letter case, such as "MG" or "P".
 * @return Atomic number, or 0 when the symbol is not one the renderer knows.
 */
[[nodiscard]] auto element_from_symbol(std::string_view symbol) -> std::uint8_t;

/** Returns the upper-case symbol for an atomic number; "X" when unknown. */
[[nodiscard]] auto element_symbol(std::uint8_t element) -> std::string_view;

/** Returns the van der Waals radius in angstroms (Bondi 1964; 1.8 default). */
[[nodiscard]] auto van_der_waals_radius(std::uint8_t element) -> float;

}  // namespace rna_render
