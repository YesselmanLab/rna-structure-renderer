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
    """One structure, its settings and a view of it."""

    def __init__(
        self,
        structure: str | Path,
        settings: dict[str, Any] | None = None,
    ) -> None:
        """Load a structure.

        Args:
            structure: Path of a PDB or mmCIF file, or the file's text.
            settings: Any subset of `default_settings()`.

        Raises:
            ValueError: If the structure has no atoms or a setting is wrong.
        """
        self._core = _core.Viewer()
        self._core.load_structure(_structure_text(structure))
        if settings is not None:
            self.settings = settings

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
        return cls(_fetched_text(pdb_id), settings)

    def run(self, commands: str) -> str:
        """Run PyMOL-style commands, one per line or separated by `;`.

        select NAME, SEL · deselect · delete NAME · count_atoms SEL ·
        show/hide/as REPRESENTATION, SEL · color COLOR, SEL ·
        set OPTION, VALUE, SEL · bg_color COLOR · remove SEL ·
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
        """Return an atom as "chain/resn`resi/name"."""
        return self._core.atom_label(atom)

    def pick(self, column: int, row: int) -> int | None:
        """Return the index of the atom drawn at a pixel, None for background."""
        atom = self._core.pick(column, row)
        return None if atom < 0 else atom

    def click(self, column: int, row: int) -> str:
        """Act as a mouse click: toggle the residue at a pixel in "sele".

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

    def add_frames(self, structure: str | Path) -> None:
        """Append the models of another file with the same atoms as frames."""
        self._core.add_frames(_structure_text(structure))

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


def _structure_text(structure: str | Path) -> str:
    """Return file content, reading it when given a path rather than text."""
    is_text = isinstance(structure, str) and "\n" in structure
    if is_text:
        return str(structure)
    return Path(structure).read_text()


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
