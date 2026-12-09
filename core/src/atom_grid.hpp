#pragma once

/**
 * @file atom_grid.hpp
 * @brief A uniform grid over atoms, for finding neighbors in linear time.
 *
 * Private to the core: bond finding and distance selections share it.
 */

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>
#include <vector>

#include "rna_render/structure.hpp"

namespace rna_render {

/** Atoms sorted into a uniform grid so neighbors are found in linear time. */
class AtomGrid {
public:
    /**
     * @param atoms     All atoms of a structure.
     * @param members   Indices of the atoms to put in the grid; not empty.
     * @param cell_size Cell edge in angstroms: the largest distance a
     *                  for_each_near() search may ask about.
     */
    AtomGrid(const std::vector<Atom>& atoms, const std::vector<int>& members,
             float cell_size)
        : cell_size_(cell_size) {
        Vec3 high = atoms[members.front()].position;
        low_ = high;
        for (const int member : members) {
            const Atom& atom = atoms[member];
            low_ = {std::min(low_.x, atom.position.x),
                    std::min(low_.y, atom.position.y),
                    std::min(low_.z, atom.position.z)};
            high = {std::max(high.x, atom.position.x),
                    std::max(high.y, atom.position.y),
                    std::max(high.z, atom.position.z)};
        }
        fit_cells_to(high, members.size());
        for (int axis = 0; axis < 3; ++axis) {
            size_[axis] = cell_coordinate(component(high, axis), axis) + 1;
        }
        // Counting sort of atom indices by cell.
        cell_start_.assign(
            static_cast<std::size_t>(size_[0]) * size_[1] * size_[2] + 1, 0);
        for (const int member : members) {
            ++cell_start_[cell_of(atoms[member].position) + 1];
        }
        for (std::size_t i = 1; i < cell_start_.size(); ++i) {
            cell_start_[i] += cell_start_[i - 1];
        }
        sorted_atoms_.resize(members.size());
        std::vector<int> next = cell_start_;
        for (const int member : members) {
            sorted_atoms_[next[cell_of(atoms[member].position)]++] = member;
        }
    }

    /**
     * Calls @p visit with every member in the 27 cells around @p point: all
     * members within one cell size of it, and some farther ones. @p point
     * may lie anywhere, also outside the grid.
     */
    template <class Visitor>
    void for_each_near(Vec3 point, Visitor visit) const {
        const auto [first_x, last_x] = neighbor_cells(point.x, 0);
        const auto [first_y, last_y] = neighbor_cells(point.y, 1);
        const auto [first_z, last_z] = neighbor_cells(point.z, 2);
        // A point more than a cell outside the grid has no neighbors in it.
        if (first_z > last_z) return;
        for (int x = first_x; x <= last_x; ++x) {
            for (int y = first_y; y <= last_y; ++y) {
                // Cells along z are adjacent in memory: visit them as one run.
                const int first = cell_start_[cell_index(x, y, first_z)];
                const int end = cell_start_[cell_index(x, y, last_z) + 1];
                for (int i = first; i < end; ++i) visit(sorted_atoms_[i]);
            }
        }
    }

private:
    static auto component(Vec3 v, int axis) -> float {
        return axis == 0 ? v.x : (axis == 1 ? v.y : v.z);
    }
    /**
     * Enlarges the cells until the grid from low_ to @p high is no larger
     * than the atoms warrant. Atoms far apart (two structures moved a long
     * way from each other, a search distance of 0) would otherwise ask for
     * more cells than memory holds. Larger cells only make a search visit
     * more atoms; it still finds every neighbor.
     */
    void fit_cells_to(Vec3 high, std::size_t member_count) {
        constexpr float smallest_cell = 0.01F;
        constexpr double cells_per_member = 64.0;
        constexpr double fewest_cells_allowed = 4096.0;
        cell_size_ = std::max(cell_size_, smallest_cell);
        const double allowed =
            std::max(fewest_cells_allowed,
                     cells_per_member * static_cast<double>(member_count));
        const auto cell_count = [&] {
            double count = 1.0;
            for (int axis = 0; axis < 3; ++axis) {
                const double extent =
                    static_cast<double>(component(high, axis)) -
                    static_cast<double>(component(low_, axis));
                count *= std::floor(extent / cell_size_) + 1.0;
            }
            return count;
        };
        while (cell_count() > allowed) cell_size_ *= 2.0F;
    }
    [[nodiscard]] auto cell_coordinate(float value, int axis) const -> int {
        // floor, not truncation: points may lie below the grid's low corner.
        // Clamped so a point far outside the grid still converts to an int.
        constexpr float farthest_cell = 1e9F;
        return static_cast<int>(
            std::clamp(std::floor((value - component(low_, axis)) / cell_size_),
                       -farthest_cell, farthest_cell));
    }
    /** Returns the first and last cell along @p axis within one cell of @p
     * value. */
    [[nodiscard]] auto neighbor_cells(float value, int axis) const
        -> std::pair<int, int> {
        const int cell = cell_coordinate(value, axis);
        return {std::max(cell - 1, 0), std::min(cell + 1, size_[axis] - 1)};
    }
    [[nodiscard]] auto cell_index(int x, int y, int z) const -> std::size_t {
        return (static_cast<std::size_t>(x) * size_[1] + y) * size_[2] + z;
    }
    [[nodiscard]] auto cell_of(Vec3 point) const -> std::size_t {
        return cell_index(cell_coordinate(point.x, 0),
                          cell_coordinate(point.y, 1),
                          cell_coordinate(point.z, 2));
    }

    float cell_size_;
    Vec3 low_;
    std::array<int, 3> size_{};
    std::vector<int> cell_start_;
    std::vector<int> sorted_atoms_;
};

}  // namespace rna_render
