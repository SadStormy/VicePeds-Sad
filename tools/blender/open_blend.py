"""Turn a .blend file into a .glb the importer can open: runs inside Blender.

    blender -b --factory-startup --disable-autoexec <file.blend> -P open_blend.py -- <out.glb>

What is visible in the file is written, with the skeletons that move it even if those are hidden, with modifiers applied (except the armature's) and the skeleton in its rest
pose. The .blend file is never saved, and --disable-autoexec keeps scripts inside it from running.
"""
import json
import sys

import bpy


def main():
    out = sys.argv[sys.argv.index("--") + 1]
    print("STEP " + json.dumps({"text": "Reading the model out of the .blend file"}), flush=True)
    if bpy.context.object and bpy.context.object.mode != "OBJECT":
        bpy.ops.object.mode_set(mode="OBJECT")
    layer = bpy.context.view_layer
    parts = [o for o in layer.objects if o.type in {"MESH", "CURVE", "SURFACE", "META", "FONT"} and o.visible_get()]
    if not parts:
        raise RuntimeError("Nothing is visible in this .blend file. Show the model in Blender, save, and try again")
    # Skeletons are often hidden. Only those that move something visible: a file can hold others, such as a control rig.
    rigs = {m.object for o in parts for m in o.modifiers if m.type == "ARMATURE" and m.object}
    rigs |= {o.parent for o in parts if o.parent and o.parent.type == "ARMATURE"}
    for rig in rigs:
        if not rig.visible_get():
            if rig.name not in bpy.context.scene.collection.objects:
                bpy.context.scene.collection.objects.link(rig)  # its own collection may be hidden
            rig.hide_viewport = False
            rig.hide_set(False)
    for o in list(bpy.context.selected_objects):
        o.select_set(False)
    for o in [*parts, *rigs]:
        o.select_set(True)
    want = dict(filepath=out, export_format="GLB", use_selection=True, export_apply=True, export_animations=False, export_morph=True,
                export_morph_normal=True, export_cameras=False, export_lights=False, export_yup=True, export_rest_position_armature=True)
    known = bpy.ops.export_scene.gltf.get_rna_type().properties.keys()  # older Blenders lack some
    bpy.ops.export_scene.gltf(**{k: v for k, v in want.items() if k in known})


try:
    main()
except Exception as e:  # noqa: BLE001  Blender would go on and exit with 0
    import traceback
    traceback.print_exc()
    why = str(e).strip().splitlines()[-1] if str(e).strip() else type(e).__name__
    print("FAILED " + json.dumps({"text": why.removeprefix("Error: ")}), flush=True)
    sys.exit(1)
