"""Create or update the diagnostic terrain material in the game content folder."""
import unreal as ue

name = "M_Terrain"
folder = "/Game/Terrain"
path = folder + "/" + name
assets = ue.EditorAssetLibrary
edit = ue.MaterialEditingLibrary
if assets.does_asset_exist(path):
    material = assets.load_asset(path)
    if not isinstance(material, ue.Material):
        raise TypeError(path)
    edit.delete_all_material_expressions(material)
else:
    material = ue.AssetToolsHelpers.get_asset_tools().create_asset(
        name, folder, ue.Material, ue.MaterialFactoryNew())
color = edit.create_material_expression(material, ue.MaterialExpressionVertexColor, -300, 0)
if not edit.connect_material_property(color, "", ue.MaterialProperty.MP_BASE_COLOR):
    raise RuntimeError("Vertex color connection failed")
material.set_editor_property("two_sided", False)

if not assets.save_loaded_asset(material, False):
    raise RuntimeError("Material save failed")
