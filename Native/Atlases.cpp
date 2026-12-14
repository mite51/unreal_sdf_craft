// Lay out the source texture arrays as power-of-two, top-left origin BGRA
// sheets for Unreal's texture importer, retaining straight alpha.
#include "textures.h"
#include "sprites.h"
#include <fstream>
#include <algorithm>

static void sheet(const char* file,const std::vector<uint8_t>& layers,int side,int cols,int rows)
{
    const int w=side*cols,h=side*rows;
    std::ofstream out(file,std::ios::binary);
    out.exceptions(std::ios::failbit | std::ios::badbit);
    unsigned char header[18]={0,0,2};
    header[12]=uint8_t(w); header[13]=uint8_t(w>>8);
    header[14]=uint8_t(h); header[15]=uint8_t(h>>8);
    header[16]=32; header[17]=40;
    out.write(reinterpret_cast<const char*>(header),18);
    std::vector<uint8_t> row(4*w);
    for (int y=0;y<h;++y)
    {
        for (int x=0;x<w;++x)
        {
            size_t i=4ull*(((y/side)*cols+x/side)*side*side+(y%side)*side+x%side);
            auto* p=row.data()+x*4;
            if (i+3>=layers.size()) { std::fill_n(p,4,0); continue; }
            p[0]=layers[i+2]; p[1]=layers[i+1]; p[2]=layers[i]; p[3]=layers[i+3];
        }
        out.write(reinterpret_cast<const char*>(row.data()),row.size());
    }
}

int main()
{
    const auto terrain=loadMaterialTextures();
    sheet("T_Classic.tga",generateClassicTextures(),TEX_SIZE,8,8);
    sheet("T_Forest.tga",loadTreeTextures(terrain,loadSprites()),MATERIAL_SIZE,8,4);
    sheet("T_Ground.tga",terrain,MATERIAL_SIZE,8,4);
}
