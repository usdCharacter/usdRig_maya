"""The Maya channels of mirrored and normalized controls, without Maya:
python tests/testControlUnits.py."""
import math
import pathlib
import sys
import types
import unittest
from unittest import mock

SCRIPTS = pathlib.Path(__file__).resolve().parents[1] / "rigExecMaya/scripts"
_MAYA = ("maya", "maya.api", "maya.api.OpenMaya", "maya.cmds", "maya.mel")
with mock.patch.dict(sys.modules, {n: mock.MagicMock() for n in _MAYA}):
    package = types.ModuleType("rigexec_maya")
    package.__path__ = [str(SCRIPTS / "rigexec_maya")]
    sys.modules["rigexec_maya"] = package
    from rigexec_maya import scene

ROTATIONS = ("avars:rx", "avars:ry", "avars:rz")


def _Rotation(axis, degrees):
    """Row-vector rotation about a coordinate axis."""
    c, s = math.cos(math.radians(degrees)), math.sin(math.radians(degrees))
    i, j = (axis + 1) % 3, (axis + 2) % 3
    m = [[float(a == b) for b in range(3)] for a in range(3)]
    m[i][i], m[i][j], m[j][i], m[j][j] = c, s, -s, c
    return m


class ControlUnitsTest(unittest.TestCase):
    def test_plain_control_keeps_its_channels(self):
        for attr in scene._TRS + ("avars:rspin", "avars:space"):
            self.assertEqual(scene.ChannelSign({}, attr), 1.0)

    def test_translation_is_never_signed(self):
        control = {"units": [-1.0, -0.2, 3.0], "rotationSign": [-1, -1, -1]}
        for attr in ("avars:tx", "avars:ty", "avars:tz", "avars:sx"):
            self.assertEqual(scene.ChannelSign(control, attr), 1.0)

    def test_mirrored_limb_keeps_its_rotations(self):
        control = {"units": [-1.0, -1.0, -1.0]}
        for attr in ROTATIONS:
            self.assertEqual(scene.ChannelSign(control, attr), 1.0)

    def test_rotation_signs_multiply(self):
        control = {"rotationSign": [-1, -1, 1],
                   "normalization": [1, 1, 1, -1, 1, -1]}
        self.assertEqual([scene.ChannelSign(control, a) for a in ROTATIONS],
                         [1.0, -1.0, -1.0])

    def test_signed_channel_turns_as_the_rig_does(self):
        # In axes mirrored by the units, the channel's turn is the rig's.
        signs = [(x, y, z) for x in (1, -1) for y in (1, -1) for z in (1, -1)]
        for units in signs:
            for rotationSign in signs:
                control = {"units": [0.2 * u for u in units],
                           "rotationSign": rotationSign}
                for axis, attr in enumerate(ROTATIONS):
                    avar = 30.0
                    channel = avar * scene.ChannelSign(control, attr)
                    rig = _Rotation(axis, avar * rotationSign[axis])
                    drawn = _Rotation(axis, channel)
                    for r in range(3):
                        for c in range(3):
                            self.assertAlmostEqual(
                                units[r] * drawn[r][c] * units[c], rig[r][c])

    def test_shapes_divide_the_units_out(self):
        guide = {"shape": "custom", "scale": [2.0, 2.0, 2.0],
                 "offset": [1.0, 0.0, 0.0], "color": [1, 1, 0],
                 "planeNormal": "Y", "curves": [[(1, 1, 1), (0, 1, 0)]]}
        with mock.patch.object(scene, "cmds") as cmds:
            scene._AddShape("control", guide, [-1.0, 0.5, 4.0])
        points = cmds.curve.call_args.kwargs["point"]
        self.assertEqual([list(p) for p in points],
                         [[-3.0, 4.0, 0.5], [-1.0, 4.0, 0.0]])


if __name__ == "__main__":
    unittest.main()
