"""Build the two material slots used by generated architectural cells."""
import unreal as u

assets = u.EditorAssetLibrary
edit = u.MaterialEditingLibrary
props = u.MaterialProperty

def material(name, glass=False):
    path = '/Game/Terrain/' + name
    if assets.does_asset_exist(path):
        mat = assets.load_asset(path)
        edit.delete_all_material_expressions(mat)
    else:
        mat = u.AssetToolsHelpers.get_asset_tools().create_asset(name, '/Game/Terrain', u.Material, u.MaterialFactoryNew())
    def node(kind, x, y, **args):
        obj = edit.create_material_expression(mat, kind, x, y)
        for key, value in args.items():
            obj.set_editor_property(key, value)
        return obj
    def connect(obj, prop):
        if not edit.connect_material_property(obj, '', prop):
            raise ValueError(prop)
    if glass:
        mat.set_editor_property('two_sided', True)
        mat.set_editor_property('blend_mode', u.BlendMode.BLEND_TRANSLUCENT)
        mat.set_editor_property('shading_model', u.MaterialShadingModel.MSM_UNLIT)
        connect(node(u.MaterialExpressionConstant3Vector, -300, 0,
                     constant=u.LinearColor(.29, .65, .86, 1)), props.MP_EMISSIVE_COLOR)
        connect(node(u.MaterialExpressionFresnel, -300, 280, exponent=4.,
                     base_reflect_fraction=.24), props.MP_OPACITY)
    else:
        color = node(u.MaterialExpressionVertexColor, -800, 0)
        uv = node(u.MaterialExpressionTextureCoordinate, -800, 250)
        # UVs run along each board. Vertex color carries a linear wood or plaster tint.
        shader = node(u.MaterialExpressionCustom, -380, 0, description='Timber grain',
            output_type=u.CustomMaterialOutputType.CMOT_FLOAT3, code="""
float grain = sin(UV.x*126 + 2.2*sin(UV.y*4+UV.x*11)+sin(UV.x*59));
float fine = sin(UV.x*372+grain+UV.y*5);
float contrast = smoothstep(.08,.24,Tint.r-Tint.b);
return Tint.rgb * (1 + contrast*(.08*grain+.045*fine));
""")
        ports = []
        for key in ['Tint','UV']:
            port = u.CustomInput()
            port.set_editor_property('input_name',key)
            ports.append(port)
        shader.set_editor_property('inputs',ports)
        for obj,key in [(color,'Tint'),(uv,'UV')]:
            if not edit.connect_material_expressions(obj,'',shader,key):
                raise ValueError(key)
        connect(shader,props.MP_BASE_COLOR)
        connect(node(u.MaterialExpressionConstant,-310,340,r=.73),props.MP_ROUGHNESS)
    edit.recompile_material(mat)
    if not assets.save_loaded_asset(mat,False):
        raise ValueError(name)
    u.log('Built '+path)

material('M_HouseSolid')
material('M_HouseGlass',True)
