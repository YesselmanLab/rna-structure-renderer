#pragma once

/**
 * @file commands.hpp
 * @brief PyMOL-style text commands for a Viewer.
 *
 * One command per line (or separated by `;`); arguments are separated by
 * commas; a line that starts with `#` is a comment. A selection left out means
 * `all`. The name of an object (a loaded structure) is a selection of its
 * atoms.
 *
 *   select NAME, SELECTION      save and highlight a selection
 *   select SELECTION            the same, under the name "sele"
 *   deselect                    remove the highlight
 *   delete NAME                 forget a named selection, or remove the
 *                               object of that name
 *   count_atoms [SELECTION]     report how many atoms are selected
 *
 *   show REPRESENTATION[, SELECTION]    cartoon, sticks, spheres or
 *   hide [REPRESENTATION[, SELECTION]]  ball_and_stick; hide also takes
 *   as REPRESENTATION[, SELECTION]      "everything". `as` hides the rest.
 *   color COLOR[, SELECTION]    a color (red, #3050f8) or a scheme:
 *                               element, nucleotide, chain, position, value
 *   set OPTION, VALUE[, SELECTION]
 *                               a size or option for the selection
 *                               (stick_radius, sphere_scale, tube_radius,
 *                               base_style ...), or any setting for the
 *                               whole image (fog, outline.width_pixels ...)
 *   bg_color COLOR              the background
 *   remove SELECTION            delete atoms from the structure
 *   disable [SELECTION]         stop drawing the atoms; they keep their look
 *   enable [SELECTION]          draw them again
 *
 *   translate [X, Y, Z], OBJECT move an object, in angstroms to the right,
 *                               up and toward the viewer
 *   rotate AXIS, DEGREES, OBJECT
 *                               turn an object about its own center; AXIS
 *                               is x, y or z of the screen
 *
 *   undo                        take back the last edit (not view changes)
 *   redo                        take back the last undo
 *
 *   zoom [SELECTION]            center on the atoms and fit them
 *   center [SELECTION]          center on the atoms
 *   orient [SELECTION]          longest dimension left to right, then zoom
 *   turn AXIS, DEGREES          AXIS is x, y or z (of the screen)
 *   reset                       the starting view
 *   frame NUMBER                show a movie frame, counted from 1
 *
 * Loading (`fetch`, `load`) is done by the host language, which has the
 * network and the file system.
 */

#include <string>
#include <string_view>

namespace rna_render {

class Viewer;

/**
 * Runs commands on a viewer.
 *
 * @param viewer   Viewer to edit.
 * @param commands Command text as described above.
 * @return What the commands reported, one line each ("" when nothing).
 * @throws std::invalid_argument on an unknown command or a bad argument,
 *         naming the command; the commands before it have already run.
 */
auto run_commands(Viewer& viewer, std::string_view commands) -> std::string;

}  // namespace rna_render
