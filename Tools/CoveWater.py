"""Adapt a fresh TestWater master to the runtime terrain's visible depth."""
import unreal as u

edit = u.MaterialEditingLibrary
master = u.load_asset("/Game/Shader_Water/MM_Water")
nodes = [e for e in u.ObjectIterator(u.MaterialExpression) if e.get_outer() == master]
fields = [e for e in nodes if isinstance(e, u.MaterialExpressionDistanceToNearestSurface)]
targets = []
for node in nodes:
    inputs = edit.get_inputs_for_material_expression(master, node)
    if any(source in fields for source in inputs):
        if not isinstance(node, u.MaterialExpressionDivide) or inputs[0] not in fields:
            raise ValueError(node.get_name())
        targets.append(node)
if len(fields) != 2 or len(targets) != 3:
    raise ValueError("Expected the original TestWater graph. Restore MM_Water before regenerating.")

# DepthFade returns opacity * saturate(depth gap / fade distance).
# Equal constants preserve centimeters through the near-shore band.
depth = edit.create_material_expression(master, u.MaterialExpressionDepthFade,
    fields[0].get_editor_property("material_expression_editor_x"),
    fields[0].get_editor_property("material_expression_editor_y"))
depth.set_editor_property("opacity_default", 1000.0)
depth.set_editor_property("fade_distance_default", 1000.0)
for target in targets:
    if not edit.connect_material_expressions(depth, "", target, "A"):
        raise RuntimeError(target.get_name())
for field in fields:
    edit.delete_material_expression(master, field)
# The cook compiles the saved graph for the target RHI.
if not u.EditorAssetLibrary.save_loaded_asset(master, False):
    raise RuntimeError("Water save failed")
u.log_warning("Adapted shoreline")
