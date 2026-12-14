"""Build the game-controlled cloud clock and torch assets with the editor."""
import unreal as u
assets=u.EditorAssetLibrary
edit=u.MaterialEditingLibrary
folder='/Game/Terrain/'
def copy(source,target):
    path=folder+target
    return assets.load_asset(path) if assets.does_asset_exist(path) else u.AssetToolsHelpers.get_asset_tools().duplicate_asset(target,folder.rstrip("/"),u.load_asset(source))

cloud=copy('/Engine/EngineSky/VolumetricClouds/m_SimpleVolumetricCloud','M_CloudClock')
if 'WindSeconds' not in map(str,edit.get_scalar_parameter_names(cloud)):
    clock=edit.create_material_expression(cloud,u.MaterialExpressionScalarParameter,-3100,0)
    clock.set_editor_property('parameter_name','WindSeconds')
    count=0
    for e in list(u.ObjectIterator(u.MaterialExpression)):
        if e.get_outer()!=cloud: continue
        ins=edit.get_inputs_for_material_expression(cloud,e)
        if ins and isinstance(ins[0],u.MaterialExpressionTime):
            if not edit.connect_material_expressions(clock,'',e,'' if len(ins)==1 else 'A'):
                raise RuntimeError(e.get_name())
            count+=1
    if count!=3: raise RuntimeError("Unexpected cloud graph")
    assets.save_loaded_asset(cloud,False)
for name,color in [('M_Ember',(14,3,.15)),('M_Handle',(.13,.045,.012))]:
    path=folder+name
    if assets.does_asset_exist(path): continue
    mat=u.AssetToolsHelpers.get_asset_tools().create_asset(name,folder.rstrip('/'),u.Material,u.MaterialFactoryNew())
    tint=edit.create_material_expression(mat,u.MaterialExpressionConstant3Vector,-300,0)
    tint.set_editor_property('constant',u.LinearColor(*color,1))
    edit.connect_material_property(tint,'',u.MaterialProperty.MP_EMISSIVE_COLOR if name=='M_Ember' else u.MaterialProperty.MP_BASE_COLOR)
    assets.save_loaded_asset(mat,False)
sparks=copy('/Niagara/DefaultAssets/Templates/Systems/FountainLightweight','NS_Embers')
# Mask the fountain sprites to small amber sparks.
path=folder+"M_Sparks"
if not assets.does_asset_exist(path):
    mat=u.AssetToolsHelpers.get_asset_tools().create_asset("M_Sparks",folder.rstrip('/'),u.Material,u.MaterialFactoryNew())
    mat.set_editor_property("used_with_niagara_sprites",True)
    mat.set_editor_property("blend_mode",u.BlendMode.BLEND_ADDITIVE)
    mat.set_editor_property("shading_model",u.MaterialShadingModel.MSM_UNLIT)
    uv=edit.create_material_expression(mat,u.MaterialExpressionTextureCoordinate,-600,0)
    glow=edit.create_material_expression(mat,u.MaterialExpressionCustom,-350,0)
    port=u.CustomInput()
    port.set_editor_property("input_name","UV")
    glow.set_editor_property("inputs",[port])
    glow.set_editor_property("code","return float3(5,.85,.045)*saturate(1-length(UV-.5)*14);")
    edit.connect_material_expressions(uv,"",glow,"UV")
    edit.connect_material_property(glow,"",u.MaterialProperty.MP_EMISSIVE_COLOR)
    assets.save_loaded_asset(mat,False)
for obj in u.ObjectIterator(u.NiagaraSpriteRendererProperties):
    if obj.get_path_name().startswith(sparks.get_path_name()+':'):
        obj.set_editor_property('material',assets.load_asset(path))
assets.save_loaded_asset(sparks,False)
u.log("Lighting built")
