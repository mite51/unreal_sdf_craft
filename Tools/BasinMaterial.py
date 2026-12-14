"""Build a separate instance so the three imported TestWater looks remain available."""
import unreal as u

assets = u.EditorAssetLibrary
edit = u.MaterialEditingLibrary
folder = "/Game/Shader_Water/"


def variant(original, name):
    path = folder + name
    if assets.does_asset_exist(path):
        return assets.load_asset(path)
    return assets.duplicate_asset(folder + original, path)


master = variant("MM_Water", "MM_Basin")
master.set_editor_property("refraction_method", u.RefractionMode.RM_INDEX_OF_REFRACTION)
master.set_editor_property("screen_space_reflections", True)
master.set_editor_property("two_sided", True)
# Keep refraction gentle at grazing angles. Use the imported animated normal.
nodes = [n for n in u.ObjectIterator(u.MaterialExpressionScalarParameter)
         if n.get_outer() == master and str(n.get_editor_property("parameter_name")) == "BasinIOR"]
ior = nodes[0] if nodes else edit.create_material_expression(master, u.MaterialExpressionScalarParameter, -450, 1650)
ior.set_editor_property("parameter_name", "BasinIOR")
ior.set_editor_property("default_value", 1.018)
if not edit.connect_material_property(ior, "", u.MaterialProperty.MP_REFRACTION):
    raise RuntimeError("Refraction input unavailable")
# A shallow band of moving cellular glints keeps the water readable at dusk.
prop = u.MaterialProperty.MP_EMISSIVE_COLOR
def new(kind, x, y):
    return edit.create_material_expression(master, kind, x, y)

label = "Basin glints"
found = [n for n in u.ObjectIterator(u.MaterialExpressionCustom)
         if n.get_outer() == master and n.get_editor_property("description") == label]
if found:
    glints = found[0]
else:
    previous = edit.get_material_property_input_node(master, prop)
    glints = new(u.MaterialExpressionCustom, -850, 2020)
    glints.set_editor_property("description", label)
    glints.set_editor_property("output_type", u.CustomMaterialOutputType.CMOT_FLOAT3)
    depth = new(u.MaterialExpressionDepthFade, -1270, 2270)
    depth.set_editor_property("fade_distance_default", 155.)
    params = {"Pos": new(u.MaterialExpressionWorldPosition, -1270, 1860),
              "Seconds": new(u.MaterialExpressionTime, -1270, 2080), "Depth": depth}
    ports = []
    for key in params:
        port = u.CustomInput()
        port.set_editor_property("input_name", key)
        ports.append(port)
    glints.set_editor_property("inputs", ports)
    for key, value in params.items():
        if not edit.connect_material_expressions(value, "", glints, key):
            raise RuntimeError(key)
    output = glints
    if previous:
        output = new(u.MaterialExpressionAdd, -375, 2010)
        pin = edit.get_material_property_input_node_output_name(master, prop)
        if not edit.connect_material_expressions(previous, pin, output, "A"):
            raise RuntimeError("Existing emissive")
        if not edit.connect_material_expressions(glints, "", output, "B"):
            raise RuntimeError("Glints")
    if not edit.connect_material_property(output, "", prop):
        raise RuntimeError("Emissive")
glints.set_editor_property("code", """
float2 p = Pos.xy * .022;
float t = Seconds * .76;
p += .34 * sin(p.yx * 1.3 + float2(t,-t));
float2 q = p + .14 * sin(p.yx * 3.5 - t);
float v = sin(q.x + t) + cos(1.23*q.y - t) + .72*cos(dot(q,float2(1.6,1.1)) + .6*t);
float edge = 1.-smoothstep(.01,.14+fwidth(v),abs(v));
float broken = smoothstep(-.45,.85,sin(p.y*.82+t)+cos(p.x*1.35-t));
float foam = (1.-smoothstep(.025,.19,Depth)) * (.15+.85*broken);
float3 tint = lerp(float3(.006,.065,.063),float3(.001,.019,.025),Depth);
return tint + float3(.10,.23,.20)*(edge*broken*(1.-Depth*.76)+foam);
""")
if not assets.save_loaded_asset(master, False):
    raise RuntimeError("Cannot save basin master")
instance = variant("MI_Water", "MI_Basin")
edit.set_material_instance_parent(instance, master)
for name, value in {"opacity intensity": .83, "distorsion scale": 1.15, "Shoreline Foam": 39.,
                    "sparks emissive intensity": 13.}.items():
    edit.set_material_instance_scalar_parameter_value(instance, name, value)
for name, color in {"Water color 1": (.08, .85, .72), "Water color 2": (.012, .34, .39)}.items():
    edit.set_material_instance_vector_parameter_value(instance, name, u.LinearColor(*color, 1.))
if not assets.save_loaded_asset(instance, False):
    raise RuntimeError("Cannot save basin instance")
