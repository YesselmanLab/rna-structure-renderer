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


def test_structures_are_objects_that_add_hide_and_move() -> None:
    viewer = Viewer(JUNCTION, settings={**SMALL, "projection": "orthographic"})
    assert viewer.add(JUNCTION) == "two-way-junction_2"
    assert viewer.add(JUNCTION.read_text(), name="copy of it") == "copy_of_it"
    names = [item["name"] for item in viewer.summary["objects"]]
    assert names == ["two-way-junction", "two-way-junction_2", "copy_of_it"]
    assert len(viewer.atoms("copy_of_it")) == 539, "a name selects its object"
    row = viewer.summary["objects"][2]["chains"][0]
    assert row["sequence"] == "GGGAAAUCCGGACACCC"
    assert len(viewer.atoms(row["select"])) == row["atoms"]

    stacked = viewer.render()
    viewer.disable("copy_of_it")
    assert viewer.summary["objects"][2]["hidden_atoms"] == 539
    viewer.enable()
    assert (viewer.render() == stacked).all(), "shown again as it looked"

    viewer.shift_object("copy_of_it", right=20.0)
    viewer.turn_object("copy_of_it", z=90.0)
    placement = viewer.object_placement("copy_of_it")
    assert placement.shape == (3, 4)
    assert np.allclose(placement[:, :3] @ placement[:, :3].T, np.eye(3), atol=1e-5)
    assert (viewer.render() != stacked).any(), "a moved object is drawn elsewhere"
    viewer.set_object_placement("copy_of_it", np.eye(3, 4))
    assert (viewer.render() == stacked).all(), "and can be put back"
    with pytest.raises(ValueError, match="no object 'nobody'"):
        viewer.shift_object("nobody", right=1.0)

    viewer.delete("copy_of_it")
    assert viewer.remove("two-way-junction_2") == 539
    assert [item["name"] for item in viewer.summary["objects"]] == ["two-way-junction"]


def test_pointer_information_and_shapes() -> None:
    settings = {**SMALL, "outline": {"width_pixels": 0}, "projection": "orthographic"}
    viewer = Viewer(JUNCTION, settings={**settings, "pick_level": "object"})
    viewer.run("as spheres")
    plain = viewer.render()
    info = viewer.pick_info(60, 45)
    assert info["kind"] == "atom" and info["object"] == "two-way-junction"
    assert info == viewer.atom_info(info["atom"])
    column, row, _ = viewer.project(info["position"])
    assert abs(column - 60.5) < 3 and abs(row - 45.5) < 3

    assert viewer.hover(60, 45) and not viewer.hover(60, 45)
    assert (viewer.render() != plain).any(), "the hover mark is drawn"
    viewer.clear_hover()
    assert (viewer.render() == plain).all()
    viewer.click(60, 45)
    assert len(viewer.atoms("sele")) == 539, "pick level object"

    x, y, z = info["position"]
    ball = {"center": [x, y, z + 100], "radius": 8, "color": "#00ff00", "tag": 4}
    viewer.set_shapes("markers", {"spheres": [ball]})
    assert viewer.pick_info(60, 45) == {"kind": "shape", "group": "markers", "tag": 4}
    red, green, blue = viewer.render()[45, 60, :3].astype(int)
    assert green > red + 100 and green > blue + 100, "the ball is drawn in its color"
    with pytest.raises(ValueError, match="cubes.*valid here"):
        viewer.set_shapes("markers", {"cubes": []})
    viewer.set_shapes("markers", {})
    assert viewer.pick_info(60, 45)["kind"] == "atom"

    viewer.resize(64, 48)
    assert viewer.render().shape == (48, 64, 4)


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


def test_undo_box_selection_and_grid() -> None:
    viewer = Viewer(JUNCTION, settings={"width": 400, "height": 200}, name="left")
    atom_count = len(viewer.atoms("all"))
    viewer.add(JUNCTION, name="right")
    assert viewer.remove("left") == atom_count
    assert viewer.undo() and len(viewer.atoms("left")) == atom_count
    assert viewer.redo() and not viewer.redo()
    assert viewer.undo()

    viewer.run("set layout, grid")
    cells = viewer.grid_cells
    assert [cell["name"] for cell in cells] == ["left", "right"]
    assert cells[1]["left"] == 200 and cells[1]["width"] == 200
    assert viewer.render().shape == (200, 400, 4)
    assert viewer.select_box(200, 0, 400, 200) == atom_count
    assert len(viewer.atoms("sele and left")) == 0
    viewer.run("set layout, overlay")
    assert viewer.grid_cells == []


def test_bad_input_is_a_value_error_never_a_crash() -> None:
    viewer = Viewer(JUNCTION, settings={"width": 80, "height": 60}, name="junction")
    nan = float("nan")
    refused = [
        lambda: Viewer(""),
        lambda: setattr(viewer, "settings", {"width": 10**12}),
        lambda: setattr(viewer, "settings", {"fog": nan}),
        lambda: setattr(viewer, "settings", {"width": 16384, "height": 16384}),
        lambda: viewer.zoom(nan),
        lambda: setattr(viewer, "view", [nan] * 13),
        lambda: viewer.shift_object("junction", right=nan),
        lambda: viewer.atom_label(10**6),
        lambda: viewer.run("select " + "(" * 20000 + "all" + ")" * 20000),
        lambda: viewer.set_shapes(
            "far", {"spheres": [{"center": [0, 0, 0], "radius": 1e30}]}
        ),
    ]
    for call in refused:
        with pytest.raises(ValueError):
            call()
    assert viewer.add(JUNCTION, name="modèle β") == "mod__le___"
    assert viewer.remove("all") > 0
    viewer.release_buffers()
    assert viewer.render().shape == (60, 80, 4), "an empty viewer still draws"


def test_translucent_ribbons_rings_and_many_colors() -> None:
    protein = JUNCTION.with_name("ubiquitin-backbone.pdb")
    viewer = Viewer(protein, settings={"width": 200, "height": 150}, name="protein")
    point = (3.0, -2.0, 5.0)
    assert np.allclose(viewer.unproject(*viewer.project(point)), point, atol=1e-3)

    solid = viewer.render().copy()
    viewer.run("set transparency, 0.7")
    assert not np.array_equal(viewer.render(), solid), "a see-through ribbon is paler"
    viewer.run("set transparency, 0; set ribbon_width, 0")
    assert not np.array_equal(viewer.render(), solid), "width 0 is the plain tube"
    viewer.run("set ribbon_width, 2.8")
    assert np.array_equal(viewer.render(), solid)

    viewer.color_residues(["red"] * len(viewer.residues))
    with pytest.raises(ValueError, match="2 colors for 76 residues"):
        viewer.color_residues(["red", "blue"])
    ring = {
        "center": [0, 0, 0],
        "axis": [0, 0, 1],
        "radius": 9,
        "thickness": 0.3,
        "tag": 4,
    }
    viewer.set_shapes("gizmo", {"rings": [ring | {"degrees": 90, "from": [1, 0, 0]}]})
    with pytest.raises(ValueError):
        viewer.set_shapes("gizmo", {"rings": [ring | {"axis": [0, 0, 0]}]})
