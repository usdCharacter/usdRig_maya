"""Maya's tools follow a control only while its offsetParentMatrix holds
still as its own channels change. Run with mayapy, with the rigExecMaya
module on MAYA_MODULE_PATH and RIGEXEC_ROOT set:

mayapy tests/testControlUnitsMaya.py <usdRig>/examples/biped/Biped_stack.usda
"""
import sys

import maya.standalone
maya.standalone.initialize(name="python")
import maya.cmds as cmds

cmds.loadPlugin("rigExecMaya")
from rigexec_maya import matching, picker, scene

# The rig is posed in single precision, whose step is 1.5e-5 at a head's height.
TOLERANCE = 1e-4


def main(stagePath):
    rig = picker.Rig(scene.Load(stagePath))
    # The idle half of a limb rests on the joints, whatever its channels hold.
    for limb in rig.limbs:
        if matching.IsIk(rig, limb):
            rig.SwitchLimb(limb, toIk=False)
    checked = mirrored = 0
    failures = []
    for path, control in rig.controls.items():
        units = rig.controlInfo[path]["units"]
        if units == [1.0, 1.0, 1.0]:
            continue
        checked += 1
        mirrored += min(units) < 0.0
        # A turned control, so units that differ per axis are told apart.
        for turned in (False, True):
            if turned:
                for axis, degrees in zip("XYZ", (20.0, -35.0, 50.0)):
                    plug = control + ".rotate" + axis
                    cmds.setAttr(plug, cmds.getAttr(plug) + degrees)
            before = cmds.getAttr(control + ".offsetParentMatrix")
            # A rig may slide a control's pivot as it turns (the biped's
            # upper arm swing), so a turn is held to the offset's axes.
            for channel, step, held in (("translate", 2.0, 16),
                                        ("rotate", 10.0, 12)):
                for axis in "XYZ":
                    plug = control + "." + channel + axis
                    value = cmds.getAttr(plug)
                    cmds.setAttr(plug, value + step)
                    after = cmds.getAttr(control + ".offsetParentMatrix")
                    cmds.setAttr(plug, value)
                    drift = max(abs(a - b) for a, b in
                                zip(before[:held], after[:held]))
                    if drift > TOLERANCE:
                        failures.append((path, channel + axis, turned, drift))
    for failure in failures:
        print("FAIL %s %s turned=%s drift %g" % failure)
    print("%d controls with units, %d mirrored, %d failures"
          % (checked, mirrored, len(failures)))
    return 1 if failures or not checked or not mirrored else 0


if __name__ == "__main__":
    status = main(sys.argv[1])
    maya.standalone.uninitialize()
    sys.exit(status)
