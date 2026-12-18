"""Build the shared material for runtime short, medium and long grass clumps."""
import unreal as u

assets=u.EditorAssetLibrary
edit=u.MaterialEditingLibrary
path='/Game/Terrain/M_Grass'
mat=assets.load_asset(path) if assets.does_asset_exist(path) else u.AssetToolsHelpers.get_asset_tools().create_asset(
    'M_Grass','/Game/Terrain',u.Material,u.MaterialFactoryNew())
edit.delete_all_material_expressions(mat)
mat.set_editor_property('two_sided',True)
mat.set_editor_property('blend_mode',u.BlendMode.BLEND_OPAQUE)
mat.set_editor_property('shading_model',u.MaterialShadingModel.MSM_TWO_SIDED_FOLIAGE)
mat.set_editor_property('used_with_instanced_static_meshes',True)

nodes={}
def node(name,kind,**props):
    obj=edit.create_material_expression(mat,kind,-850,len(nodes)*150)
    for key,value in props.items(): obj.set_editor_property(key,value)
    nodes[name]=obj
    return obj

def custom(name,ports,code,prop,scalar=False):
    obj=node(name,u.MaterialExpressionCustom,description=name,code=code,
             output_type=u.CustomMaterialOutputType.CMOT_FLOAT1 if scalar else u.CustomMaterialOutputType.CMOT_FLOAT3)
    inputs=[]
    for name in ports:
        port=u.CustomInput(); port.set_editor_property('input_name',name); inputs.append(port)
    obj.set_editor_property('inputs',inputs)
    for name in ports:
        if not edit.connect_material_expressions(nodes[name],'',obj,name): raise RuntimeError(name)
    if not edit.connect_material_property(obj,'',prop): raise RuntimeError(prop)

node('Tint',u.MaterialExpressionVertexColor)
node('UV',u.MaterialExpressionTextureCoordinate,coordinate_index=0)
node('Blade',u.MaterialExpressionTextureCoordinate,coordinate_index=1)
node('Pos',u.MaterialExpressionWorldPosition)
node('Time',u.MaterialExpressionTime)
node('Random',u.MaterialExpressionPerInstanceRandom)
node('Fade',u.MaterialExpressionPerInstanceFadeAmount)
node('Side',u.MaterialExpressionTwoSidedSign)
node('Wind',u.MaterialExpressionScalarParameter,parameter_name='Wind',default_value=1.)
node('Daylight',u.MaterialExpressionScalarParameter,parameter_name='Daylight',default_value=1.)
node('Twilight',u.MaterialExpressionScalarParameter,parameter_name='Twilight',default_value=0.)
custom('Meadow colour',['Tint','Pos','Random'],
       '''float patch=.5+.25*sin(Pos.x*.0013+Pos.y*.0009)+.25*sin(Pos.y*.0021-Pos.x*.0008);
       return Tint.rgb*lerp(float3(.72,.94,1.02),float3(1.1,1.,.67),patch)*lerp(.86,1.1,Random);''',
       u.MaterialProperty.MP_BASE_COLOR)
nodes['Albedo']=nodes['Meadow colour']
# Match the outdoor ambient floor used by Landscape.py. These parameters
# come from the same sky clock, so sunrise does not leave black blades on
# readable terrain and the fill falls back to the night level after sunset.
custom('Outdoor sky fill',['Albedo','UV','Daylight','Twilight'],
       '''float3 sky=lerp(float3(.0015,.003,.007),float3(.007,.011,.017),Daylight);
       float3 fill=sky*(.32+2.9*Albedo)+Twilight*(Albedo+.025)*float3(.148,.127,.174);
       return fill*lerp(.55,1.,UV.y);''',u.MaterialProperty.MP_EMISSIVE_COLOR)
custom('Soft backlight',['Tint'],'return Tint.rgb*.36;',u.MaterialProperty.MP_SUBSURFACE_COLOR)
custom('Canopy normal',['Side'],'return float3(0,0,Side);',u.MaterialProperty.MP_NORMAL)
custom('Breeze and fade',['Pos','Time','Random','UV','Blade','Wind','Fade'],
       '''float t=Time*1.2+dot(Pos.xy,float2(.0027,.0019))+Random*6.2831853;
       float bend=Wind*UV.y*UV.y*Blade.x*.14;
       return float3((sin(t)+.3*sin(t*1.7))*bend,.55*cos(t*.8)*bend,-(1-Fade)*Blade.x*UV.y);''',
       u.MaterialProperty.MP_WORLD_POSITION_OFFSET)
rough=node('Roughness',u.MaterialExpressionConstant,r=.92)
spec=node('Specular',u.MaterialExpressionConstant,r=.06)
edit.connect_material_property(rough,'',u.MaterialProperty.MP_ROUGHNESS)
edit.connect_material_property(spec,'',u.MaterialProperty.MP_SPECULAR)
if not assets.save_loaded_asset(mat,False): raise RuntimeError('Could not save '+path)
u.log('Grass material built '+path)
