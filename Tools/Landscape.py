"""Import the original atlases and build the terrain and forest shaders."""
from pathlib import Path
import unreal as u

root = Path(u.Paths.convert_relative_path_to_full(u.Paths.project_dir()))
folder = "/Game/Terrain"
assets = u.EditorAssetLibrary
tools = u.AssetToolsHelpers.get_asset_tools()
edit = u.MaterialEditingLibrary

variants_only = "-SdfVariantsOnly" in u.SystemLibrary.get_command_line()

def texture(name):
    asset = folder + "/" + name
    if not assets.does_asset_exist(asset):
        task = u.AssetImportTask()
        source = (root/"Intermediate/Native-12.8"/(name+".tga") if name.startswith("T_")
                  else root.parent/"minecraft_sdf/assets"/(name+".png"))
        task.filename = str(source)
        task.destination_path = folder
        task.automated = True
        task.save = True
        tools.import_asset_tasks([task])
    tex = assets.load_asset(asset)
    if not tex:
        raise ValueError(asset)
    if variants_only or "-SdfMaterialsOnly" in u.SystemLibrary.get_command_line():
        return tex
    tex.set_editor_property("srgb", True)
    tex.set_editor_property("never_stream", True)
    if name=="T_Classic":
        tex.set_editor_property("filter",u.TextureFilter.TF_NEAREST)
    assets.save_loaded_asset(tex, False)
    return tex

textures = {key:texture(name) for key,name in
            (("Ground","T_Ground"),("Forest","T_Forest"),("Classic","T_Classic"),("Grass","grass"))}

def build(name,solid=False,prefab=False):
    path = folder + "/" + name
    if assets.does_asset_exist(path):
        mat = assets.load_asset(path)
        edit.delete_all_material_expressions(mat)
    else:
        mat = tools.create_asset(name, folder, u.Material, u.MaterialFactoryNew())
    mat.set_editor_property("two_sided",True)
    mat.set_editor_property("blend_mode",u.BlendMode.BLEND_OPAQUE if solid else u.BlendMode.BLEND_MASKED)
    mat.set_editor_property("used_with_instanced_static_meshes",not solid)

    inputs = {}
    def node(key,kind,**args):
        obj=edit.create_material_expression(mat,kind,-1100,len(inputs)*210)
        for k,v in args.items():
            obj.set_editor_property(k,v)
        inputs[key]=obj

    node("LightMap",u.MaterialExpressionTextureObjectParameter,parameter_name="LightMap",texture=textures["Grass"])
    node("Shore",u.MaterialExpressionTextureObjectParameter,parameter_name="Shore",texture=textures["Grass"])
    node("ShoreEnabled",u.MaterialExpressionScalarParameter,parameter_name="ShoreEnabled",default_value=0.)
    node("Twilight",u.MaterialExpressionScalarParameter,parameter_name="Twilight",default_value=0.)
    node("Daylight",u.MaterialExpressionScalarParameter,parameter_name="Daylight",default_value=1.)
    node("FieldEnabled",u.MaterialExpressionScalarParameter,parameter_name="FieldEnabled",default_value=0.)
    node("Pos",u.MaterialExpressionWorldPosition)
    node("Norm",u.MaterialExpressionPixelNormalWS)
    node("Tint",u.MaterialExpressionVertexColor)
    node("Mode",u.MaterialExpressionScalarParameter,parameter_name="Pack",default_value=2.0)
    for idx,key in enumerate(("Coords","Layers","Top","Spread")):
        node(key,u.MaterialExpressionTextureCoordinate,coordinate_index=idx)
    for key,tex in textures.items():
        node(key,u.MaterialExpressionTextureObject,texture=tex)

    def custom(label,y,keys,code,prop,scalar=False):
        obj=edit.create_material_expression(mat,u.MaterialExpressionCustom,-410,y)
        obj.set_editor_property("description",label)
        obj.set_editor_property("code",code)
        obj.set_editor_property("output_type",u.CustomMaterialOutputType.CMOT_FLOAT1 if scalar else u.CustomMaterialOutputType.CMOT_FLOAT3)
        ports=[]
        for key in keys:
            port=u.CustomInput()
            port.set_editor_property("input_name",key)
            ports.append(port)
        obj.set_editor_property("inputs",ports)
        for key in keys:
            if not edit.connect_material_expressions(inputs[key],"",obj,key):
                raise RuntimeError("Cannot connect "+key)
        if prop is not None and not edit.connect_material_property(obj,"",prop):
            raise RuntimeError(label)
        return obj

    cards=(root/"Tools/Cards.hlsl").read_text()
    field=(root/"Tools/Light.hlsl").read_text()
    surface=(root/"Tools/Surfaces.hlsl").read_text()
    if name=="M_MillTerrain":
        surface="#define SDF_MILL 1\n"+surface+"\n#undef SDF_MILL\n"
    lighting_inputs=["Pos","Norm","Layers","LightMap","FieldEnabled"]
    if solid:
        # Sample the light atlas once and feed all three material outputs.
        inputs["CaveLight"]=custom("Cave light", -800, lighting_inputs,
                                   field+"return float3(light,0);",None)
        field="float2 light=CaveLight.xy;\n"
        lighting_inputs=["Layers","CaveLight"]
        cards=""
        surface="#define SDF_SOLID_ONLY 1\n"+surface+"\n#undef SDF_SOLID_ONLY\n"
    elif prefab:
        # FTreeGeometry always supplies finish 8. Its light lookup is constant.
        field="float2 light=float2(1,0);\n"
        lighting_inputs=["Layers"]
        surface="#define SDF_PREFAB_ONLY 1\n"+surface+"\n#undef SDF_PREFAB_ONLY\n"
    inputs["Albedo"]=custom("World surfaces",0,inputs,field+cards+surface,u.MaterialProperty.MP_BASE_COLOR)
    if not solid:
        custom("Canopy cutout",640,["Layers","Coords","Top","Forest","Classic","Mode"],
               cards+"return CardTexel.a;",u.MaterialProperty.MP_OPACITY_MASK,True)
    finish="""bool leaf=round(Layers.y)==8 && round(Layers.x)>=6;
              bool ground=round(Layers.y)!=8 && round(Layers.x)<=4;
           """
    fill_inputs=lighting_inputs+["Daylight","Twilight","Albedo"]
    if "Norm" not in fill_inputs:
        fill_inputs.append("Norm")
    custom("Torch fill",1000,fill_inputs,field+finish+
           """float3 sky=lerp(float3(.0015,.003,.007),float3(.007,.011,.017),Daylight);
           // Leaf cards see less twilight under the canopy. Leave the
           // midnight and full daylight terms unchanged.
           float dusk=Twilight;
           if (leaf) dusk*=lerp(.04,.22,Daylight)*saturate(.45+.55*Norm.z);
           sky=sky*(.32+2.9*Albedo)+dusk*(Albedo+.025)*float3(.148,.127,.174);
           return (round(Layers.x)==68 ? float3(5,1.8,0.16) : float3(0,0,0))+
               light.y*light.y*float3(.052,.016,.002)+light.x*light.x*sky;""",u.MaterialProperty.MP_EMISSIVE_COLOR)
    custom("Surface specular",1250,lighting_inputs,field+finish+
           "return leaf ? .035 : (ground ? .12 : .4)*max(light.x,light.y);",u.MaterialProperty.MP_SPECULAR,True)
    custom("Surface roughness",1490,["Layers"],finish+
           "return leaf ? .92 : (ground ? .87 : .5);",u.MaterialProperty.MP_ROUGHNESS,True)
    if not assets.save_loaded_asset(mat,False):
        raise RuntimeError("Cannot save "+path)
    u.log("Landscape material built "+path)

if "-SdfMillOnly" not in u.SystemLibrary.get_command_line():
    if not variants_only:
        build("M_Landscape")
    build("M_SolidTerrain",solid=True)
    build("M_TreePrefab",prefab=True)
build("M_MillTerrain",solid=True)
