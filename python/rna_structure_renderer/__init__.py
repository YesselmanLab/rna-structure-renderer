"""Render RNA 3D structures to images: a thin layer over the C++ core.

Example:
    from rna_structure_renderer import Viewer

    viewer = Viewer("riboswitch.cif", settings={"width": 1200, "height": 900})
    viewer.rotate(y=90)
    viewer.save("riboswitch.png")
    pixels = viewer.render()  # numpy array, height x width x 4 (RGBA)

    viewer = Viewer.fetch("1y26")  # by PDB ID, from RCSB
    viewer.run("as sticks; color red, resi 20-30; set stick_radius, 0.5, resi 25")
    viewer.save_movie("spin.gif", image_count=36, turn=10)

    name = viewer.add("docked-ligand.pdb")  # a second structure, an object
    viewer.shift_object(name, right=12.0)  # moved as a rigid body
    viewer.color("orange", f"{name} and not backbone")  # its name selects it
    viewer.disable("1y26 and solvent")  # hidden; enable() brings it back

`default_settings()` returns every option with its default; `Viewer.run`
lists the commands.
"""

from __future__ import annotations

import json
import re
import urllib.request
from collections.abc import Sequence
from pathlib import Path
from typing import Any, Literal

import numpy as np

from rna_structure_renderer import _core

Quality = Literal["full", "fast"]

RCSB_DOWNLOAD_URL = "https://files.rcsb.org/download/{pdb_id}.cif"
DOWNLOAD_CACHE = Path.home() / ".cache" / "rna_structure_renderer"
DOWNLOAD_TIMEOUT_SECONDS = 60
ANIMATED_SUFFIXES = (".gif", ".apng", ".webp")


def default_settings() -> dict[str, Any]:
    """Return every setting with its default value."""
    return json.loads(_core.default_settings_json())


class Viewer:
    """Structures, their settings and a view of them.

    Each structure is an object with a name; the name is a selection of its
    atoms ("1y26 and chain A"), and `summary` lists them.
    """

    def __init__(
        self,
        structure: str | Path,
        settings: dict[str, Any] | None = None,
        name: str | None = None,
    ) -> None:
        """Load a structure.

        Args:
            structure: Path of a PDB or mmCIF file, or the file's text.
            settings: Any subset of `default_settings()`.
            name: Name for the object; by default the file's name without
                its ending, or "structure" for text (see `add`).

        Raises:
            ValueError: If the structure has no atoms or a setting is wrong.
        """
        self._core = _core.Viewer()
        text, default_name = _structure_text_and_name(structure)
        self._core.load_structure(text, name or default_name)
        if settings is not None:
            self.settings = settings

    def add(self, structure: str | Path, name: str | None = None) -> str:
        """Add a structure beside those loaded, as a new object.

        Args:
            structure: Path of a PDB or mmCIF file, or the file's text.
            name: Wanted name; by default as for `Viewer()`. Characters a
                selection cannot hold become "_", and a number is added if
                the name is taken.

        Returns:
            The name the object got.

        Raises:
            ValueError: If the structure has no atoms.
        """
        text, default_name = _structure_text_and_name(structure)
        return self._core.add_structure(text, name or default_name)

    def add_pdb_entry(self, pdb_id: str) -> str:
        """Add a structure from the Protein Data Bank; see `fetch` and `add`."""
        pdb_id = pdb_id.strip().lower()
        return self._core.add_structure(_fetched_text(pdb_id), pdb_id)

    @property
    def summary(self) -> dict[str, Any]:
        """What is loaded: objects, their chains and the named selections.

        `{"atoms", "frame", "frame_count", "selections": {name: atoms},
        "objects": [{"name", "atoms", "hidden_atoms", "frames", "select",
        "chains": [{"chain", "kind", "residues", "atoms", "hidden_atoms",
        "sequence", "residue_names", "select"}]}]}`; each "select" is a
        selection of exactly that row.
        """
        return json.loads(self._core.summary_json())

    def delete(self, name: str) -> None:
        """Remove an object with its atoms, or forget a named selection.

        Raises:
            ValueError: If nothing has that name.
        """
        self._core.delete_named(name)

    def remove(self, expression: str) -> int:
        """Delete the selected atoms; return how many there were."""
        return self._core.remove(expression)

    def disable(self, expression: str = "all") -> None:
        """Stop drawing the selected atoms; `enable` shows them as they were."""
        self._core.disable(expression)

    def enable(self, expression: str = "all") -> None:
        """Draw atoms again that `disable` hid."""
        self._core.enable(expression)

    def color(self, color: str, expression: str = "all") -> None:
        """Color the selected atoms.

        Args:
            color: A color ("red", "#3050f8") or a scheme: element,
                nucleotide, chain, position, value.
            expression: The atoms.
        """
        self._core.color(color, expression)

    def color_residues(self, colors: Sequence[str], expression: str = "all") -> None:
        """Color many residues in one step.

        Args:
            colors: One color per residue of the selection, in the order of the
                structure; "" leaves a residue as it is.
            expression: The residues, such as an object's name.

        Raises:
            ValueError: If the count differs or a color is bad.
        """
        self._core.color_residues(expression, list(colors))

    def object_placement(self, name: str) -> np.ndarray:
        """Return where an object sits, as a 3 x 4 array [rotation | shift].

        A scene position is rotation @ (position in the file) + shift.
        """
        return np.array(self._core.object_placement(name)).reshape(3, 4)

    def set_object_placement(self, name: str, placement: np.ndarray) -> None:
        """Place an object; `placement` is as `object_placement` returns it."""
        numbers = np.asarray(placement, dtype=np.float32)
        if numbers.shape != (3, 4):
            raise ValueError(f"a placement is a 3 x 4 array, not {numbers.shape}")
        self._core.set_object_placement(name, numbers.ravel().tolist())

    def shift_object(
        self, name: str, right: float = 0.0, up: float = 0.0, toward: float = 0.0
    ) -> None:
        """Slide an object, in angstroms, along the screen's axes."""
        self._core.shift_object(name, right, up, toward)

    def turn_object(
        self, name: str, x: float = 0.0, y: float = 0.0, z: float = 0.0
    ) -> None:
        """Turn an object about its own center, in degrees about the screen's axes."""
        self._core.turn_object(name, x, y, z)

    def set_shapes(self, group: str, shapes: dict[str, Any]) -> None:
        """Replace a named group of extra shapes: markers, axes, paths.

        Args:
            group: Any name; each group is replaced as a whole.
            shapes: `{"spheres": [{"center", "radius"}], "cylinders":
                [{"start", "end", "radius"}], "cones": [{"base", "tip",
                "radius"}], "triangles": [{"a", "b", "c"}]}`, points as
                [x, y, z]. Every shape takes a "color" and a "tag", a
                number `pick_info` reports. `{}` removes the group.

        Raises:
            ValueError: On an unknown key or a bad value.
        """
        self._core.set_shapes(group, json.dumps(shapes))

    def project(self, point: Sequence[float]) -> tuple[float, float, float]:
        """Return (column, row, depth) of a scene point on the image."""
        x, y, z = point
        return self._core.project(x, y, z)

    def unproject(
        self, column: float, row: float, depth: float
    ) -> tuple[float, float, float]:
        """Return the scene point drawn at an image point; the reverse of project.

        Take ``depth`` from ``project`` of what should stay under the pointer.
        """
        return self._core.unproject(column, row, depth)

    @classmethod
    def fetch(
        cls,
        pdb_id: str,
        settings: dict[str, Any] | None = None,
    ) -> Viewer:
        """Load a structure from the Protein Data Bank (RCSB) by its ID.

        The mmCIF file is downloaded once and kept in
        ~/.cache/rna_structure_renderer.

        Args:
            pdb_id: Four characters such as "1y26", or the long form
                "pdb_00001y26".
            settings: Any subset of `default_settings()`.

        Raises:
            ValueError: If `pdb_id` is not shaped like a PDB ID.
            urllib.error.URLError: If the download fails.
        """
        return cls(_fetched_text(pdb_id), settings, name=pdb_id.strip().lower())

    def run(self, commands: str) -> str:
        """Run PyMOL-style commands, one per line or separated by `;`.

        select NAME, SEL · deselect · delete NAME · count_atoms SEL ·
        show/hide/as REPRESENTATION, SEL · color COLOR, SEL ·
        set OPTION, VALUE, SEL · bg_color COLOR · remove SEL ·
        disable/enable SEL · translate [X, Y, Z], OBJECT ·
        rotate AXIS, DEGREES, OBJECT ·
        zoom/center/orient SEL · turn AXIS, DEGREES · reset · frame NUMBER.
        Selections use PyMOL's language ("chain A and resi 10-20",
        "byres name P around 5"). `set` sizes take a selection:
        "set stick_radius, 0.5, resi 25".

        Returns:
            What the commands reported, one line each.

        Raises:
            ValueError: On an unknown command or a bad argument.
        """
        return self._core.run(commands)

    def select(self, expression: str, name: str = "sele") -> list[int]:
        """Save a selection under a name, highlight it, return its atom indices."""
        self._core.select(name, expression)
        return self._core.atoms(name)

    def atoms(self, expression: str) -> list[int]:
        """Return the indices of the atoms a selection matches."""
        return self._core.atoms(expression)

    def atom_label(self, atom: int) -> str:
        """Return an atom as "object/chain/resn`resi/name"."""
        return self._core.atom_label(atom)

    def atom_info(self, atom: int) -> dict[str, Any]:
        """Describe an atom: object, chain, residue, name, element, position."""
        return json.loads(self._core.atom_json(atom))

    def pick_info(self, column: int, row: int) -> dict[str, Any]:
        """Describe what is drawn at a pixel.

        Returns:
            `{"kind": "none"}`, `{"kind": "shape", "group", "tag"}` for a
            tagged extra shape, or `{"kind": "atom", ...}` as `atom_info`.
        """
        return json.loads(self._core.pick_json(column, row))

    def select_box(self, left: int, top: int, right: int, bottom: int) -> int:
        """Add everything drawn inside a rectangle of the image to "sele".

        Atoms are widened to residues, chains or objects by the `pick_level`
        setting.

        Returns:
            The number of atoms "sele" holds afterwards.
        """
        return self._core.select_box(left, top, right, bottom)

    def undo(self) -> bool:
        """Take back the last edit (not view changes); return whether there was one."""
        return self._core.undo()

    def redo(self) -> bool:
        """Take back the last undo; return whether there was one."""
        return self._core.redo()

    def save_undo_point(self) -> None:
        """Make the state as it is now a step `undo` returns to.

        Edits do this themselves; call it before moving an object
        (`shift_object`, `turn_object`, `set_object_placement`).
        """
        self._core.save_undo_point()

    @property
    def grid_cells(self) -> list[dict[str, Any]]:
        """Where each object is drawn when the `layout` setting is "grid".

        One `{name, left, top, width, height}` per object, in pixels; empty in
        the overlay layout. `viewer.run("set layout, grid")` turns the grid on.
        """
        return json.loads(self._core.grid_cells_json())

    def hover(self, column: int, row: int) -> bool:
        """Mark what is at a pixel as under the pointer; return whether it changed."""
        return self._core.hover(column, row)

    def hover_atoms(self, expression: str) -> None:
        """Mark a selection with the hover highlight: a second highlight color."""
        self._core.hover_atoms(expression)

    def clear_hover(self) -> None:
        """Remove the hover highlight."""
        self._core.clear_hover()

    def pick(self, column: int, row: int) -> int | None:
        """Return the index of the atom drawn at a pixel, None for background."""
        atom = self._core.pick(column, row)
        return None if atom < 0 else atom

    def click(self, column: int, row: int) -> str:
        """Act as a mouse click: toggle what is at a pixel in "sele".

        The `pick_level` setting says what a click takes: the atom, its
        residue (the default), its chain or its object.

        Returns:
            The clicked atom's label, or "" for the background (which
            removes the highlight).
        """
        return self._core.click(column, row)

    @property
    def frame_count(self) -> int:
        """Number of movie frames: the models of the files loaded."""
        return self._core.frame_count()

    @property
    def frame(self) -> int:
        """The frame shown, counted from 0. Assign to show another."""
        return self._core.frame()

    @frame.setter
    def frame(self, frame: int) -> None:
        self._core.set_frame(frame)

    def add_frames(self, structure: str | Path, object_name: str = "") -> None:
        """Append the models of another file with the same atoms as frames.

        Args:
            structure: Path of a PDB or mmCIF file, or the file's text.
            object_name: The object they belong to; by default the one
                added last.
        """
        text, _ = _structure_text_and_name(structure)
        self._core.add_frames(text, object_name)

    def save_movie(
        self,
        path: str | Path,
        image_count: int | None = None,
        turn: float = 0.0,
        frames_per_second: float = 12.0,
    ) -> list[Path]:
        """Render a movie: the frames one after another, and/or a turning view.

        Image i shows frame i (wrapping around) after turning the view
        `turn` degrees more about the vertical axis. The frame and view
        are put back afterwards.

        Args:
            path: A ".gif", ".apng" or ".webp" file (needs Pillow), or a
                folder that receives image-0001.png, image-0002.png, ...
            image_count: Images to render; default one per frame.
            turn: Degrees to turn between images; 10 with 36 images is one
                full spin.
            frames_per_second: Playback speed of an animated file.

        Returns:
            The files written.

        Raises:
            ImportError: If an animated file is asked for without Pillow.
        """
        path = Path(path)
        is_animated = path.suffix.lower() in ANIMATED_SUFFIXES
        if not is_animated and path.suffix:
            raise ValueError(
                f"{path.name}: a movie is a .gif, .apng or .webp file, "
                "or a folder for numbered PNG images"
            )
        start_frame, start_view = self.frame, self.view
        images = []
        for index in range(image_count or self.frame_count):
            self.frame = index % self.frame_count
            images.append(self.render())
            self.rotate(y=turn)
        self.frame, self.view = start_frame, start_view
        if is_animated:
            return [_save_animation(path, images, frames_per_second)]
        path.mkdir(parents=True, exist_ok=True)
        return [
            _save_png(path / f"image-{i + 1:04d}.png", image)
            for i, image in enumerate(images)
        ]

    @property
    def settings(self) -> dict[str, Any]:
        """Every setting in use. Assign a dict to replace them.

        Keys left out of an assigned dict return to their defaults; an
        unknown key raises ValueError listing the valid ones.
        """
        return json.loads(self._core.settings_json())

    @settings.setter
    def settings(self, settings: dict[str, Any]) -> None:
        self._core.set_settings_json(json.dumps(settings))

    @property
    def residues(self) -> list[tuple[str, int, str]]:
        """(chain id, residue number, residue name) per residue, in file order."""
        return self._core.residues()

    def set_residue_values(self, values: Sequence[float]) -> None:
        """Set the number per residue drawn by the "value" color scheme.

        Args:
            values: One per residue in file order (see `residues`); NaN marks
                a residue with no data. Empty clears the values.

        Raises:
            ValueError: If the count differs from the number of residues.
        """
        self._core.set_residue_values([float(value) for value in values])

    def rotate(self, x: float = 0.0, y: float = 0.0, z: float = 0.0) -> None:
        """Turn the view, in degrees, about the screen's x, then y, then z axis."""
        self._core.rotate(x, y, z)

    def zoom(self, factor: float) -> None:
        """Magnify the view; 2 draws the structure twice as large."""
        self._core.zoom(factor)

    def pan(self, right: float = 0.0, down: float = 0.0) -> None:
        """Slide the structure across the image by a number of pixels."""
        self._core.pan(right, down)

    def reset_view(self) -> None:
        """Return to the unrotated view that shows the whole structure."""
        self._core.reset_view()

    @property
    def view(self) -> list[float]:
        """The view as 13 numbers; assign a saved list to restore it."""
        return list(self._core.view())

    @view.setter
    def view(self, values: Sequence[float]) -> None:
        self._core.set_view(list(values))

    def resize(self, width: int, height: int) -> None:
        """Set the image size in pixels, keeping every other setting and edit."""
        self._core.resize(width, height)

    def release_buffers(self) -> None:
        """Free the working memory of drawing (about 170 MB at 1200 x 900).

        For a program that keeps many viewers; the next render takes it again.
        """
        self._core.release_buffers()

    def render(self, quality: Quality = "full") -> np.ndarray:
        """Render the current view.

        Args:
            quality: "fast" draws one sample per pixel, for previews.

        Returns:
            uint8 array of shape (height, width, 4): red, green, blue, alpha.
        """
        return self._core.render(quality == "fast")

    def save(self, path: str | Path) -> None:
        """Render the current view to a PNG file."""
        Path(path).write_bytes(self._core.render_png(False))

    def _repr_png_(self) -> bytes:
        """Show the rendered image when a notebook cell ends with a viewer."""
        return self._core.render_png(False)


def _structure_text_and_name(structure: str | Path) -> tuple[str, str]:
    """Return file content and an object name for it.

    A path is read and named after the file; text is named "structure".
    """
    is_text = isinstance(structure, str) and "\n" in structure
    if is_text:
        return str(structure), "structure"
    if not str(structure).strip():
        raise ValueError("the structure is empty: give a file path or file content")
    path = Path(structure)
    return path.read_text(), path.stem


def _fetched_text(pdb_id: str) -> str:
    """Return the mmCIF text of a PDB entry, downloading it if not cached."""
    pdb_id = pdb_id.strip().lower()
    if not re.fullmatch(r"[0-9][a-z0-9]{3}|pdb_[0-9a-z]{8}", pdb_id):
        raise ValueError(
            f"'{pdb_id}' is not a PDB ID: expected four characters such as "
            "'1y26', or the long form 'pdb_00001y26'"
        )
    cached = DOWNLOAD_CACHE / f"{pdb_id}.cif"
    if not cached.exists():
        url = RCSB_DOWNLOAD_URL.format(pdb_id=pdb_id)
        with urllib.request.urlopen(url, timeout=DOWNLOAD_TIMEOUT_SECONDS) as reply:
            text = reply.read()
        DOWNLOAD_CACHE.mkdir(parents=True, exist_ok=True)
        cached.write_bytes(text)
    return cached.read_text()


def _save_animation(
    path: Path, images: list[np.ndarray], frames_per_second: float
) -> Path:
    """Write images as one animated file with Pillow."""
    try:
        from PIL import Image
    except ImportError as error:
        raise ImportError(
            f"writing {path.suffix} needs Pillow (pip install pillow); "
            "give a folder instead to get numbered PNG images"
        ) from error
    pictures = [Image.fromarray(image) for image in images]
    pictures[0].save(
        path,
        format="PNG" if path.suffix.lower() == ".apng" else None,
        save_all=True,
        append_images=pictures[1:],
        duration=1000.0 / frames_per_second,
        loop=0,
        disposal=2,
    )
    return path


def _save_png(path: Path, image: np.ndarray) -> Path:
    """Write one image as a PNG file."""
    path.write_bytes(_core.encode_png(image))
    return path
