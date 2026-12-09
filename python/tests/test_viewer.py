"""The Python layer: dict settings, numpy images, PNG output."""

from pathlib import Path

import numpy as np
import pytest
from rna_structure_renderer import Viewer, default_settings

JUNCTION = Path(__file__).parents[2] / "core/tests/data/two-way-junction.pdb"
SMALL = {"width": 120, "height": 90}


def test_render_returns_rgba_array() -> None:
    pixels = Viewer(JUNCTION, settings=SMALL).render()
    assert pixels.shape == (90, 120, 4)
    assert pixels.dtype == np.uint8
    corner_is_background = (pixels[0, 0] == [255, 255, 255, 255]).all()
    assert corner_is_background
    assert (pixels[..., :3] != 255).any(), "the structure was drawn"


def test_structure_can_be_text() -> None:
    from_text = Viewer(JUNCTION.read_text(), settings=SMALL).render()
    assert (from_text == Viewer(JUNCTION, settings=SMALL).render()).all()


def test_settings_round_trip_and_defaults() -> None:
    viewer = Viewer(JUNCTION, settings=SMALL)
    assert viewer.settings == {**default_settings(), **SMALL}


def test_unknown_setting_is_reported() -> None:
    with pytest.raises(ValueError, match="widht.*valid here.*width"):
        Viewer(JUNCTION, settings={"widht": 10})


def test_residue_values_color_the_structure() -> None:
    by_value = {
        **SMALL,
        "styles": [
            {"select": "all", "representation": "spheres", "color_scheme": "value"}
        ],
    }
    viewer = Viewer(JUNCTION, settings=by_value)
    assert viewer.residues[0] == ("", 1, "G")
    without_values = viewer.render()
    viewer.set_residue_values(np.linspace(0, 1, len(viewer.residues)))
    assert (viewer.render() != without_values).any()
    with pytest.raises(ValueError, match="17 residues"):
        viewer.set_residue_values([1.0])


def test_view_is_saved_and_restored() -> None:
    viewer = Viewer(JUNCTION, settings=SMALL)
    first = viewer.render()
    viewer.rotate(y=40)
    viewer.zoom(1.5)
    saved = viewer.view
    turned = viewer.render()
    assert (turned != first).any()
    viewer.reset_view()
    assert (viewer.render() == first).all()
    viewer.view = saved
    assert (viewer.render() == turned).all()


def test_save_writes_a_png(tmp_path: Path) -> None:
    viewer = Viewer(JUNCTION, settings=SMALL)
    viewer.save(tmp_path / "junction.png")
    png = (tmp_path / "junction.png").read_bytes()
    assert png.startswith(b"\x89PNG\r\n\x1a\n")
    assert png == viewer._repr_png_()


def test_commands_edit_a_selection() -> None:
    viewer = Viewer(JUNCTION, settings=SMALL)
    before = viewer.render()
    report = viewer.run("select tips, name P\nas sticks; color red, resi 5")
    assert report == 'selection "tips" defined with 15 atoms\n'
    assert len(viewer.atoms("tips and resi 5")) == 1
    assert (viewer.render() != before).any()
    with pytest.raises(ValueError, match="unknown command 'sing'.*select"):
        viewer.run("sing")


def test_sizes_can_be_set_per_selection() -> None:
    viewer = Viewer(JUNCTION, settings=SMALL)
    viewer.run("as sticks")
    thin = viewer.render()
    viewer.run("set stick_radius, 1.2, resi 5")
    changed = (viewer.render() != thin).any(axis=2)
    assert changed.any()
    assert changed.mean() < 0.2, "only one residue grew"


def test_click_selects_a_residue() -> None:
    viewer = Viewer(JUNCTION, settings={**SMALL, "outline": {"width_pixels": 0}})
    viewer.run("as spheres")
    is_drawn = (viewer.render()[..., :3] != 255).any(axis=2)
    row = int(np.nonzero(is_drawn.any(axis=1))[0][0]) + 3
    column = int(np.median(np.nonzero(is_drawn[row])[0]))
    atom = viewer.pick(column, row)
    assert atom is not None
    assert viewer.click(column, row) == viewer.atom_label(atom)
    assert atom in viewer.atoms("sele")
    assert viewer.pick(0, 0) is None


def test_movie_frames_and_files(tmp_path: Path) -> None:
    viewer = Viewer(JUNCTION, settings=SMALL)
    viewer.add_frames(JUNCTION)
    assert viewer.frame_count == 2
    view = viewer.view
    files = viewer.save_movie(tmp_path / "spin", image_count=3, turn=30)
    assert [file.name for file in files] == [
        "image-0001.png",
        "image-0002.png",
        "image-0003.png",
    ]
    assert files[0].read_bytes() != files[1].read_bytes()
    assert viewer.view == view and viewer.frame == 0
    pytest.importorskip("PIL")
    (animation,) = viewer.save_movie(tmp_path / "spin.gif", image_count=3, turn=30)
    assert animation.read_bytes().startswith(b"GIF")


def test_fetch_rejects_what_is_not_a_pdb_id() -> None:
    with pytest.raises(ValueError, match="not a PDB ID"):
        Viewer.fetch("../../etc/passwd")
